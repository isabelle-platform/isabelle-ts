/** @file
 * @brief Authentication Group
 *
 * Whether logging out actually revokes the credential that was issued.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/revocation"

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
    tsapi_session   sess;
    tsapi_session   stolen;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    char            probe[256];

    TEST_START;

    tsapi_evo_analysis_hint("Session revocation: logging out clears the "
                            "cookie in the browser that asked for it. A copy "
                            "taken beforehand - the situation every stolen "
                            "session is - is a different question, and the "
                            "one this test asks.");

    snprintf(probe, sizeof(probe), "/itm/list?collection=%s&sort_key=id",
             tsapi_core_collection());

    TEST_STEP("Log in and take a copy of the credential");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_user(&sess));

    tsapi_session_init(&stolen);
    tsapi_session_set_cookie(&stolen, tsapi_session_cookie(&sess));

    TEST_STEP("Check the copy works while the session is live");
    CHECK_RC(tsapi_http_get(&stolen, probe, &resp));
    if (resp.status != 200)
    {
        ERROR("%s answered %d", probe, resp.status);
        TEST_VERDICT("A copy of a live session cookie was not accepted");
    }

    TEST_STEP("Log out");
    CHECK_RC(tsapi_core_logout(&sess));

    TEST_STEP("Check the original session no longer works");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&sess, probe, &resp));
    if (resp.status != 401)
    {
        ERROR("%s answered %d", probe, resp.status);
        TEST_VERDICT("Logout did not clear the caller's own session");
    }

    TEST_STEP("Replay the copy taken before the logout");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&stolen, probe, &resp));
    RING("Replayed cookie answered %d", resp.status);

    /*
     * Known issue. Sessions live entirely in the cookie: there is no
     * server-side record to invalidate, so a logout only tells the browser
     * to forget the value. Anyone who copied it keeps a working credential
     * until it expires on its own, which means a stolen session cannot be
     * cut short - not by the user logging out, and not by an operator.
     */
    if (resp.status != 401)
    {
        TEST_VERDICT("Session cookie captured before logout is still "
                     "accepted afterwards");
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
