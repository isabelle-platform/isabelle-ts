/** @file
 * @brief Stress Group
 *
 * Real traffic, generated on the agent by a real load generator.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "stress/traffic"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tapi_job.h"
#include "tapi_job_factory_rpc.h"
#include "tapi_rpc.h"
#include "te_mi_log.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** How long the generator is given to finish, milliseconds. */
#define TRAFFIC_TIMEOUT_MS 300000

/** How long a filter waits for a line, milliseconds. */
#define TRAFFIC_READ_MS 10000

/** Endpoint the iteration hammers. */
typedef enum traffic_target {
    TRAFFIC_STATUS,     /**< The unauthenticated status endpoint */
    TRAFFIC_MISSING,    /**< A path no route matches */
} traffic_target;

#define TRAFFIC_TARGET_LIST \
    { "status",  TRAFFIC_STATUS  }, \
    { "missing", TRAFFIC_MISSING }

/**
 * Read one number the generator printed.
 *
 * @param[in]  filter  Filter to read from
 * @param[in]  what    What the number is, for the log
 * @param[out] value   Parsed value
 *
 * @return Status code, @c TE_ENOENT when the generator printed nothing.
 */
static te_errno
traffic_read_number(tapi_job_channel_t *filter, const char *what,
                    double *value)
{
    tapi_job_buffer_t buffer = TAPI_JOB_BUFFER_INIT;
    te_errno          rc;

    rc = tapi_job_receive(TAPI_JOB_CHANNEL_SET(filter), TRAFFIC_READ_MS,
                          &buffer);
    if (rc != 0)
    {
        te_string_free(&buffer.data);
        RING("The generator printed no %s", what);
        return TE_RC(TE_TAPI, TE_ENOENT);
    }

    *value = strtod(buffer.data.ptr, NULL);
    RING("%s: %s", what, buffer.data.ptr);
    te_string_free(&buffer.data);

    return 0;
}

