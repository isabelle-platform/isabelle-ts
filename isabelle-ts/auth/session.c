/** @file
 * @brief Authentication Group
 *
 * What a session reports, and that logout ends it.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/session"

#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Account the iteration logs in as. */
typedef enum auth_role {
    AUTH_ROLE_ADMIN,    /**< Seeded administrator */
    AUTH_ROLE_USER,     /**< Seeded regular user */
} auth_role;

#define AUTH_ROLE_LIST \
    { "admin", AUTH_ROLE_ADMIN }, \
    { "user",  AUTH_ROLE_USER  }

int
main(int argc, char **argv)
{
    auth_role       role;
    const char     *email;
    te_bool         expect_admin;
    char            protected_path[256];
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    char            value[TSAPI_VALUE_LEN];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(role, AUTH_ROLE_LIST);

    tsapi_evo_analysis_hint("Session check: the server reports the identity "
                            "and the roles of the caller, and a logout takes "
                            "both away.");

    TEST_STEP("Pick the account and the endpoint to probe with");
    switch (role)
    {
        case AUTH_ROLE_ADMIN:
            email = tsapi_core_admin_email();
            expect_admin = TRUE;
            snprintf(protected_path, sizeof(protected_path),
                     "/setting/list");
            break;

        case AUTH_ROLE_USER:
            email = tsapi_core_user_email();
            expect_admin = FALSE;
            snprintf(protected_path, sizeof(protected_path),
                     "/itm/list?collection=%s", tsapi_core_collection());
            break;

        default:
            TEST_FAIL("Unknown role value: %d", role);
    }

    TEST_STEP("Log in");
    tsapi_session_init(&sess);
    if (role == AUTH_ROLE_ADMIN)
        CHECK_RC(tsapi_core_login_admin(&sess));
    else
        CHECK_RC(tsapi_core_login_user(&sess));

    TEST_STEP("Check the identity and the roles the session carries");
    CHECK_RC(tsapi_http_get(&sess, "/is_logged_in", &resp));
    if (resp.status != 200)
        TEST_VERDICT("Status endpoint refused an authenticated caller");

    if (tsapi_json_str(&resp, "username", value, sizeof(value)) != 0 ||
        strcmp(value, email) != 0)
    {
        ERROR("Expected %s, got %s", email, value);
        TEST_VERDICT("Session identifies a different account");
    }

    if (tsapi_json_array_has(&resp, "role", "admin") != expect_admin)
    {
        if (expect_admin)
        {
            TEST_VERDICT("Administrator session does not carry the admin "
                         "role");
        }
        else
        {
            TEST_VERDICT("Regular user session carries the admin role");
        }
    }

    TEST_STEP("Check that a protected endpoint is readable");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&sess, protected_path, &resp));
    if (resp.status != 200)
    {
        ERROR("%s answered %d", protected_path, resp.status);
        TEST_VERDICT("Protected endpoint refused a session that should have "
                     "access");
    }

    TEST_STEP("Log out");
    CHECK_RC(tsapi_core_logout(&sess));

    TEST_STEP("Check that the session no longer identifies anybody");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&sess, "/is_logged_in", &resp));
    if (resp.status != 200)
        TEST_VERDICT("Status endpoint stopped answering after logout");

    if (tsapi_json_str(&resp, "username", value, sizeof(value)) != 0)
        TEST_VERDICT("Status endpoint returned no username field");

    if (value[0] != '\0')
    {
        ERROR("Still reported as %s", value);
        TEST_VERDICT("Logout left the session usable");
    }

    TEST_STEP("Check that the protected endpoint is refused again");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&sess, protected_path, &resp));
    if (resp.status != 401)
    {
        ERROR("%s answered %d", protected_path, resp.status);
        TEST_VERDICT("Protected endpoint still answers after logout");
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
