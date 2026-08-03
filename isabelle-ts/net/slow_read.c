/** @file
 * @brief Transport Group
 *
 * Clients that ask for an answer and then refuse to read it.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "net/slow_read"

#include <inttypes.h>
#include <stdint.h>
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
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Size of the receive buffer the slow readers ask for. */
#define SLOW_READ_RCVBUF 512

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
    rcf_rpc_server         *pco = NULL;
    struct sockaddr_storage addr;
    tsapi_session           sess;
    te_string               request = TE_STRING_INIT;
    int                    *socks = NULL;
    unsigned int            count;
    unsigned int            items;
    unsigned int            hold_s;
    unsigned int            opened = 0;
    unsigned int            i;
    uint64_t               *ids = NULL;
    unsigned int            created = 0;
    double                  baseline = 0.0;
    double                  under_load = 0.0;
    double                  recovered = 0.0;
    double                  budget;

    TEST_START;

    count = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_SLOW_READERS", "64"), NULL, 10);
    items = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_SLOW_ITEMS", "200"), NULL, 10);
    hold_s = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_SLOW_HOLD", "10"), NULL, 10);
    budget = strtod(tsapi_core_env("TE_ISABELLE_FLOOD_BUDGET", "5.0"), NULL);

    tsapi_evo_analysis_hint("Slow readers: a client that asks for a large "
                            "answer and then stops reading makes the server "
                            "hold that answer. The request costs the client "
                            "nothing; the answer costs the server memory for "
                            "as long as the client cares to wait.");

    TEST_STEP("Log in and fill the collection");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));
    CHECK_RC(tsapi_core_collection_wipe(&sess, tsapi_core_collection(),
                                        NULL));

    ids = TE_ALLOC(items * sizeof(*ids));
    for (i = 0; i < items; i++)
    {
        char body[256];

        snprintf(body, sizeof(body),
                 "{\"strs\":{\"name\":\"ts-slowread-%u\","
                 "\"filler\":\"%s\"}}", i,
                 "0123456789012345678901234567890123456789"
                 "0123456789012345678901234567890123456789");
        CHECK_RC(tsapi_core_item_add(&sess, tsapi_core_collection(), body,
                                     &ids[i]));
        created++;
    }
    RING("Created %u items so that a listing is worth reading slowly",
         created);

    TEST_STEP("Measure a plain request before anything starts");
    CHECK_RC(slow_probe(&baseline));
    RING("Baseline: %.3f s", baseline);

    TEST_STEP("Bring up an RPC server on the agent");
    CHECK_RC(rcf_rpc_server_create(tsapi_core_ta(), "pco_slow_read", &pco));
    CHECK_RC(tsapi_core_sockaddr(&addr));

    CHECK_RC(te_string_append(&request,
                              "GET /itm/list?collection=%s&sort_key=id "
                              "HTTP/1.1\r\nHost: %s:%u\r\nCookie: %s\r\n"
                              "Connection: close\r\n\r\n",
                              tsapi_core_collection(), tsapi_core_host(),
                              (unsigned int)tsapi_core_port(),
                              tsapi_session_cookie(&sess)));

    TEST_STEP("Ask for the listing from connections that will not read it");
    socks = TE_ALLOC(count * sizeof(*socks));
    for (i = 0; i < count; i++)
    {
        socks[i] = -1;

        RPC_AWAIT_ERROR(pco);
        socks[i] = rpc_socket(pco, RPC_PF_INET, RPC_SOCK_STREAM,
                              RPC_PROTO_DEF);
        if (socks[i] < 0)
            break;

        /*
         * A tiny receive buffer is what turns "not reading" into pressure:
         * the window closes after a few hundred bytes and everything the
         * server still owes stays on the server.
         */
        RPC_AWAIT_ERROR(pco);
        (void)rpc_setsockopt_int(pco, socks[i], RPC_SO_RCVBUF,
                                 SLOW_READ_RCVBUF);

        RPC_AWAIT_ERROR(pco);
        if (rpc_connect(pco, socks[i], SA(&addr)) < 0)
        {
            RPC_AWAIT_ERROR(pco);
            (void)rpc_close(pco, socks[i]);
            socks[i] = -1;
            break;
        }

        RPC_AWAIT_ERROR(pco);
        if (rpc_send(pco, socks[i], request.ptr, request.len, 0) < 0)
            continue;

        opened++;
    }
    RING("Opened %u connections that asked for the listing and stopped there",
         opened);

    if (opened == 0)
        TEST_FAIL("Not a single slow reader could be opened");

    TEST_STEP("Check other clients are still served");
    te_motivated_sleep(hold_s, "letting the undelivered answers pile up");

    if (slow_probe(&under_load) != 0)
    {
        ERROR_VERDICT("The server stopped serving other clients while "
                      "answers went unread");
    }
    RING("A plain request took %.3f s while %u answers went unread",
         under_load, opened);

    TEST_STEP("Let the readers go and check the server recovers");
    for (i = 0; i < count; i++)
    {
        if (socks[i] >= 0)
        {
            RPC_AWAIT_ERROR(pco);
            (void)rpc_close(pco, socks[i]);
            socks[i] = -1;
        }
    }
    opened = 0;

    {
        struct timeval  release;
        struct timeval  answered;
        unsigned int    attempt;
        double          probe = 0.0;
        te_bool         back = FALSE;

        gettimeofday(&release, NULL);
        for (attempt = 0; attempt < 24; attempt++)
        {
            if (slow_probe(&probe) == 0)
            {
                back = TRUE;
                break;
            }
            te_motivated_sleep(5, "waiting for the server to come back");
        }
        gettimeofday(&answered, NULL);
        recovered = slow_elapsed(&release, &answered);

        if (!back)
            TEST_VERDICT("The server never came back after the slow readers "
                         "went away");
    }
    RING("The server answered again %.3f s after the readers were released",
         recovered);

    TEST_STEP("Record the measurements");
    CHECK_RC(te_mi_log_meas(
        "isabelle-ts",
        TE_MI_MEAS_V(
            TE_MI_MEAS(LATENCY, "baseline", SINGLE, baseline, PLAIN),
            TE_MI_MEAS(LATENCY, "under_slow_readers", SINGLE, under_load,
                       PLAIN),
            TE_MI_MEAS(LATENCY, "recovered", SINGLE, recovered, PLAIN)),
        TE_MI_MEAS_KEYS({"shape", "slow reader"}),
        TE_MI_COMMENTS({"tool", "isabelle-ts net/slow_read"})));

    if (under_load > budget)
    {
        ERROR("A plain request took %.3f s, budget is %.3f s", under_load,
              budget);
        ERROR_VERDICT("Answering other clients took longer than the budget "
                      "while answers went unread");
        TEST_STOP;
    }

    /*
     * Known to be intermittent. Most runs answer again immediately; some
     * take more than a minute, with the delay in the connect rather than in
     * the answer - the server stops accepting while it disposes of the
     * responses nobody read. Both outcomes are recorded as expected, and the
     * measurement above is what says which one this run saw.
     */
    if (recovered > budget)
    {
        ERROR("Coming back took %.3f s, budget is %.3f s", recovered,
              budget);
        ERROR_VERDICT("The server did not recover once the slow readers went "
                      "away");
        TEST_STOP;
    }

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
    free(ids);
    te_string_free(&request);

    /*
     * Best effort: an RPC server that has just held hundreds of sockets can
     * refuse to go quietly, and failing the test over the cleanup of a tool
     * would say nothing about the server under test.
     */
    if (pco != NULL && rcf_rpc_server_destroy(pco) != 0)
        WARN("The RPC server could not be torn down");

    (void)tsapi_core_collection_wipe(&sess, tsapi_core_collection(), NULL);

    TEST_END;
}
