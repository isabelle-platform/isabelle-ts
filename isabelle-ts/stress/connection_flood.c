/** @file
 * @brief Stress Group
 *
 * Connections that are opened and then left hanging.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "stress/connection_flood"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tapi_rpc.h"
#include "tapi_rpc_socket.h"
#include "te_mi_log.h"
#include "te_sleep.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** How the iteration abuses the connections it opens. */
typedef enum flood_mode {
    FLOOD_MODE_IDLE,        /**< Opened and left silent */
    FLOOD_MODE_PARTIAL,     /**< A request line and nothing more */
    FLOOD_MODE_SLOW_BODY,   /**< Headers promising a body that never comes */
} flood_mode;

#define FLOOD_MODE_LIST \
    { "idle",      FLOOD_MODE_IDLE      }, \
    { "partial",   FLOOD_MODE_PARTIAL   }, \
    { "slow_body", FLOOD_MODE_SLOW_BODY }

/**
 * Seconds between two points in time.
 *
 * @param from  Earlier point
 * @param to    Later point
 *
 * @return Difference in seconds.
 */
static double
flood_elapsed(const struct timeval *from, const struct timeval *to)
{
    return (double)(to->tv_sec - from->tv_sec) +
           (double)(to->tv_usec - from->tv_usec) / 1e6;
}

/**
 * Time a request from an ordinary client.
 *
 * @param[out] seconds  How long it took
 *
 * @return Status code.
 */
static te_errno
flood_probe(double *seconds)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    struct timeval  started;
    struct timeval  finished;
    te_errno        rc;

    gettimeofday(&started, NULL);
    rc = tsapi_http_get(NULL, "/is_logged_in", &resp);
    gettimeofday(&finished, NULL);

    if (rc == 0 && resp.status != 200)
        rc = TE_RC(TE_TAPI, TE_EPROTO);

    tsapi_http_resp_free(&resp);
    *seconds = flood_elapsed(&started, &finished);

    return rc;
}

int
main(int argc, char **argv)
{
    flood_mode      mode;
    rcf_rpc_server *pco = NULL;
    int            *socks = NULL;
    unsigned int    count;
    unsigned int    hold_s;
    unsigned int    opened = 0;
    unsigned int    i;
    const char     *opening = NULL;
    char            partial[256];
    char            slow_body[512];
    double          baseline = 0.0;
    double          under_load = 0.0;
    double          recovered = 0.0;
    double          budget;
    te_errno        probe_rc;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(mode, FLOOD_MODE_LIST);

    count = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_FLOOD_CONNECTIONS", "256"), NULL, 10);
    hold_s = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_FLOOD_HOLD", "5"), NULL, 10);
    budget = strtod(tsapi_core_env("TE_ISABELLE_FLOOD_BUDGET", "5.0"), NULL);

    tsapi_evo_analysis_hint("Connection flood: connections cost the server "
                            "something whether or not a request ever arrives "
                            "on them. A server that keeps them all waiting "
                            "for free is a server that a single client can "
                            "take away from everybody else. The connections "
                            "belong to the agent, so they stay open exactly "
                            "as long as the test says.");

    RING("%u connections held for %u s, response budget %.1f s", count,
         hold_s, budget);

    snprintf(partial, sizeof(partial), "GET /is_logged_in HT");
    snprintf(slow_body, sizeof(slow_body),
             "POST /login HTTP/1.1\r\nHost: %s:%u\r\n"
             "Content-Type: multipart/form-data; "
             "boundary=----isabelletsboundary\r\n"
             "Content-Length: 100000\r\n\r\nx", tsapi_core_host(),
             (unsigned int)tsapi_core_port());

    TEST_STEP("Measure the response time with nothing going on");
    CHECK_RC(flood_probe(&baseline));
    RING("Baseline response time: %.3f s", baseline);

    TEST_STEP("Open the connections from the agent and leave them hanging");
    CHECK_RC(tsapi_http_pco_get(0, &pco));

    switch (mode)
    {
        case FLOOD_MODE_IDLE:
            opening = NULL;
            break;

        case FLOOD_MODE_PARTIAL:
            opening = partial;
            break;

        case FLOOD_MODE_SLOW_BODY:
            opening = slow_body;
            break;

        default:
            TEST_FAIL("Unknown mode value: %d", mode);
    }

    socks = TE_ALLOC(count * sizeof(*socks));
    for (i = 0; i < count; i++)
    {
        socks[i] = -1;

        if (tsapi_http_open(pco, &socks[i]) != 0)
        {
            RING("Could not open connection %u of %u", i, count);
            break;
        }
        opened++;

        if (opening != NULL)
        {
            RPC_AWAIT_ERROR(pco);
            (void)rpc_send(pco, socks[i], opening, strlen(opening), 0);
        }
    }
    RING("Opened %u connections", opened);

    if (opened < count)
    {
        RING("The agent ran out of connections before the server did; raise "
             "its file descriptor limit for a harder test");
    }

    TEST_STEP("Measure the response time while they are held");
    probe_rc = flood_probe(&under_load);
    RING("Response time under the flood: %.3f s", under_load);

    if (probe_rc != 0)
    {
        ERROR_VERDICT("The server stopped answering while connections were "
                      "held open");
    }
    else if (under_load > budget)
    {
        ERROR("Answering took %.3f s, budget is %.3f s", under_load, budget);
        ERROR_VERDICT("Answering took longer than the budget while "
                      "connections were held open");
    }

    TEST_STEP("Hold them a while longer and ask again");
    te_motivated_sleep(hold_s, "letting the held connections age");
    probe_rc = flood_probe(&under_load);
    RING("Response time after holding: %.3f s", under_load);
    if (probe_rc != 0)
    {
        ERROR_VERDICT("The server stopped answering while connections were "
                      "held open");
    }

    TEST_STEP("Close them and check the server recovers");
    for (i = 0; i < opened; i++)
    {
        tsapi_http_close(pco, socks[i]);
        socks[i] = -1;
    }
    opened = 0;

    CHECK_RC(flood_probe(&recovered));
    RING("Response time after the flood: %.3f s", recovered);

    TEST_STEP("Record the measurements");
    CHECK_RC(te_mi_log_meas(
        "isabelle-ts",
        TE_MI_MEAS_V(
            TE_MI_MEAS(LATENCY, "baseline", SINGLE, baseline, PLAIN),
            TE_MI_MEAS(LATENCY, "under_flood", SINGLE, under_load, PLAIN),
            TE_MI_MEAS(LATENCY, "recovered", SINGLE, recovered, PLAIN)),
        TE_MI_MEAS_KEYS({"connections", "flood"}),
        TE_MI_COMMENTS({"tool", "isabelle-ts stress/connection_flood"})));

    if (recovered > budget)
    {
        ERROR("Answering took %.3f s after the flood, budget is %.3f s",
              recovered, budget);
        ERROR_VERDICT("The server did not recover once the connections were "
                      "closed");
        TEST_STOP;
    }

    TEST_SUCCESS;

cleanup:

    if (socks != NULL)
    {
        for (i = 0; i < count; i++)
        {
            if (socks[i] >= 0)
                tsapi_http_close(pco, socks[i]);
        }
    }
    free(socks);

    TEST_END;
}
