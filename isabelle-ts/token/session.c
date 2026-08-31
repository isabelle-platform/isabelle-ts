/** @file
 * @brief API Token Group
 *
 * A token is good for one request, and leaves nothing behind.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "token/session"

#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

int
main(int argc, char **argv)
{
    tsapi_session   owner;
    tsapi_session   other;
    tsapi_session   harvested;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    char            token[TSAPI_VALUE_LEN] = "";
    char            path[256];
    char            forbidden[256];

    TEST_START;

    tsapi_evo_analysis_hint("A token must not become a session. The session "
                            "store here is the cookie itself, so an answer "
                            "that carries one hands the caller a credential "
                            "worth more than the token that produced it: "
                            "free of its scopes and beyond revoking it.");

    snprintf(path, sizeof(path), "/itm/list?collection=%s&sort_key=id",
             tsapi_core_collection());
    /* Outside every scope, and reachable by no token at all. */
    snprintf(forbidden, sizeof(forbidden), "/api_token/list");

    TEST_STEP("Issue a narrow token");
    tsapi_session_init(&owner);
    CHECK_RC(tsapi_core_login_user(&owner));
    CHECK_RC(tsapi_core_token_issue(&owner, "session probe", "[\"read\"]",
                                    token, sizeof(token)));

    TEST_STEP("Use it with no session, and keep whatever the answer sets");
    tsapi_session_init(&harvested);
    CHECK_RC(tsapi_core_token_call(&harvested, token, "GET", path, &resp));
    if (resp.status != 200)
        TEST_VERDICT("A permitted token request answered %d", resp.status);

    RING("cookie left behind: '%s'", tsapi_session_cookie(&harvested));

    TEST_STEP("Check the answer handed back no usable session");
    if (tsapi_session_cookie(&harvested)[0] != '\0')
    {
        /* Not decided by the cookie's presence alone: a removal is what
         * purging looks like on the wire. What matters is whether it opens
         * anything. */
        tsapi_http_resp_free(&resp);
        CHECK_RC(tsapi_http_get(&harvested, forbidden, &resp));
        if (resp.status == 200)
        {
            TEST_VERDICT("A token request answered with a session that "
                         "reaches a route no token may reach: the scopes and "
                         "the never-list are both gone, and revoking the "
                         "token would not take it back");
        }
    }

    TEST_STEP("A session and a token together are refused");
    /* The same escalation from two credentials that are each fine alone:
     * attaching the token's identity would overwrite whoever the cookie
     * named, and the answer would carry that instead. */
    tsapi_session_init(&other);
    CHECK_RC(tsapi_core_login_admin(&other));

    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_core_token_call(&other, token, "GET", path, &resp));
    if (resp.status != 400)
    {
        TEST_VERDICT("A request carrying both a session and a token answered "
                     "%d rather than 400", resp.status);
    }

    TEST_STEP("And the session it was sent with still works");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&other, path, &resp));
    if (resp.status != 200)
    {
        TEST_VERDICT("Presenting a token alongside a cookie ended the "
                     "session: an ordinary sign-in answered %d afterwards",
                     resp.status);
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
