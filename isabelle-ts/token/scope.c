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

/** Route that answers its caller according to who that is. */
#define TOKEN_SETTINGS_PATH "/setting/list"

/** Value of a setting only an administrator is given. */
#define TOKEN_PRIVATE "ts-token-for-administrators"

int
main(int argc, char **argv)
{
    const char     *who = NULL;
    const char     *scopes = NULL;
    const char     *method = NULL;
    const char     *path = NULL;
    const char     *collection = NULL;
    unsigned int    expect_status;
    tsapi_session   sess;
    char            token[TSAPI_VALUE_LEN] = "";
    char            resolved[512];
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    tsapi_session    admin;
    tsapi_http_field field = { "item", NULL };
    te_bool          written = FALSE;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_STRING_PARAM(who);
    TEST_GET_STRING_PARAM(scopes);
    TEST_GET_STRING_PARAM(method);
    TEST_GET_STRING_PARAM(path);
    TEST_GET_STRING_PARAM(collection);
    TEST_GET_UINT_PARAM(expect_status);

    tsapi_evo_analysis_hint("Token scopes: a credential opens the routes and "
                            "collections it was issued for, and answers 403 "
                            "everywhere else.");

    /* `own` stands for the collection this deployment tests with, so the
     * cases read the same whatever it is called. The identifier is one
     * nothing uses, so a permitted deletion changes nothing. */
    if (strcmp(collection, "none") == 0)
        snprintf(resolved, sizeof(resolved), "%s", path);
    else
        snprintf(resolved, sizeof(resolved), "%s?collection=%s%s", path,
                 strcmp(collection, "own") == 0 ? tsapi_core_collection() :
                                                  collection,
                 strcmp(path, "/itm/del") == 0 ? "&id=999999" :
                                                 "&sort_key=id");

    if (strcmp(path, TOKEN_SETTINGS_PATH) == 0)
    {
        TEST_STEP("Store a setting only an administrator is given");
        tsapi_session_init(&admin);
        CHECK_RC(tsapi_core_login_admin(&admin));
        field.value = "{\"strs\":{\"ts_private\":\"" TOKEN_PRIVATE "\"}}";
        CHECK_RC(tsapi_http_post_form(&admin, "/setting/edit", &field, 1,
                                      &resp));
        if (resp.status != 200)
            TEST_VERDICT("Administrator cannot write the settings");
        written = TRUE;
        tsapi_http_resp_free(&resp);
    }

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

    if (written)
    {
        te_bool given = tsapi_http_body_has(&resp, TOKEN_PRIVATE);

        TEST_STEP("Check the token was given what its owner would be");
        if (strcmp(who, "admin") == 0 && !given)
            TEST_VERDICT("An administrator's token is not given every "
                         "setting");
        if (strcmp(who, "admin") != 0 && given)
            TEST_VERDICT("A token was given a setting its owner may not "
                         "read");
    }

    TEST_SUCCESS;

cleanup:

    if (written)
    {
        tsapi_http_resp_free(&resp);
        field.value = "{}";
        CLEANUP_CHECK_RC(tsapi_http_post_form(&admin, "/setting/edit",
                                              &field, 1, &resp));
    }

    tsapi_http_resp_free(&resp);

    TEST_END;
}
