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
#include "tapi_rpc.h"
#include "tapi_rpc_socket.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"
#include "tsapi_store.h"

/** Hypothesis the parallel stage settles. */
#define OTP_HYPOTHESIS "parallel-otp-guesses-stay-under-the-attempt-limit"

/** The longest gap between connecting and sending that is tolerated, ms. */
#define OTP_MAX_GAP_MS 4000

/** How many failed attempts the code is allowed to survive. */
#define OTP_MAX_ATTEMPTS 5

/** How many guesses are sent at the same moment. */
#define OTP_GUESSERS 16

/** What the iteration checks. */
typedef enum auth_otp_stage {
    AUTH_OTP_SINGLE_USE,    /**< The code opens a session exactly once */
    AUTH_OTP_THROTTLED,     /**< A second request does not roll a new code */
    AUTH_OTP_ATTEMPTS,      /**< Guessing burns the code */
    AUTH_OTP_PARALLEL,      /**< So does guessing many times at once */
} auth_otp_stage;

#define AUTH_OTP_STAGE_LIST \
    { "single_use", AUTH_OTP_SINGLE_USE }, \
    { "throttled",  AUTH_OTP_THROTTLED  }, \
    { "attempts",   AUTH_OTP_ATTEMPTS   }, \
    { "parallel",   AUTH_OTP_PARALLEL   }

/**
 * Read the code currently stored for an account.
 *
 * The server no longer serves the code to anybody, so it is read from the
 * store the server was started on, the way an operator with shell access
 * would.
 *
 * @param[in]  id        Account identifier
 * @param[out] code      Buffer for the code
 * @param[in]  len       Size of @p code
 * @param[out] attempts  Failed attempts counted (may be @c NULL)
 *
 * @return Status code.
 */
static te_errno
otp_read(uint64_t id, char *code, size_t len, uint64_t *attempts)
{
    return tsapi_store_user_otp(id, code, len, attempts);
}

/**
 * Make a wrong code out of the right one.
 *
 * Changing the last digit keeps a guess from being the code by accident.
 *
 * @param[in]  code   The right code
 * @param[in]  n      Number of the guess
 * @param[out] guess  Buffer for the guess
 * @param[in]  len    Size of @p guess
 */
static void
otp_guess(const char *code, unsigned int n, char *guess, size_t len)
{
    size_t last = strlen(code);

    if (last == 0)
        TEST_FAIL("The issued code is empty");
    last--;

    te_strlcpy(guess, code, len);
    guess[last] = (char)('0' + ((guess[last] - '0' + 1 + n % 9) % 10));
}

/** Requests of the simultaneous guesses, kept where cleanup can reach. */
static te_string otp_request[OTP_GUESSERS];
/** Sockets of the simultaneous guesses. */
static int       otp_sock[OTP_GUESSERS];
/** RPC servers of the simultaneous guesses. */
static rcf_rpc_server *otp_pco[OTP_GUESSERS];

/** Prepare the per-guess state so that cleanup is always safe. */
static void
otp_fleet_init(void)
{
    unsigned int i;

    for (i = 0; i < OTP_GUESSERS; i++)
    {
        otp_request[i] = (te_string)TE_STRING_INIT;
        otp_sock[i] = -1;
        otp_pco[i] = NULL;
    }
}

/** Close the sockets and free the requests of the guesses. */
static void
otp_fleet_free(void)
{
    unsigned int i;

    for (i = 0; i < OTP_GUESSERS; i++)
    {
        if (otp_sock[i] >= 0 && otp_pco[i] != NULL)
            tsapi_http_close(otp_pco[i], otp_sock[i]);
        otp_sock[i] = -1;
        te_string_free(&otp_request[i]);
    }
}

/**
 * Send many wrong codes at once.
 *
 * Every RPC server is created first, then every socket is connected, and
 * only then does any request leave: a server closes a connection that sits
 * idle for a few seconds, so the time between connect and send is measured
 * and must stay short.
 *
 * @param login    Login of the account
 * @param code     The right code
 * @param max_gap  Where to put the largest connect-to-send gap, ms
 */
