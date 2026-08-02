/** @file
 * @brief Fuzzing Group
 *
 * Requests that are never answered, and what holding a few of them open
 * costs everybody else.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "fuzz/hang"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_mi_log.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/**
 * A multipart body that opens a part and never closes it.
 *
 * The framing is otherwise correct - the content length matches, the
 * boundary is the one the header announces - so the request is complete as
 * far as the transport is concerned. Only the multipart structure is
 * unfinished.
 */
#define HANG_BODY \
    "------isabelletsboundary\r\n" \
    "Content-Disposition: form-data; name=\"item\"\r\n\r\n{\r\n"

/** One request left hanging on purpose. */
typedef struct hang_client {
    pthread_t    thread;    /**< Thread holding the request */
    unsigned int index;     /**< Position in the fleet */
    unsigned int budget_s;  /**< How long it waits for an answer */
    te_bool      answered;  /**< Whether anything came back */
    double       waited;    /**< How long it waited, seconds */
} hang_client;

/**
 * Seconds between two points in time.
 *
 * @param from  Earlier point
 * @param to    Later point
 *
 * @return Difference in seconds.
 */
static double
hang_elapsed(const struct timeval *from, const struct timeval *to)
{
    return (double)(to->tv_sec - from->tv_sec) +
           (double)(to->tv_usec - from->tv_usec) / 1e6;
}

/**
 * Send the unfinished body and wait for an answer that may never come.
 *
 * @param arg  Client state
 *
 * @return @p arg, unused.
 */
static void *
hang_run(void *arg)
{
    hang_client    *client = arg;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    struct timeval  started;
    struct timeval  finished;
    te_errno        rc;

    gettimeofday(&started, NULL);
    rc = tsapi_http_request(NULL, "POST", "/login", NULL, 0,
                            "multipart/form-data; "
                            "boundary=----isabelletsboundary",
                            HANG_BODY, strlen(HANG_BODY), &resp);
    gettimeofday(&finished, NULL);

    client->answered = (rc == 0);
    client->waited = hang_elapsed(&started, &finished);

    tsapi_http_resp_free(&resp);

    return arg;
}

int
main(int argc, char **argv)
{
    hang_client    *clients = NULL;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    unsigned int    budget_s;
    unsigned int    count;
    unsigned int    started = 0;
    unsigned int    answered = 0;
    unsigned int    i;
    struct timeval  probe_start;
    struct timeval  probe_end;
    double          probe_time;
    te_errno        probe_rc;

    TEST_START;

    budget_s = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_HANG_BUDGET", "10"), NULL, 10);
    count = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_HANG_CLIENTS", "32"), NULL, 10);

    tsapi_evo_analysis_hint("Unanswered requests: a body that is complete "
                            "for the transport but unfinished for the "
                            "decoder above it. The decoder waits for the "
                            "rest, the transport has nothing more to give, "
                            "and the caller is left holding a request that "
                            "will never be answered.");

    tsapi_http_timeout_set(budget_s);

    TEST_STEP("Send one request with an unfinished multipart body");
    {
        hang_client single = { .index = 0, .budget_s = budget_s };

        (void)hang_run(&single);
        RING("Waited %.1f s, answered: %s", single.waited,
             single.answered ? "yes" : "no");

        /*
         * Known issue. The handler reads the multipart stream field by
         * field, and an unfinished part never yields and never ends, so the
         * request sits there for as long as the client is willing to wait.
         * There is no timeout on the handler side to cut it short.
         */
        if (!single.answered)
        {
            ERROR_VERDICT("A request with an unfinished multipart body was "
                          "never answered");
        }
    }

    TEST_STEP("Hold several such requests at once");
    clients = TE_ALLOC(count * sizeof(*clients));
    for (i = 0; i < count; i++)
    {
        memset(&clients[i], 0, sizeof(clients[i]));
        clients[i].index = i;
        clients[i].budget_s = budget_s;

        if (pthread_create(&clients[i].thread, NULL, hang_run,
                           &clients[i]) != 0)
        {
            break;
        }
        started++;
    }
    RING("Holding %u unanswered requests", started);

    TEST_STEP("Check the server still serves everybody else");
    gettimeofday(&probe_start, NULL);
    probe_rc = tsapi_http_get(NULL, "/is_logged_in", &resp);
    gettimeofday(&probe_end, NULL);
    probe_time = hang_elapsed(&probe_start, &probe_end);
    RING("A plain request took %.3f s while %u requests hung", probe_time,
         started);

    if (probe_rc != 0 || resp.status != 200)
    {
        ERROR_VERDICT("The server stopped serving other clients while "
                      "requests hung");
    }

    TEST_STEP("Wait for the held requests to give up");
    for (i = 0; i < started; i++)
    {
        (void)pthread_join(clients[i].thread, NULL);
        if (clients[i].answered)
            answered++;
    }
    RING("%u of %u held requests were answered within %u s", answered,
         started, budget_s);

    TEST_STEP("Record the measurements");
    CHECK_RC(te_mi_log_meas(
        "isabelle-ts",
        TE_MI_MEAS_V(
            TE_MI_MEAS(LATENCY, "probe_under_hang", SINGLE, probe_time,
                       PLAIN),
            TE_MI_MEAS(TIME, "held_requests", SINGLE, (double)started,
                       PLAIN),
            TE_MI_MEAS(TIME, "answered_requests", SINGLE, (double)answered,
                       PLAIN)),
        TE_MI_MEAS_KEYS({"shape", "unfinished multipart"}),
        TE_MI_COMMENTS({"tool", "isabelle-ts fuzz/hang"})));

    TEST_STEP("Check the server recovered");
    tsapi_http_resp_free(&resp);
    tsapi_http_timeout_set(0);
    if (tsapi_http_get(NULL, "/is_logged_in", &resp) != 0 ||
        resp.status != 200)
    {
        TEST_VERDICT("The server did not recover after the held requests "
                     "were dropped");
    }

    if (answered < started)
        TEST_STOP;

    TEST_SUCCESS;

cleanup:

    tsapi_http_timeout_set(0);
    free(clients);
    tsapi_http_resp_free(&resp);

    TEST_END;
}
