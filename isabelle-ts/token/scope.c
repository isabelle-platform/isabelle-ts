/** @file
 * @brief API Token Group
 *
 * A token opens what it was issued for, and refuses the rest.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "token/scope"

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
    const char     *who = NULL;
    const char     *scopes = NULL;
    const char     *method = NULL;
    const char     *path = NULL;
    unsigned int    expect_status;
    tsapi_session   sess;
    char            token[TSAPI_VALUE_LEN] = "";
    char            resolved[512];
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_STRING_PARAM(who);
    TEST_GET_STRING_PARAM(scopes);
    TEST_GET_STRING_PARAM(method);
    TEST_GET_STRING_PARAM(path);
    TEST_GET_UINT_PARAM(expect_status);

    tsapi_evo_analysis_hint("Token scopes: a credential opens the routes and "
                            "collections it was issued for, and answers 403 "
                            "everywhere else.");

    /* `%s` in a path stands for the collection this deployment tests with,
     * so the cases read the same whatever it is called. */
    snprintf(resolved, sizeof(resolved), path, tsapi_core_collection());

    TEST_STEP("Log in and issue a token with the stated scopes");
    tsapi_session_init(&sess);
    /* Whose token it is matters as much as what it may do: a token never
     * reaches what its owner could not, so the same scope means different
     * things in different hands. */
    if (strcmp(who, "admin") == 0)
        CHECK_RC(tsapi_core_login_admin(&sess));
    else
        CHECK_RC(tsapi_core_login_user(&sess));
    CHECK_RC(tsapi_core_token_issue(&sess, "scope", scopes, token,
                                    sizeof(token)));

    TEST_STEP("Call the route with the token and no session at all");
    CHECK_RC(tsapi_core_token_call(NULL, token, method, resolved, &resp));

    RING("%s: %s %s with scopes %s answered %d", who, method, resolved,
         scopes, resp.status);

    TEST_STEP("Check the answer");
    if (resp.status != (int)expect_status)
    {
        TEST_VERDICT("%s %s answered %d where %u was expected: a token that "
                     "opens more than it was issued for is worth no less "
                     "than the password it stands in for",
                     method, resolved, resp.status, expect_status);
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
