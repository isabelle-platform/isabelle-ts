/** @file
 * @brief Transport Group
 *
 * Connections aborted mid-request, over and over.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "net/abort_storm"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tapi_rpc.h"
#include "tapi_rpc_socket.h"
#include "tapi_rpc_unistd.h"
#include "tapi_sockaddr.h"
#include "te_mi_log.h"
#include "te_sleep.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** When the connection is torn down. */
typedef enum abort_phase {
    ABORT_BEFORE_REQUEST,   /**< Connected, nothing sent */
    ABORT_MID_REQUEST,      /**< Half the headers sent */
    ABORT_AFTER_REQUEST,    /**< Whole request sent, answer never read */
} abort_phase;

#define ABORT_PHASE_LIST \
    { "before_request", ABORT_BEFORE_REQUEST }, \
    { "mid_request",    ABORT_MID_REQUEST    }, \
    { "after_request",  ABORT_AFTER_REQUEST  }

/**
 * Seconds between two points in time.
 *
 * @param from  Earlier point
 * @param to    Later point
 *
 * @return Difference in seconds.
 */
static double
abort_elapsed(const struct timeval *from, const struct timeval *to)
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
abort_probe(double *seconds)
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
    *seconds = abort_elapsed(&started, &finished);

    return rc;
}

