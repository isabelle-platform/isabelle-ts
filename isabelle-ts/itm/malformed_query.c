/** @file
 * @brief Item Storage Group
 *
 * What the item endpoints do with a query string they cannot parse.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "itm/malformed_query"

#include <stdio.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Request the iteration sends. */
typedef enum itm_malformed {
    ITM_MALFORMED_LIST_ID,      /**< Listing with a non-numeric identifier */
    ITM_MALFORMED_LIST_LIMIT,   /**< Listing with a non-numeric limit */
    ITM_MALFORMED_NO_COLLECTION,/**< Listing that names no collection */
    ITM_MALFORMED_UNKNOWN_COLL, /**< Listing of a collection that does not exist */
    ITM_MALFORMED_EDIT_ID,      /**< Edit with a non-numeric identifier */
    ITM_MALFORMED_DEL_ID,       /**< Removal with a non-numeric identifier */
} itm_malformed;

#define ITM_MALFORMED_LIST \
    { "list_id",       ITM_MALFORMED_LIST_ID       }, \
    { "list_limit",    ITM_MALFORMED_LIST_LIMIT    }, \
    { "no_collection", ITM_MALFORMED_NO_COLLECTION }, \
    { "unknown_coll",  ITM_MALFORMED_UNKNOWN_COLL  }, \
    { "edit_id",       ITM_MALFORMED_EDIT_ID       }, \
    { "del_id",        ITM_MALFORMED_DEL_ID        }

int
main(int argc, char **argv)
{
    itm_malformed    query;
    tsapi_session    sess;
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field field = { "item", "{\"strs\":{\"name\":\"ts-bad\"}}" };
    char             path[256];
    te_errno         request_rc;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(query, ITM_MALFORMED_LIST);

    tsapi_evo_analysis_hint("Malformed queries: a query string a client can "
                            "write by hand must produce an answer - a "
                            "refusal is fine, silence is not, because a "
                            "request that dies without a response is a "
                            "handler that crashed.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Issue the malformed request");
    switch (query)
    {
        case ITM_MALFORMED_LIST_ID:
            snprintf(path, sizeof(path), "/itm/list?collection=%s&id=abc",
                     tsapi_core_collection());
            request_rc = tsapi_http_get(&sess, path, &resp);
            break;

        case ITM_MALFORMED_LIST_LIMIT:
            snprintf(path, sizeof(path),
                     "/itm/list?collection=%s&sort_key=id&limit=lots",
                     tsapi_core_collection());
            request_rc = tsapi_http_get(&sess, path, &resp);
            break;

        case ITM_MALFORMED_NO_COLLECTION:
            snprintf(path, sizeof(path), "/itm/list?sort_key=id");
            request_rc = tsapi_http_get(&sess, path, &resp);
            break;

        case ITM_MALFORMED_UNKNOWN_COLL:
            snprintf(path, sizeof(path),
                     "/itm/list?collection=no_such_collection&sort_key=id");
            request_rc = tsapi_http_get(&sess, path, &resp);
            break;

        case ITM_MALFORMED_EDIT_ID:
            snprintf(path, sizeof(path),
                     "/itm/edit?collection=%s&merge=false&id=abc",
                     tsapi_core_collection());
            request_rc = tsapi_http_post_form(&sess, path, &field, 1, &resp);
            break;

        case ITM_MALFORMED_DEL_ID:
            snprintf(path, sizeof(path),
                     "/itm/del?collection=%s&merge=false&id=abc",
                     tsapi_core_collection());
            request_rc = tsapi_http_post_form(&sess, path, NULL, 0, &resp);
            break;

        default:
            TEST_FAIL("Unknown query value: %d", query);
    }
    RING("Request: %s", path);

    TEST_STEP("Check the server is still answering");
    /*
     * Do this before judging the answer itself: whatever the endpoint made
     * of the query, a request that takes the server with it is the more
     * serious result, and the one worth reporting first.
     */
    {
        tsapi_http_resp health = TSAPI_HTTP_RESP_INIT;
        te_errno        health_rc;

        health_rc = tsapi_http_get(NULL, "/is_logged_in", &health);
        if (health_rc != 0 || health.status != 200)
        {
            tsapi_http_resp_free(&health);
            TEST_VERDICT("The server stopped answering after a malformed "
                         "query");
        }
        tsapi_http_resp_free(&health);
    }

    TEST_STEP("Check the malformed request got an answer of its own");
    /*
     * Known issue for the write endpoints. They parse the query string with
     * an unwrap, so a non-numeric identifier panics the handler: the client
     * sees the connection close with no status at all, which no client can
     * tell apart from a network failure. The read endpoint gets this right
     * and answers 400.
     */
    if (request_rc != 0)
    {
        TEST_VERDICT("A malformed query string left the request without a "
                     "response");
    }

    RING("Endpoint answered %d", resp.status);
    if (resp.status != 400)
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("A malformed query string was not refused with 400");
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