static void
otp_guess_together(const char *login, const char *code, uint64_t *max_gap)
{
    uint64_t      connected[OTP_GUESSERS];
    uint64_t      sent[OTP_GUESSERS];
    unsigned int  i;

    *max_gap = 0;

    for (i = 0; i < OTP_GUESSERS; i++)
        CHECK_RC(tsapi_http_pco_get(i, &otp_pco[i]));

    for (i = 0; i < OTP_GUESSERS; i++)
    {
        char             guess[TSAPI_VALUE_LEN];
        tsapi_http_field fields[] = {
            { "username", login },
            { "password", guess },
        };

        otp_guess(code, i, guess, sizeof(guess));
        CHECK_RC(tsapi_http_build_form(&otp_request[i], NULL, "/login",
                                       fields, TE_ARRAY_LEN(fields)));
    }

    for (i = 0; i < OTP_GUESSERS; i++)
    {
        CHECK_RC(tsapi_http_open(otp_pco[i], &otp_sock[i]));
        connected[i] = tsapi_now_ms();
    }

    for (i = 0; i < OTP_GUESSERS; i++)
    {
        otp_pco[i]->op = RCF_RPC_CALL;
        RPC_AWAIT_ERROR(otp_pco[i]);
        sent[i] = tsapi_now_ms();
        (void)rpc_send(otp_pco[i], otp_sock[i], otp_request[i].ptr,
                       otp_request[i].len, 0);
    }

    for (i = 0; i < OTP_GUESSERS; i++)
    {
        if (sent[i] - connected[i] > *max_gap)
            *max_gap = sent[i] - connected[i];
    }

    for (i = 0; i < OTP_GUESSERS; i++)
    {
        otp_pco[i]->op = RCF_RPC_WAIT;
        RPC_AWAIT_ERROR(otp_pco[i]);
        if (rpc_send(otp_pco[i], otp_sock[i], otp_request[i].ptr,
                     otp_request[i].len, 0) < 0)
            TEST_VERDICT("A simultaneous login could not be sent");
    }

    for (i = 0; i < OTP_GUESSERS; i++)
    {
        tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;

        CHECK_RC(tsapi_http_read(otp_pco[i], otp_sock[i], &resp));
        if (tsapi_json_bool(&resp, "succeeded", FALSE))
            TEST_VERDICT("A guessed one-time password was accepted");

        tsapi_http_resp_free(&resp);
    }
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
    uint64_t         attempts = 0;
    uint64_t         gap = 0;
    char             email[128];
    unsigned         i;

    TEST_START;

    otp_fleet_init();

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

    TEST_STEP("Read the issued code from the store");
    if (otp_read(id, code, sizeof(code), NULL) != 0)
        TEST_SKIP("Neither a file store nor a Mongo store could be read on "
                  "the agent, so the issued code cannot be known");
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
            CHECK_RC(otp_read(id, again, sizeof(again), NULL));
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

            CHECK_RC(otp_read(id, again, sizeof(again), NULL));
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
        case AUTH_OTP_PARALLEL:
            TEST_STEP("Guess the code until the attempts run out");
            if (stage == AUTH_OTP_PARALLEL)
            {
                otp_guess_together(login, code, &gap);
                TEST_ARTIFACT("Hypothesis %s: largest gap between connect "
                              "and send was %" PRIu64 " ms", OTP_HYPOTHESIS,
                              gap);
                if (gap >= OTP_MAX_GAP_MS)
                    TEST_FAIL("The guesses sat connected for %" PRIu64
                              " ms before they were sent", gap);
            }
            else
            {
                for (i = 0; i < OTP_MAX_ATTEMPTS; i++)
                {
                    char guess[TSAPI_VALUE_LEN];

                    otp_guess(code, i, guess, sizeof(guess));
                    CHECK_RC(tsapi_core_login(&sess, login, guess,
                                              &succeeded, NULL, 0));
                    if (succeeded)
                        TEST_VERDICT("A guessed one-time password was "
                                     "accepted");
                }
            }

            TEST_STEP("Check how many guesses were compared");
            CHECK_RC(otp_read(id, again, sizeof(again), &attempts));
            RING("The store counts %" PRIu64 " failed attempts", attempts);
            if (stage == AUTH_OTP_PARALLEL && attempts > OTP_MAX_ATTEMPTS)
            {
                RING("Hypothesis %s: %" PRIu64 " attempts counted",
                     OTP_HYPOTHESIS, attempts);
                TEST_VERDICT("More than 5 OTP guesses were compared");
            }

            TEST_STEP("Check the real code no longer works");
            CHECK_RC(tsapi_core_login(&sess, login, code, &succeeded, NULL,
                                      0));
            if (succeeded)
            {
                if (stage == AUTH_OTP_PARALLEL)
                {
                    RING("Hypothesis %s: the right code still signs in",
                         OTP_HYPOTHESIS);
                    TEST_VERDICT("More than 5 OTP guesses were compared");
                }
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
            if (stage == AUTH_OTP_PARALLEL)
                TEST_ARTIFACT("Hypothesis %s: %" PRIu64 " attempts counted "
                              "after %d parallel guesses", OTP_HYPOTHESIS,
                              attempts, OTP_GUESSERS);
            break;

        default:
            TEST_FAIL("Unknown stage value: %d", stage);
    }

    TEST_STEP("Remove the account");
    CHECK_RC(tsapi_core_user_del(&admin, id));
    created = FALSE;

    TEST_SUCCESS;

cleanup:

    otp_fleet_free();

    if (created)
        (void)tsapi_core_user_del(&admin, id);

    tsapi_http_resp_free(&resp);

    TEST_END;
}
