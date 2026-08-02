/** @file
 * @brief Authentication Group
 *
 * The life of a one-time password: issued, used once, and gone.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/otp_lifecycle"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** How many failed attempts the code is allowed to survive. */
#define OTP_MAX_ATTEMPTS 5

/** What the iteration checks. */
typedef enum auth_otp_stage {
    AUTH_OTP_SINGLE_USE,    /**< The code opens a session exactly once */
    AUTH_OTP_THROTTLED,     /**< A second request does not roll a new code */
    AUTH_OTP_ATTEMPTS,      /**< Guessing burns the code */
} auth_otp_stage;

#define AUTH_OTP_STAGE_LIST \
    { "single_use", AUTH_OTP_SINGLE_USE }, \
    { "throttled",  AUTH_OTP_THROTTLED  }, \
    { "attempts",   AUTH_OTP_ATTEMPTS   }

/**
 * Read the code currently stored for an account.
 *
 * The code is delivered out of band, so a test can only see it the way an
 * operator would: by reading the account record as an administrator.
 *
 * @param[in,out] admin  Session of an administrator
 * @param[in]     id     Account identifier
 * @param[out]    code   Buffer for the code
 * @param[in]     len    Size of @p code
 *
 * @return Status code.
 */
static te_errno
otp_read(tsapi_session *admin, uint64_t id, char *code, size_t len)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    te_errno        rc;

    rc = tsapi_core_item_get(admin, "user", id, &resp);
    if (rc == 0 && resp.status != 200)
    {
        ERROR("Reading the account answered %d", resp.status);
        rc = TE_RC(TE_TAPI, TE_EPROTO);
    }

    if (rc == 0 && tsapi_json_str(&resp, "otp", code, len) != 0)
        code[0] = '\0';

    tsapi_http_resp_free(&resp);

    return rc;
}

