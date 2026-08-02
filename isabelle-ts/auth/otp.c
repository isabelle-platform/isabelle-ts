/** @file
 * @brief Authentication Group
 *
 * The one-time password endpoint tells a caller nothing about accounts.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/otp"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Account the iteration asks a code for. */
typedef enum auth_otp_target {
    AUTH_OTP_EXISTING,  /**< An account that exists and is active */
    AUTH_OTP_MISSING,   /**< An account that does not exist */
    AUTH_OTP_INACTIVE,  /**< An account that exists but is inactive */
} auth_otp_target;

#define AUTH_OTP_TARGET_LIST \
    { "existing", AUTH_OTP_EXISTING }, \
    { "missing",  AUTH_OTP_MISSING  }, \
    { "inactive", AUTH_OTP_INACTIVE }

int
main(int argc, char **argv)
{
    auth_otp_target  username;
    const char      *target;
    tsapi_session    sess;
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field field;
    te_bool          succeeded;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(username, AUTH_OTP_TARGET_LIST);

    tsapi_evo_analysis_hint("One-time password check: the answer must be the "
                            "same whether the account exists, is inactive, "
                            "or was never there, and it must never carry the "
                            "code itself.");

    TEST_STEP("Pick the account to ask a code for");
    switch (username)
    {
        case AUTH_OTP_EXISTING:
            target = tsapi_core_user_login();
            break;

        case AUTH_OTP_MISSING:
            target = "nobody-here";
            break;

        case AUTH_OTP_INACTIVE:
            target = tsapi_core_inactive_login();
            break;

        default:
            TEST_FAIL("Unknown username value: %d", username);
    }

    TEST_STEP("Ask for a one-time password");
    tsapi_session_init(&sess);
    field.name = "username";
    field.value = target;
    CHECK_RC(tsapi_http_post_form(&sess, "/gen_otp", &field, 1, &resp));

    TEST_STEP("Check the answer is the uniform success answer");
    if (resp.status != 200)
    {
        ERROR("/gen_otp answered %d", resp.status);
        TEST_VERDICT("One-time password endpoint answered with an unexpected "
                     "HTTP status");
    }

    succeeded = tsapi_json_bool(&resp, "succeeded", FALSE);
    if (!succeeded)
        TEST_VERDICT("One-time password endpoint reported a failure");

    TEST_STEP("Check the answer carries no code");
    if (tsapi_http_body_has(&resp, "otp"))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("One-time password endpoint returned the code to the "
                     "caller");
    }

    TEST_STEP("Check a guessed code does not open a session");
    if (username != AUTH_OTP_MISSING)
    {
        te_bool login_ok = FALSE;

        CHECK_RC(tsapi_core_login(&sess, target, "000000000", &login_ok,
                                  NULL, 0));
        if (login_ok)
            TEST_VERDICT("A guessed one-time password was accepted");
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
