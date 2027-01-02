/** @file
 * @brief Item Storage Group
 *
 * Identifiers handed out to items created at the same moment.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "itm/concurrency"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tapi_rpc.h"
#include "tapi_rpc_socket.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"
#include "tsapi_store.h"

/** Hypothesis this test settles. */
#define CONCURRENCY_HYPOTHESIS "concurrent-item-creation-answers-every-writer"

/** The longest tolerated gap between connecting and sending, ms. */
#define ITM_MAX_GAP_MS 4000

/** Number of clients creating an item at the same moment. */
#define ITM_WRITERS 16

/** One client of the fleet. */
typedef struct itm_writer {
    rcf_rpc_server *pco;        /**< The agent's RPC server driving it */
    int             sock;       /**< Its connection to the server */
    te_string       request;    /**< The request it will send */
    uint64_t        id;         /**< Identifier the server assigned */
    te_bool         answered;   /**< Whether an answer came back */
} itm_writer;

int
main(int argc, char **argv)
{
    const char   *collection;
    tsapi_session sess;
    itm_writer    writers[ITM_WRITERS];
    uint64_t      listed[ITM_WRITERS * 4];
    unsigned int  i;
    unsigned int  j;
    unsigned int  ready = 0;
    size_t        num = 0;
    uint64_t      total = 0;
    uint64_t      connected[ITM_WRITERS];
    uint64_t      sent[ITM_WRITERS];
    uint64_t      max_gap = 0;

    TEST_START;

    collection = tsapi_core_collection();

    tsapi_evo_analysis_hint("Concurrent creation: identifiers are handed out "
                            "by the store, and every request that comes back "
                            "with one is a promise that an item now exists "
                            "under it. Requests that arrive together must "
                            "not be given the same promise. The requests are "
                            "written from a fleet of the agent's RPC "
                            "servers, all fired before any answer is read, "
                            "so they really do arrive together.");

    memset(writers, 0, sizeof(writers));
    for (i = 0; i < ITM_WRITERS; i++)
    {
        writers[i].sock = -1;
        writers[i].request = (te_string)TE_STRING_INIT;
    }

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Start the collection from empty");
    CHECK_RC(tsapi_core_collection_wipe(&sess, collection, NULL));

    TEST_STEP("Bring up every RPC server first");
    for (i = 0; i < ITM_WRITERS; i++)
        CHECK_RC(tsapi_http_pco_get(i, &writers[i].pco));

    TEST_STEP("Build every request");
    for (i = 0; i < ITM_WRITERS; i++)
    {
        tsapi_http_field field;
        char             body[160];
        char             path[256];

        snprintf(body, sizeof(body),
                 "{\"strs\":{\"name\":\"ts-conc-%u\"}}", i);
        snprintf(path, sizeof(path), "/itm/edit?collection=%s&merge=false",
                 collection);

        field.name = "item";
        field.value = body;
        CHECK_RC(tsapi_http_build_form(&writers[i].request, &sess, path,
                                       &field, 1));
    }

    TEST_STEP("Connect every client, with nothing else in between");
    for (i = 0; i < ITM_WRITERS; i++)
    {
        CHECK_RC(tsapi_http_open(writers[i].pco, &writers[i].sock));
        connected[i] = tsapi_now_ms();
        ready++;
    }
    RING("%u clients connected and holding a request each", ready);

    TEST_STEP("Fire every request without waiting for any answer");
    /*
     * The asynchronous form of the call: the agent is told to send and the
     * test moves on, so the last request leaves before the first answer is
     * back. Waiting for each answer in turn - which is what a single client
     * does - would spread the requests out and never ask the question.
     */
    for (i = 0; i < ITM_WRITERS; i++)
    {
        writers[i].pco->op = RCF_RPC_CALL;
        RPC_AWAIT_ERROR(writers[i].pco);
        sent[i] = tsapi_now_ms();
        (void)rpc_send(writers[i].pco, writers[i].sock,
                       writers[i].request.ptr, writers[i].request.len, 0);
    }

    for (i = 0; i < ITM_WRITERS; i++)
    {
        if (sent[i] - connected[i] > max_gap)
            max_gap = sent[i] - connected[i];
    }
    TEST_ARTIFACT("Hypothesis %s: largest gap between connect and send was "
                  "%" PRIu64 " ms", CONCURRENCY_HYPOTHESIS, max_gap);
    if (max_gap >= ITM_MAX_GAP_MS)
        TEST_FAIL("The writers sat connected for %" PRIu64 " ms before "
                  "they were sent", max_gap);

    TEST_STEP("Collect the sends");
    for (i = 0; i < ITM_WRITERS; i++)
    {
        writers[i].pco->op = RCF_RPC_WAIT;
        RPC_AWAIT_ERROR(writers[i].pco);
        if (rpc_send(writers[i].pco, writers[i].sock, writers[i].request.ptr,
                     writers[i].request.len, 0) < 0)
        {
            ERROR("Writer %u could not send its request", i);
            TEST_VERDICT("A concurrent creation could not be sent");
        }
    }

    TEST_STEP("Read what each client was told");
    for (i = 0; i < ITM_WRITERS; i++)
    {
        tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;

        writers[i].id = UINT64_MAX;

        if (tsapi_http_read(writers[i].pco, writers[i].sock, &resp) != 0)
        {
            tsapi_http_resp_free(&resp);
            ERROR("Hypothesis %s: writer %u got no answer",
                  CONCURRENCY_HYPOTHESIS, i);
            TEST_VERDICT("A concurrent creation went unanswered");
        }

        if (resp.status != 200 ||
            !tsapi_json_bool(&resp, "succeeded", FALSE))
        {
            RING("Writer %u: status %d, body %s", i, resp.status,
                 resp.body.ptr);
            tsapi_http_resp_free(&resp);
            TEST_VERDICT("A concurrent creation failed outright");
        }

        if (tsapi_json_u64(&resp, "id", &writers[i].id) != 0)
        {
            tsapi_http_resp_free(&resp);
            TEST_VERDICT("A concurrent creation came back without an "
                         "identifier");
        }
        writers[i].answered = TRUE;
        RING("Writer %u was given id %" PRIu64, i, writers[i].id);

        tsapi_http_resp_free(&resp);
    }

    TEST_STEP("Check no two creations were given the same identifier");
    for (i = 0; i < ITM_WRITERS; i++)
    {
        for (j = i + 1; j < ITM_WRITERS; j++)
        {
            if (writers[i].id == writers[j].id)
            {
                ERROR("Hypothesis %s: writers %u and %u were both given id "
                      "%" PRIu64, CONCURRENCY_HYPOTHESIS, i, j,
                      writers[i].id);
                TEST_VERDICT("Two concurrent creations got the same id");
            }
        }
    }

    TEST_STEP("Check every created item is there and reachable");
    {
        tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;

        CHECK_RC(tsapi_core_item_list(&sess, collection, "sort_key=id",
                                      &resp));
        if (resp.status != 200)
        {
            tsapi_http_resp_free(&resp);
            TEST_VERDICT("The collection cannot be listed after the writes");
        }

        CHECK_RC(tsapi_core_list_ids(&resp, listed, TE_ARRAY_LEN(listed),
                                     &num));
        if (tsapi_json_u64(&resp, "total_count", &total) != 0)
        {
            tsapi_http_resp_free(&resp);
            TEST_VERDICT("Listing returned no total count");
        }
        tsapi_http_resp_free(&resp);
    }

    RING("%u writers, %zu distinct identifiers listed, total count %" PRIu64,
         ITM_WRITERS, num, total);

    if (num != ITM_WRITERS)
    {
        TEST_VERDICT("The collection holds fewer distinct items than were "
                     "created");
    }

    if (total != ITM_WRITERS)
    {
        TEST_VERDICT("The stored item count does not match the number of "
                     "creations");
    }

    TEST_STEP("Empty the collection again");
    CHECK_RC(tsapi_core_collection_wipe(&sess, collection, NULL));

    TEST_ARTIFACT("Hypothesis %s: %u writers each got an answer and a "
                  "distinct id", CONCURRENCY_HYPOTHESIS, ITM_WRITERS);

    TEST_SUCCESS;

cleanup:

    for (i = 0; i < ITM_WRITERS; i++)
    {
        if (writers[i].sock >= 0)
            tsapi_http_close(writers[i].pco, writers[i].sock);
        te_string_free(&writers[i].request);
    }

    (void)tsapi_core_collection_wipe(&sess, tsapi_core_collection(), NULL);

    TEST_END;
}
