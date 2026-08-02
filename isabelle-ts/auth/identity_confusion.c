/** @file
 * @brief Authentication Group
 *
 * An account whose login is somebody else's e-mail must not borrow their
 * identity.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/identity_confusion"

#include <inttypes.h>
#include <stdint.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Login of the account this test provisions. Set below to a real e-mail. */
#define IMPOSTOR_EMAIL "tsimpostor@isabelle.test"

int
main(int argc, char **argv)
{
    tsapi_session   admin;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    uint64_t        impostor_id = UINT64_MAX;
    te_bool         created = FALSE;
    te_bool         succeeded = FALSE;
    char            error[TSAPI_VALUE_LEN];
    char            value[TSAPI_VALUE_LEN];

    TEST_START;

    tsapi_evo_analysis_hint("Identity confusion: the session principal is an "
                            "e-mail, while a login lookup matches either the "
                            "login or the e-mail. An account that squats on "
                            "somebody else's e-mail as its login must not be "
                            "able to borrow their roles - nor to lock them "
                            "out.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&admin);
    CHECK_RC(tsapi_core_login_admin(&admin));

    TEST_STEP("Provision an account whose login is the administrator's "
              "e-mail");
    CHECK_RC(tsapi_core_user_add(&admin, tsapi_core_admin_email(),
                                 IMPOSTOR_EMAIL,
                                 "{\"role_is_active\":true}", &impostor_id));
    created = TRUE;

    TEST_STEP("Try to log in under that string with the impostor's password");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login(&sess, tsapi_core_admin_email(),
                              tsapi_core_user_password(), &succeeded, error,
                              sizeof(error)));
    RING("Login as '%s' with the impostor's password: succeeded=%s, "
         "error='%s'", tsapi_core_admin_email(),
         succeeded ? "true" : "false", error);

    /*
     * Either answer is defensible - the lookup may resolve to the
     * administrator, whose password does not match, or to the impostor,
     * whose own password does. What must never happen is a session that
     * speaks for the administrator.
     */
    if (succeeded)
    {
        TEST_SUBSTEP("Check the session that was opened is not the "
                     "administrator's");
        CHECK_RC(tsapi_http_get(&sess, "/is_logged_in", &resp));

        if (tsapi_json_str(&resp, "username", value, sizeof(value)) != 0)
            TEST_VERDICT("Status endpoint returned no username field");

        if (strcmp(value, tsapi_core_admin_email()) == 0)
            TEST_VERDICT("Squatting on an e-mail as a login granted that "
                         "account's identity");

        if (tsapi_json_array_has(&resp, "role", "admin"))
            TEST_VERDICT("Squatting on an e-mail as a login granted the "
                         "admin role");
    }

    TEST_STEP("Check the impostor can still be reached under its own e-mail");
    tsapi_http_resp_free(&resp);
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login(&sess, IMPOSTOR_EMAIL,
                              tsapi_core_user_password(), &succeeded, error,
                              sizeof(error)));
    if (!succeeded)
    {
        ERROR("Login rejected: %s", error);
        TEST_VERDICT("The provisioned account cannot log in under its own "
                     "e-mail");
    }

    CHECK_RC(tsapi_http_get(&sess, "/is_logged_in", &resp));
    if (tsapi_json_str(&resp, "username", value, sizeof(value)) != 0 ||
        strcmp(value, IMPOSTOR_EMAIL) != 0)
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("Session identifies a different account than the one "
                     "that authenticated");
    }
    if (tsapi_json_array_has(&resp, "role", "admin"))
        TEST_VERDICT("A plain account was granted the admin role");

    TEST_STEP("Check the administrator is not locked out");
    tsapi_http_resp_free(&resp);
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login(&sess, tsapi_core_admin_email(),
                              tsapi_core_admin_password(), &succeeded, error,
                              sizeof(error)));
    if (!succeeded)
    {
        ERROR("Login rejected: %s", error);
        TEST_VERDICT("Squatting on the administrator's e-mail locked the "
                     "administrator out");
    }

    CHECK_RC(tsapi_http_get(&sess, "/is_logged_in", &resp));
    if (!tsapi_json_array_has(&resp, "role", "admin"))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("The administrator lost the admin role");
    }

    TEST_STEP("Remove the provisioned account");
    CHECK_RC(tsapi_core_user_del(&admin, impostor_id));
    created = FALSE;

    TEST_SUCCESS;

cleanup:

    if (created)
        (void)tsapi_core_user_del(&admin, impostor_id);

    tsapi_http_resp_free(&resp);

    TEST_END;
}
