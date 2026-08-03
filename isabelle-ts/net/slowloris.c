/** @file
 * @brief Transport Group
 *
 * Connections that send their request slower than any client would.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "net/slowloris"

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

/** Which part of the request the iteration dribbles. */
typedef enum slow_part {
    SLOW_PART_HEADERS,  /**< The headers never finish */
    SLOW_PART_BODY,     /**< The headers finish, the body never does */
} slow_part;

#define SLOW_PART_LIST \
    { "headers", SLOW_PART_HEADERS }, \
    { "body",    SLOW_PART_BODY    }

/**
 * Seconds between two points in time.
 *
 * @param from  Earlier point
 * @param to    Later point
 *
 * @return Difference in seconds.
 */
static double
slow_elapsed(const struct timeval *from, const struct timeval *to)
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
slow_probe(double *seconds)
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
    *seconds = slow_elapsed(&started, &finished);

    return rc;
}

int
main(int argc, char **argv)
{
    slow_part               part;
    rcf_rpc_server         *pco = NULL;
    struct sockaddr_storage addr;
    int                    *socks = NULL;
    te_bool                *alive = NULL;
    unsigned int            count;
    unsigned int            rounds;
    unsigned int            interval_s;
    unsigned int            opened = 0;
    unsigned int            closed_by_server = 0;
    unsigned int            round;
    unsigned int            i;
    char                    opening[512];
    double                  baseline = 0.0;
    double                  worst = 0.0;
    double                  budget;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(part, SLOW_PART_LIST);

    count = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_SLOW_CONNECTIONS", "128"), NULL, 10);
    rounds = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_SLOW_ROUNDS", "6"), NULL, 10);
    interval_s = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_SLOW_INTERVAL", "3"), NULL, 10);
    budget = strtod(tsapi_core_env("TE_ISABELLE_FLOOD_BUDGET", "5.0"), NULL);

    tsapi_evo_analysis_hint("Slow requests: a connection that has begun a "
                            "request and not finished it costs the server "
                            "for as long as the server is willing to wait. "
                            "The question is how long that is, and what it "
                            "costs everybody else meanwhile.");

    RING("%u connections, one byte every %u s for %u rounds", count,
         interval_s, rounds);

    TEST_STEP("Measure a plain request before anything starts");
    CHECK_RC(slow_probe(&baseline));
    RING("Baseline: %.3f s", baseline);

    TEST_STEP("Bring up an RPC server on the agent");
    CHECK_RC(rcf_rpc_server_create(tsapi_core_ta(), "pco_slow", &pco));
    CHECK_RC(tsapi_core_sockaddr(&addr));

    TEST_STEP("Open the connections and begin a request on each");
    switch (part)
    {
        case SLOW_PART_HEADERS:
            /* The header block is never terminated. */
            snprintf(opening, sizeof(opening),
                     "GET /is_logged_in HTTP/1.1\r\nHost: %s:%u\r\n"
                     "X-Padding: ", tsapi_core_host(),
                     (unsigned int)tsapi_core_port());
            break;

        case SLOW_PART_BODY:
            /*
             * The headers are complete and promise a body far larger than
             * anything that follows, so the server waits for the rest.
             */
            snprintf(opening, sizeof(opening),
                     "POST /login HTTP/1.1\r\nHost: %s:%u\r\n"
                     "Content-Type: multipart/form-data; "
                     "boundary=----isabelletsboundary\r\n"
                     "Content-Length: 100000\r\n\r\n", tsapi_core_host(),
                     (unsigned int)tsapi_core_port());
            break;

        default:
            TEST_FAIL("Unknown part value: %d", part);
    }

    socks = TE_ALLOC(count * sizeof(*socks));
    alive = TE_ALLOC(count * sizeof(*alive));

    for (i = 0; i < count; i++)
    {
        socks[i] = -1;

        RPC_AWAIT_ERROR(pco);
        socks[i] = rpc_socket(pco, RPC_PF_INET, RPC_SOCK_STREAM,
                              RPC_PROTO_DEF);
        if (socks[i] < 0)
        {
            RING("The agent ran out of sockets after %u connections", i);
            break;
        }

        RPC_AWAIT_ERROR(pco);
        if (rpc_connect(pco, socks[i], SA(&addr)) < 0)
        {
            RING("Connection %u was refused", i);
            RPC_AWAIT_ERROR(pco);
            (void)rpc_close(pco, socks[i]);
            socks[i] = -1;
            break;
        }

        RPC_AWAIT_ERROR(pco);
        if (rpc_send(pco, socks[i], opening, strlen(opening), 0) < 0)
        {
            alive[i] = FALSE;
            continue;
        }

        alive[i] = TRUE;
        opened++;
    }
    RING("Opened %u connections", opened);

    if (opened == 0)
        TEST_FAIL("Not a single slow connection could be opened");

    TEST_STEP("Dribble a byte at a time and watch what it costs");
    for (round = 0; round < rounds; round++)
    {
        double probe = 0.0;

        te_motivated_sleep(interval_s, "letting the slow requests age");

        for (i = 0; i < count; i++)
        {
            if (socks[i] < 0 || !alive[i])
                continue;

            RPC_AWAIT_ERROR(pco);
            if (rpc_send(pco, socks[i], "x", 1, 0) < 0)
            {
                alive[i] = FALSE;
                closed_by_server++;
            }
        }

        if (slow_probe(&probe) != 0)
        {
            ERROR_VERDICT("The server stopped serving other clients while "
                          "slow requests were in flight");
            break;
        }

        if (probe > worst)
            worst = probe;

        RING("Round %u: %u connections still up, a plain request took "
             "%.3f s", round, opened - closed_by_server, probe);
    }

    TEST_STEP("Record the measurements");
    CHECK_RC(te_mi_log_meas(
        "isabelle-ts",
        TE_MI_MEAS_V(
            TE_MI_MEAS(LATENCY, "baseline", SINGLE, baseline, PLAIN),
            TE_MI_MEAS(LATENCY, "under_slow_requests", MAX, worst, PLAIN),
            TE_MI_MEAS(TIME, "connections_held", SINGLE,
                       (double)(opened - closed_by_server), PLAIN)),
        TE_MI_MEAS_KEYS({"shape", "slow request"}),
        TE_MI_COMMENTS({"tool", "isabelle-ts net/slowloris"})));

    TEST_STEP("Check other clients were served throughout");
    if (worst > budget)
    {
        ERROR("A plain request took up to %.3f s, budget is %.3f s", worst,
              budget);
        ERROR_VERDICT("Answering other clients took longer than the budget "
                      "while slow requests were in flight");
    }

    TEST_STEP("Check the server does not hold unfinished requests forever");
    RING("%u of %u slow connections were closed by the server after %u s",
         closed_by_server, opened, rounds * interval_s);
    if (closed_by_server == 0)
    {
        ERROR_VERDICT("The server held every unfinished request open for the "
                      "whole test");
    }

    if (worst > budget || closed_by_server == 0)
        TEST_STOP;

    TEST_SUCCESS;

cleanup:

    if (pco != NULL && socks != NULL)
    {
        for (i = 0; i < count; i++)
        {
            if (socks[i] >= 0)
            {
                RPC_AWAIT_ERROR(pco);
                (void)rpc_close(pco, socks[i]);
            }
        }
    }
    free(socks);
    free(alive);

    /*
     * Best effort: an RPC server that has just held hundreds of sockets can
     * refuse to go quietly, and failing the test over the cleanup of a tool
     * would say nothing about the server under test.
     */
    if (pco != NULL && rcf_rpc_server_destroy(pco) != 0)
        WARN("The RPC server could not be torn down");

    TEST_END;
}