int
main(int argc, char **argv)
{
    abort_phase             phase;
    rcf_rpc_server         *pco = NULL;
    struct sockaddr_storage addr;
    rpc_sockopt_value       linger;
    unsigned int            storm;
    unsigned int            aborted = 0;
    unsigned int            refused = 0;
    unsigned int            i;
    char                    request[512];
    size_t                  request_len;
    struct timeval          started;
    struct timeval          finished;
    double                  wall;
    double                  baseline = 0.0;
    double                  during = 0.0;
    double                  worst = 0.0;
    double                  recovered = 0.0;
    double                  budget;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(phase, ABORT_PHASE_LIST);

    storm = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_ABORTS", "200"), NULL, 10);
    budget = strtod(tsapi_core_env("TE_ISABELLE_FLOOD_BUDGET", "5.0"), NULL);

    tsapi_evo_analysis_hint("Aborted connections: a reset in the middle of a "
                            "request is the rudest thing a client can do at "
                            "the transport level, and the most ordinary - "
                            "every impatient browser does it. Doing it a few "
                            "hundred times in a row must cost the server "
                            "nothing permanent.");

    snprintf(request, sizeof(request),
             "GET /is_logged_in HTTP/1.1\r\nHost: %s:%u\r\n"
             "Connection: close\r\n\r\n", tsapi_core_host(),
             (unsigned int)tsapi_core_port());
    request_len = strlen(request);

    TEST_STEP("Measure a plain request before the storm");
    CHECK_RC(abort_probe(&baseline));
    RING("Baseline: %.3f s", baseline);

    TEST_STEP("Bring up an RPC server on the agent");
    CHECK_RC(rcf_rpc_server_create(tsapi_core_ta(), "pco_abort", &pco));
    CHECK_RC(tsapi_core_sockaddr(&addr));

    /*
     * Opening and tearing down connections this fast is as hard on whatever
     * sits between the agent and the server - a container NAT, here - as it
     * is on the server itself. Give a connection room to be slow before the
     * RPC layer gives up on it, so that a slow path is measured rather than
     * mistaken for a dead agent.
     */
    pco->def_timeout = TE_SEC2MS(60);

    /*
     * A zero linger time turns close() into a reset: no orderly shutdown,
     * no FIN, just a connection that is gone. It is what a client that
     * gives up mid-request leaves behind.
     */
    memset(&linger, 0, sizeof(linger));
    linger.v_linger.l_onoff = 1;
    linger.v_linger.l_linger = 0;

    TEST_STEP("Connect and abort, over and over");
    gettimeofday(&started, NULL);

    for (i = 0; i < storm; i++)
    {
        int sock;

        RPC_AWAIT_ERROR(pco);
        sock = rpc_socket(pco, RPC_PF_INET, RPC_SOCK_STREAM, RPC_PROTO_DEF);
        if (sock < 0)
        {
            refused++;
            continue;
        }

        RPC_AWAIT_ERROR(pco);
        (void)rpc_setsockopt(pco, sock, RPC_SO_LINGER, &linger);

        RPC_AWAIT_ERROR(pco);
        if (rpc_connect(pco, sock, SA(&addr)) < 0)
        {
            refused++;
            RPC_AWAIT_ERROR(pco);
            (void)rpc_close(pco, sock);

            /*
             * The path in front of the server gave out before the server
             * did. That is worth knowing, and worth stopping for, but it is
             * not the server's answer to anything.
             */
            if (refused > storm / 4)
            {
                RING("The connection path gave out after %u aborts; "
                     "stopping there", aborted);
                break;
            }
            continue;
        }

        switch (phase)
        {
            case ABORT_BEFORE_REQUEST:
                break;

            case ABORT_MID_REQUEST:
                RPC_AWAIT_ERROR(pco);
                (void)rpc_send(pco, sock, request, request_len / 2, 0);
                break;

            case ABORT_AFTER_REQUEST:
                RPC_AWAIT_ERROR(pco);
                (void)rpc_send(pco, sock, request, request_len, 0);
                break;

            default:
                TEST_FAIL("Unknown phase value: %d", phase);
        }

        RPC_AWAIT_ERROR(pco);
        (void)rpc_close(pco, sock);
        aborted++;

        /* A short pause keeps the storm from saturating the path itself. */
        if ((i % 50) == 49)
            te_msleep(100);

        if ((i % 100) == 99)
        {
            if (abort_probe(&during) != 0)
            {
                ERROR("The server stopped answering after %u aborts", i + 1);
                ERROR_VERDICT("The server stopped answering during a storm "
                              "of aborted connections");
                break;
            }
            if (during > worst)
                worst = during;
            RING("After %u aborts a plain request took %.3f s", i + 1,
                 during);
        }
    }

    gettimeofday(&finished, NULL);
    wall = abort_elapsed(&started, &finished);
    RING("%u connections aborted in %.2f s (%u refused outright)", aborted,
         wall, refused);

    TEST_STEP("Check the server is unharmed afterwards");
    if (abort_probe(&recovered) != 0)
    {
        ERROR_VERDICT("The server stopped answering after a storm of aborted "
                      "connections");
    }
    RING("A plain request took %.3f s afterwards", recovered);

    TEST_STEP("Record the measurements");
    CHECK_RC(te_mi_log_meas(
        "isabelle-ts",
        TE_MI_MEAS_V(
            TE_MI_MEAS(THROUGHPUT, "aborts", SINGLE,
                       wall > 0.0 ? (double)aborted / wall : 0.0, PLAIN),
            TE_MI_MEAS(LATENCY, "baseline", SINGLE, baseline, PLAIN),
            TE_MI_MEAS(LATENCY, "during_storm", MAX, worst, PLAIN),
            TE_MI_MEAS(LATENCY, "recovered", SINGLE, recovered, PLAIN)),
        TE_MI_MEAS_KEYS({"shape", "aborted connections"}),
        TE_MI_COMMENTS({"tool", "isabelle-ts net/abort_storm"})));

    TEST_STEP("Check nothing was left behind");
    if (worst > budget || recovered > budget)
    {
        ERROR("Worst %.3f s, afterwards %.3f s, budget %.3f s", worst,
              recovered, budget);
        ERROR_VERDICT("Answering slowed down beyond the budget under a storm "
                      "of aborted connections");
        TEST_STOP;
    }

    /*
     * How many aborts the path allowed is a property of the path, not of the
     * server, so it is reported rather than judged. What is judged is
     * whether the server kept answering, which the probes above cover.
     */
    RING("%u of %u aborts went through; %u connections never got that far",
         aborted, storm, refused);

    TEST_SUCCESS;

cleanup:

    /*
     * A storm can leave the RPC server itself worse for wear - a connect
     * that outlived the RPC timeout is enough. Tearing it down is best
     * effort: failing the test over the cleanup of a tool would say nothing
     * about the server under test.
     */
    if (pco != NULL && rcf_rpc_server_destroy(pco) != 0)
        WARN("The RPC server could not be torn down after the storm");

    TEST_END;
}
