/** @file
 * @brief Authentication Group
 *
 * Roles come from role flags that are actually set to true.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/role_flags"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Shape of the account the iteration provisions. */
typedef enum auth_flavour {
    AUTH_FLAVOUR_EXPLICIT_FALSE,    /**< role_is_admin present, set to false */
    AUTH_FLAVOUR_INACTIVE_ADMIN,    /**< admin, but never activated */
} auth_flavour;

#define AUTH_FLAVOUR_LIST \
    { "explicit_false", AUTH_FLAVOUR_EXPLICIT_FALSE }, \
    { "inactive_admin", AUTH_FLAVOUR_INACTIVE_ADMIN }

int
main(int argc, char **argv)
{
    auth_flavour    flavour;
    const char     *login;
    const char     *bools;
    te_bool         may_log_in;
    char            email[TSAPI_VALUE_LEN];
    tsapi_session   admin;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    uint64_t        id = UINT64_MAX;
    te_bool         created = FALSE;
    te_bool         succeeded = FALSE;
    char            error[TSAPI_VALUE_LEN];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(flavour, AUTH_FLAVOUR_LIST);

    tsapi_evo_analysis_hint("Role flags: a role is granted by a flag that is "
                            "set to true, and an account that carries the "
                            "flag with the value false must be treated as "
                            "not having the role at all.");

    TEST_STEP("Pick the account shape for this iteration");
    switch (flavour)
    {
        case AUTH_FLAVOUR_EXPLICIT_FALSE:
            login = "tsflagfalse";
            bools = "{\"role_is_active\":true,\"role_is_admin\":false}";
            may_log_in = TRUE;
            break;

        case AUTH_FLAVOUR_INACTIVE_ADMIN:
            login = "tsflaginactive";
            bools = "{\"role_is_active\":false,\"role_is_admin\":true}";
            may_log_in = FALSE;
            break;

        default:
            TEST_FAIL("Unknown flavour value: %d", flavour);
    }
    snprintf(email, sizeof(email), "%s@isabelle.test", login);

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&admin);
    CHECK_RC(tsapi_core_login_admin(&admin));

    TEST_STEP("Provision the account");
    CHECK_RC(tsapi_core_user_add(&admin, login, email, bools, &id));
    created = TRUE;

    TEST_STEP("Try to log in as it");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login(&sess, login, tsapi_core_user_password(),
                              &succeeded, error, sizeof(error)));
    RING("Login as %s: succeeded=%s, error='%s'", login,
         succeeded ? "true" : "false", error);

    if (may_log_in != succeeded)
    {
        if (may_log_in)
            TEST_VERDICT("An active account was not allowed to log in");
        else
            TEST_VERDICT("An account that was never activated was allowed "
                         "to log in");
    }

    if (succeeded)
    {
        TEST_STEP("Check the role list carries no role the flags deny");
        CHECK_RC(tsapi_http_get(&sess, "/is_logged_in", &resp));
        RING("Reported roles: %s", resp.body.ptr);

        if (tsapi_json_array_has(&resp, "role", "admin"))
        {
            TEST_VERDICT("A role flag set to false was reported as a granted "
                         "role");
        }
        if (!tsapi_json_array_has(&resp, "role", "active"))
            TEST_VERDICT("A role flag set to true was not reported");

        TEST_STEP("Check the account cannot reach administrator endpoints");
        tsapi_http_resp_free(&resp);
        CHECK_RC(tsapi_http_get(&sess, "/setting/list", &resp));
        if (resp.status != 403)
        {
            ERROR("/setting/list answered %d", resp.status);
            TEST_VERDICT("An account without the admin role reached an "
                         "administrator endpoint");
        }
    }

    TEST_STEP("Remove the provisioned account");
    CHECK_RC(tsapi_core_user_del(&admin, id));
    created = FALSE;

    TEST_SUCCESS;

cleanup:

    if (created)
        (void)tsapi_core_user_del(&admin, id);

    tsapi_http_resp_free(&resp);

    TEST_END;
}