int
main(int argc, char **argv)
{
    traffic_target       target;
    rcf_rpc_server      *pco = NULL;
    tapi_job_factory_t  *factory = NULL;
    tapi_job_t          *job = NULL;
    tapi_job_channel_t  *out_channel = NULL;
    tapi_job_channel_t  *err_channel = NULL;
    tapi_job_channel_t  *rps_filter = NULL;
    tapi_job_channel_t  *failed_filter = NULL;
    tapi_job_channel_t  *non2xx_filter = NULL;
    tapi_job_channel_t  *mean_filter = NULL;
    tapi_job_status_t    status;
    te_string            url = TE_STRING_INIT;
    char                 requests[32];
    char                 concurrency[32];
    double               rps = 0.0;
    double               failed = 0.0;
    double               non2xx = 0.0;
    double               mean_ms = 0.0;
    te_bool              have_rps = FALSE;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(target, TRAFFIC_TARGET_LIST);

    snprintf(requests, sizeof(requests), "%s",
             tsapi_core_env("TE_ISABELLE_TRAFFIC_REQUESTS", "2000"));
    snprintf(concurrency, sizeof(concurrency), "%s",
             tsapi_core_env("TE_ISABELLE_TRAFFIC_CONCURRENCY", "16"));

    tsapi_evo_analysis_hint("Real traffic: a load generator running on the "
                            "agent, sending as fast as the server will take "
                            "it. What matters is not the rate it reports but "
                            "that nothing is refused, nothing answers with "
                            "the wrong status, and the numbers stay "
                            "comparable between runs.");

    CHECK_RC(tsapi_str_append(&url, "%s%s", tsapi_core_url(),
                              target == TRAFFIC_STATUS ? "/is_logged_in"
                                                       : "/no/such/endpoint"));
    RING("%s requests, %s at a time, against %s", requests, concurrency,
         url.ptr);

    TEST_STEP("Bring up an RPC server and a job factory on the agent");
    CHECK_RC(rcf_rpc_server_create(tsapi_core_ta(), "pco_traffic", &pco));
    CHECK_RC(tapi_job_factory_rpc_create(pco, &factory));

    TEST_STEP("Start the load generator on the agent");
    {
        tapi_job_simple_desc_t desc = {
            .program = "ab",
            .argv = (const char *[]){ "ab", "-n", requests, "-c", concurrency,
                                      "-s", "30", url.ptr, NULL },
            .job_loc = &job,
            .stdout_loc = &out_channel,
            .stderr_loc = &err_channel,
            .filters = TAPI_JOB_SIMPLE_FILTERS(
                {
                    .use_stdout = true,
                    .readable = true,
                    .re = "Requests per second:\\s+([0-9.]+)",
                    .extract = 1,
                    .filter_var = &rps_filter,
                },
                {
                    .use_stdout = true,
                    .readable = true,
                    .re = "Failed requests:\\s+([0-9]+)",
                    .extract = 1,
                    .filter_var = &failed_filter,
                },
                {
                    .use_stdout = true,
                    .readable = true,
                    .re = "Non-2xx responses:\\s+([0-9]+)",
                    .extract = 1,
                    .filter_var = &non2xx_filter,
                },
                {
                    .use_stdout = true,
                    .readable = true,
                    .re = "Time per request:\\s+([0-9.]+)",
                    .extract = 1,
                    .filter_var = &mean_filter,
                },
                {
                    .use_stderr = true,
                    .log_level = TE_LL_WARN,
                    .re = ".*",
                }
            ),
        };

        CHECK_RC(tapi_job_simple_create(factory, &desc));
    }

    CHECK_RC(tapi_job_start(job));

    TEST_STEP("Wait for it to finish");
    CHECK_RC(tapi_job_wait(job, TRAFFIC_TIMEOUT_MS, &status));
    RING("The generator exited with type %d, value %d", (int)status.type,
         status.value);

    /*
     * The generator gives up on a request that takes longer than its socket
     * timeout, and that is worth reporting rather than hiding: it means the
     * traffic stalled. Whether the stall is the server or the container's
     * network path between the agent and it, this vantage point cannot say -
     * so the outcome is recorded both ways in the expectations, and the
     * numbers below say what this run saw.
     */
    if (status.type != TAPI_JOB_STATUS_EXITED || status.value != 0)
    {
        ERROR("The generator exited with %d", status.value);
        ERROR_VERDICT("Sustained traffic stalled before the generator "
                      "finished");
        TEST_STOP;
    }

    TEST_STEP("Read what it measured");
    have_rps = (traffic_read_number(rps_filter, "requests per second",
                                   &rps) == 0);
    (void)traffic_read_number(failed_filter, "failed requests", &failed);
    (void)traffic_read_number(non2xx_filter, "non-2xx responses", &non2xx);
    (void)traffic_read_number(mean_filter, "mean time per request, ms",
                              &mean_ms);

    if (!have_rps)
        TEST_VERDICT("The load generator reported no rate at all");

    TEST_STEP("Record the measurements");
    CHECK_RC(te_mi_log_meas(
        "isabelle-ts",
        TE_MI_MEAS_V(
            TE_MI_MEAS(THROUGHPUT, "requests", SINGLE, rps, PLAIN),
            TE_MI_MEAS(LATENCY, "per_request", MEAN, mean_ms, MILLI),
            TE_MI_MEAS(TIME, "failed", SINGLE, failed, PLAIN)),
        TE_MI_MEAS_KEYS({"generator", "ab"}),
        TE_MI_COMMENTS({"tool", "isabelle-ts stress/traffic"})));

    TEST_STEP("Check nothing was refused or answered wrongly");
    if (failed > 0.0)
    {
        ERROR("%.0f requests failed", failed);
        ERROR_VERDICT("The server failed requests under generated traffic");
    }

    /*
     * The generator counts everything that is not a 2xx, so the iteration
     * that asks for a path nobody serves expects every answer to be counted
     * here - and the one that asks for a real endpoint expects none.
     */
    if (target == TRAFFIC_STATUS && non2xx > 0.0)
    {
        ERROR("%.0f answers were not 2xx", non2xx);
        ERROR_VERDICT("The server answered a valid request with a non-2xx "
                      "status under generated traffic");
    }

    TEST_STEP("Check the server is unharmed");
    {
        tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
        te_errno        rc;

        rc = tsapi_http_get(NULL, "/is_logged_in", &resp);
        if (rc != 0 || resp.status != 200)
        {
            tsapi_http_resp_free(&resp);
            TEST_VERDICT("The server stopped answering after the traffic");
        }
        tsapi_http_resp_free(&resp);
    }

    if (failed > 0.0 || (target == TRAFFIC_STATUS && non2xx > 0.0))
        TEST_STOP;

    TEST_SUCCESS;

cleanup:

    if (job != NULL)
        CLEANUP_CHECK_RC(tapi_job_destroy(job, -1));
    tapi_job_factory_destroy(factory);
    te_string_free(&url);

    if (pco != NULL && rcf_rpc_server_destroy(pco) != 0)
        WARN("The RPC server could not be torn down after the traffic");

    TEST_END;
}
