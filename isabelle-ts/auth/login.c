/** @file
 * @brief Authentication Group
 *
 * Which credentials the server accepts.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/login"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Credentials the iteration sends. */
typedef enum auth_scenario {
    AUTH_SCENARIO_VALID_ADMIN,      /**< Administrator, correct password */
    AUTH_SCENARIO_VALID_USER,       /**< Regular user, correct password */
    AUTH_SCENARIO_BAD_PASSWORD,     /**< Existing account, wrong password */
    AUTH_SCENARIO_UNKNOWN_USER,     /**< Account that does not exist */
    AUTH_SCENARIO_INACTIVE_USER,    /**< Provisioned but inactive account */
    AUTH_SCENARIO_INACTIVE_GUESS,   /**< The same, with a wrong password */
} auth_scenario;

#define AUTH_SCENARIO_LIST \
    { "valid_admin",   AUTH_SCENARIO_VALID_ADMIN   }, \
    { "valid_user",    AUTH_SCENARIO_VALID_USER    }, \
    { "bad_password",  AUTH_SCENARIO_BAD_PASSWORD  }, \
    { "unknown_user",  AUTH_SCENARIO_UNKNOWN_USER  }, \
    { "inactive_user", AUTH_SCENARIO_INACTIVE_USER }, \
    { "inactive_guess", AUTH_SCENARIO_INACTIVE_GUESS }

int
main(int argc, char **argv)
{
    auth_scenario   scenario;
    const char     *username;
    const char     *password;
    const char     *expect_email = NULL;
    te_bool         expect_success;
    te_bool         succeeded = FALSE;
    char            error[TSAPI_VALUE_LEN];
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(scenario, AUTH_SCENARIO_LIST);

    tsapi_evo_analysis_hint("Login check: correct credentials open a "
                            "session, everything else is refused, and the "
                            "refusals do not distinguish a wrong password "
                            "from a missing account.");

    TEST_STEP("Build the credentials for this iteration");
    switch (scenario)
    {
        case AUTH_SCENARIO_VALID_ADMIN:
            username = tsapi_core_admin_login();
            password = tsapi_core_admin_password();
            expect_email = tsapi_core_admin_email();
            expect_success = TRUE;
            break;

        case AUTH_SCENARIO_VALID_USER:
            username = tsapi_core_user_login();
            password = tsapi_core_user_password();
            expect_email = tsapi_core_user_email();
            expect_success = TRUE;
            break;

        case AUTH_SCENARIO_BAD_PASSWORD:
            username = tsapi_core_user_login();
            password = "definitely-not-the-password";
            expect_success = FALSE;
            break;

        case AUTH_SCENARIO_UNKNOWN_USER:
            username = "nobody-here";
            password = "definitely-not-the-password";
            expect_success = FALSE;
            break;

        case AUTH_SCENARIO_INACTIVE_USER:
            username = tsapi_core_inactive_login();
            password = tsapi_core_user_password();
            expect_success = FALSE;
            break;

        case AUTH_SCENARIO_INACTIVE_GUESS:
            username = tsapi_core_inactive_login();
            password = "definitely-not-the-password";
            expect_success = FALSE;
            break;

        default:
            TEST_FAIL("Unknown scenario value: %d", scenario);
    }

    TEST_STEP("Send the credentials to /login");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login(&sess, username, password, &succeeded, error,
                              sizeof(error)));
    RING("Login as %s: succeeded=%s, error='%s'", username,
         succeeded ? "true" : "false", error);

    TEST_STEP("Check the outcome against what the account allows");
    if (expect_success && !succeeded)
        TEST_VERDICT("Valid credentials were rejected");
    if (!expect_success && succeeded)
        TEST_VERDICT("Invalid credentials were accepted");

    if (!expect_success)
    {
        TEST_STEP("Check that the refusal carries a message");
        if (error[0] == '\0')
            TEST_VERDICT("Rejected login came back without an error message");

        /*
         * A wrong password and a missing account must be indistinguishable;
         * an inactive account is a deliberate exception, because its owner
         * needs to know why it cannot be used. The owner is who has the
         * password: a guess at it learns nothing.
         */
        if (scenario != AUTH_SCENARIO_INACTIVE_USER &&
            strcmp(error, "Invalid login/password") != 0)
        {
            ERROR("Error message: %s", error);
            TEST_VERDICT("Rejected login revealed why it was rejected");
        }
    }
    else
    {
        TEST_STEP("Check that the session identifies the account");
        CHECK_RC(tsapi_http_get(&sess, "/is_logged_in", &resp));

        if (resp.status != 200)
            TEST_VERDICT("Status endpoint refused an authenticated caller");

        if (tsapi_json_str(&resp, "username", error, sizeof(error)) != 0)
            TEST_VERDICT("Status endpoint returned no username field");

        if (strcmp(error, expect_email) != 0)
        {
            ERROR("Expected %s, got %s", expect_email, error);
            TEST_VERDICT("Session identifies a different account");
        }
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