int
main(int argc, char **argv)
{
    auth_otp_stage   stage;
    tsapi_session    admin;
    tsapi_session    sess;
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field field;
    uint64_t         id = UINT64_MAX;
    te_bool          created = FALSE;
    te_bool          succeeded = FALSE;
    char             code[TSAPI_VALUE_LEN];
    char             again[TSAPI_VALUE_LEN];
    char             login[64];
    char             email[128];
    unsigned         i;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(stage, AUTH_OTP_STAGE_LIST);

    tsapi_evo_analysis_hint("One-time password lifecycle: the code is a "
                            "second credential with a shorter life than a "
                            "password, and everything about it - that it is "
                            "spent on use, that it cannot be re-rolled at "
                            "will, that guessing destroys it - is what keeps "
                            "it from becoming a permanent one.");

    /* Own account per iteration: the throttle is per account and would
     * otherwise make one iteration depend on what another just did. */
    snprintf(login, sizeof(login), "tsotp%u", (unsigned)stage);
    snprintf(email, sizeof(email), "%s@isabelle.test", login);

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&admin);
    CHECK_RC(tsapi_core_login_admin(&admin));

    TEST_STEP("Provision an account for this iteration");
    CHECK_RC(tsapi_core_user_add(&admin, login, email,
                                 "{\"role_is_active\":true}", &id));
    created = TRUE;

    TEST_STEP("Ask for a one-time password");
    tsapi_session_init(&sess);
    field.name = "username";
    field.value = login;
    CHECK_RC(tsapi_http_post_form(&sess, "/gen_otp", &field, 1, &resp));
    if (resp.status != 200)
        TEST_VERDICT("One-time password endpoint answered with an unexpected "
                     "HTTP status");

    TEST_STEP("Read the code the way its owner would receive it");
    CHECK_RC(otp_read(&admin, id, code, sizeof(code)));
    if (code[0] == '\0')
        TEST_VERDICT("No one-time password was issued for an active account");
    RING("Issued code of %zu characters", strlen(code));

    switch (stage)
    {
        case AUTH_OTP_SINGLE_USE:
            TEST_STEP("Use the code");
            CHECK_RC(tsapi_core_login(&sess, login, code, &succeeded, NULL,
                                      0));
            if (!succeeded)
                TEST_VERDICT("A freshly issued one-time password was refused");

            TEST_STEP("Use the same code again");
            CHECK_RC(tsapi_core_login(&sess, login, code, &succeeded, NULL,
                                      0));
            if (succeeded)
            {
                TEST_VERDICT("A one-time password opened a second session, "
                             "so it is not spent on use");
            }

            TEST_STEP("Check the code is gone from the account");
            CHECK_RC(otp_read(&admin, id, again, sizeof(again)));
            if (again[0] != '\0')
                TEST_VERDICT("A used one-time password is still stored");

            TEST_STEP("Check the password still works");
            CHECK_RC(tsapi_core_login(&sess, login,
                                      tsapi_core_user_password(), &succeeded,
                                      NULL, 0));
            if (!succeeded)
            {
                TEST_VERDICT("Using a one-time password broke the ordinary "
                             "password");
            }
            break;

        case AUTH_OTP_THROTTLED:
            TEST_STEP("Ask for another code straight away");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_post_form(&sess, "/gen_otp", &field, 1,
                                          &resp));
            if (resp.status != 200)
                TEST_VERDICT("One-time password endpoint answered with an "
                             "unexpected HTTP status");

            CHECK_RC(otp_read(&admin, id, again, sizeof(again)));
            if (strcmp(code, again) != 0)
            {
                TEST_VERDICT("A second request inside the resend window "
                             "rolled a new one-time password");
            }

            TEST_STEP("Check the code that is still stored works");
            CHECK_RC(tsapi_core_login(&sess, login, code, &succeeded, NULL,
                                      0));
            if (!succeeded)
                TEST_VERDICT("The code left in place by the throttle does "
                             "not work");
            break;

        case AUTH_OTP_ATTEMPTS:
            TEST_STEP("Guess the code until the attempts run out");
            for (i = 0; i < OTP_MAX_ATTEMPTS; i++)
            {
                char   guess[TSAPI_VALUE_LEN];
                size_t last;

                /*
                 * Derive each guess from the real code by changing its last
                 * digit, so a guess is never accidentally the code itself -
                 * that would spend an attempt on a successful login and
                 * leave the counter one short.
                 */
                snprintf(guess, sizeof(guess), "%s", code);
                last = strlen(guess);
                if (last == 0)
                    TEST_FAIL("The issued code is empty");
                last--;
                guess[last] = (char)('0' + ((guess[last] - '0' + 1 + i) % 10));

                CHECK_RC(tsapi_core_login(&sess, login, guess, &succeeded,
                                          NULL, 0));
                if (succeeded)
                    TEST_VERDICT("A guessed one-time password was accepted");
            }

            TEST_STEP("Check the real code no longer works");
            CHECK_RC(tsapi_core_login(&sess, login, code, &succeeded, NULL,
                                      0));
            if (succeeded)
            {
                TEST_VERDICT("A one-time password survived being guessed at "
                             "repeatedly");
            }

            TEST_STEP("Check the password still works");
            CHECK_RC(tsapi_core_login(&sess, login,
                                      tsapi_core_user_password(), &succeeded,
                                      NULL, 0));
            if (!succeeded)
            {
                TEST_VERDICT("Guessing a one-time password locked out the "
                             "ordinary password");
            }
            break;

        default:
            TEST_FAIL("Unknown stage value: %d", stage);
    }

    TEST_STEP("Remove the account");
    CHECK_RC(tsapi_core_user_del(&admin, id));
    created = FALSE;

    TEST_SUCCESS;

cleanup:

    if (created)
        (void)tsapi_core_user_del(&admin, id);

    tsapi_http_resp_free(&resp);

    TEST_END;
}
