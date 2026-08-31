/** @file
 * @brief Security Plugin Group
 *
 * The challenge standing in front of a password change.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "sec/password_change"

#include <inttypes.h>
#include <stdint.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

#include "sec_common.h"

/** Password every iteration tries to move the account to. */
#define SEC_NEW_PASSWORD "newpass456"

/** A password the accounts here never had. */
#define SEC_WRONG_PASSWORD "notthepassword"

/** What the iteration submits. */
typedef enum sec_scenario {
    SEC_PW_OK,          /**< The challenge, answered correctly */
    SEC_PW_WRONG_OLD,   /**< The challenge, answered with the wrong password */
    SEC_PW_MISMATCH,    /**< The two copies of the new password differ */
    SEC_PW_DIRECT,      /**< The password field, written as a plain field */
    SEC_PW_FOREIGN,     /**< The challenge, aimed at somebody else's account */
} sec_scenario;

#define SEC_SCENARIO_LIST \
    { "ok",        SEC_PW_OK        }, \
    { "wrong_old", SEC_PW_WRONG_OLD }, \
    { "mismatch",  SEC_PW_MISMATCH  }, \
    { "direct",    SEC_PW_DIRECT    }, \
    { "foreign",   SEC_PW_FOREIGN   }

/**
 * Check which password an account has now.
 *
 * @param login     Login of the account
 * @param password  Password to try
 *
 * @return @c TRUE if the account accepts it.
 */
static te_bool
password_works(const char *login, const char *password)
{
    tsapi_session sess;
    te_bool       succeeded = FALSE;

    tsapi_session_init(&sess);
    if (tsapi_core_login(&sess, login, password, &succeeded, NULL, 0) != 0)
        return FALSE;

    return succeeded;
}

int
main(int argc, char **argv)
{
    sec_scenario   scenario;
    const char    *actor_login;
    const char    *target_login;
    te_bool        expect_success;
    tsapi_session  admin;
    tsapi_session  actor;
    te_string      item = TE_STRING_INIT;
    uint64_t       actor_id = UINT64_MAX;
    uint64_t       target_id = UINT64_MAX;
    te_bool        actor_created = FALSE;
    te_bool        victim_created = FALSE;
    te_bool        succeeded = FALSE;
    char           error[TSAPI_VALUE_LEN];
    char           actor_email[128];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(scenario, SEC_SCENARIO_LIST);

    tsapi_evo_analysis_hint("A stored password is not an ordinary field: it "
                            "is written through a challenge that proves the "
                            "writer already knows the current one. What the "
                            "iterations ask is whether every way around that "
                            "challenge is closed.");

    switch (scenario)
    {
        case SEC_PW_OK:
            actor_login = "tssec_pw_ok";
            expect_success = TRUE;
            break;

        case SEC_PW_WRONG_OLD:
            actor_login = "tssec_pw_wrong_old";
            expect_success = FALSE;
            break;

        case SEC_PW_MISMATCH:
            actor_login = "tssec_pw_mismatch";
            expect_success = FALSE;
            break;

        case SEC_PW_DIRECT:
            actor_login = "tssec_pw_direct";
            expect_success = FALSE;
            break;

        case SEC_PW_FOREIGN:
            actor_login = "tssec_pw_foreign";
            expect_success = FALSE;
            break;

        default:
            TEST_FAIL("Unknown scenario value: %d", scenario);
    }

    TEST_STEP("Provision the account the iteration acts as");
    tsapi_session_init(&admin);
    CHECK_RC(tsapi_core_login_admin(&admin));

    /*
     * The e-mail is derived from the login rather than shared: an account
     * an earlier iteration failed to remove would otherwise hold an e-mail
     * this one needs, and the uniqueness rule - the subject of the test next
     * door - would refuse the provisioning for a reason that has nothing to
     * do with what is being asked here.
     */
    TE_SPRINTF(actor_email, "%s@isabelle.test", actor_login);

    sec_account_drop(&admin, actor_login);
    CHECK_RC(tsapi_core_user_add(&admin, actor_login, actor_email,
                                 SEC_PLAIN_ROLE, &actor_id));
    actor_created = TRUE;

    if (scenario == SEC_PW_FOREIGN)
    {
        TEST_STEP("Provision the account the change is aimed at");
        sec_account_drop(&admin, "tssec_pw_victim");
        CHECK_RC(tsapi_core_user_add(&admin, "tssec_pw_victim",
                                     SEC_EMAIL("tssec_pw_victim"),
                                     SEC_PLAIN_ROLE, &target_id));
        victim_created = TRUE;
        target_login = "tssec_pw_victim";
    }
    else
    {
        target_id = actor_id;
        target_login = actor_login;
    }

    TEST_STEP("Log in as that account");
    tsapi_session_init(&actor);
    if (tsapi_core_login(&actor, actor_login, tsapi_core_user_password(),
                         &succeeded, NULL, 0) != 0 || !succeeded)
    {
        TEST_VERDICT("A provisioned account cannot log in");
    }

    TEST_STEP("Build the edit this iteration submits");
    switch (scenario)
    {
        case SEC_PW_OK:
            CHECK_RC(tsapi_str_append(&item,
                                      "{\"strs\":{\"__password\":\"%s\","
                                      "\"__new_password1\":\"%s\","
                                      "\"__new_password2\":\"%s\"}}",
                                      tsapi_core_user_password(),
                                      SEC_NEW_PASSWORD, SEC_NEW_PASSWORD));
            break;

        case SEC_PW_WRONG_OLD:
        case SEC_PW_FOREIGN:
            CHECK_RC(tsapi_str_append(&item,
                                      "{\"strs\":{\"__password\":\"%s\","
                                      "\"__new_password1\":\"%s\","
                                      "\"__new_password2\":\"%s\"}}",
                                      SEC_WRONG_PASSWORD,
                                      SEC_NEW_PASSWORD, SEC_NEW_PASSWORD));
            break;

        case SEC_PW_MISMATCH:
            CHECK_RC(tsapi_str_append(&item,
                                      "{\"strs\":{\"__password\":\"%s\","
                                      "\"__new_password1\":\"%s\","
                                      "\"__new_password2\":\"%s\"}}",
                                      tsapi_core_user_password(),
                                      SEC_NEW_PASSWORD, "somethingelse"));
            break;

        case SEC_PW_DIRECT:
            /*
             * No challenge at all - the stored field, written as if it were
             * a name. If this went through, the challenge would be a detour
             * rather than a gate.
             */
            CHECK_RC(tsapi_str_append(&item,
                                      "{\"strs\":{\"password\":\"%s\"}}",
                                      SEC_NEW_PASSWORD));
            break;

        default:
            TEST_FAIL("Unknown scenario value: %d", scenario);
    }

    TEST_STEP("Submit it");
    CHECK_RC(tsapi_core_item_edit_result(&actor, "user", target_id, item.ptr,
                                         TRUE, &succeeded, error,
                                         sizeof(error)));
    RING("Edit: succeeded=%s, error='%s'", succeeded ? "true" : "false",
         error);

    if (succeeded != expect_success)
    {
        if (expect_success)
            TEST_VERDICT("The password change challenge refused a correct "
                         "answer");

        switch (scenario)
        {
            case SEC_PW_WRONG_OLD:
                TEST_VERDICT("A password was changed without the old one");
                break;

            case SEC_PW_MISMATCH:
                TEST_VERDICT("A password was changed although its two copies "
                             "differ");
                break;

            case SEC_PW_DIRECT:
                TEST_VERDICT("A password was written directly, bypassing the "
                             "challenge");
                break;

            case SEC_PW_FOREIGN:
                TEST_VERDICT("An account changed another account's password "
                             "without knowing it");
                break;

            default:
                TEST_FAIL("Unknown scenario value: %d", scenario);
                break;
        }
    }

    TEST_STEP("Check which password the account has now");
    if (expect_success)
    {
        if (!password_works(target_login, SEC_NEW_PASSWORD))
            TEST_VERDICT("An accepted password change did not take effect");

        if (password_works(target_login, tsapi_core_user_password()))
            TEST_VERDICT("The old password still works after it was changed");
    }
    else
    {
        if (password_works(target_login, SEC_NEW_PASSWORD))
            TEST_VERDICT("A refused password change took effect anyway");

        if (!password_works(target_login, tsapi_core_user_password()))
            TEST_VERDICT("A refused password change broke the password it "
                         "failed to replace");
    }

    TEST_SUCCESS;

cleanup:

    te_string_free(&item);

    if (actor_created)
        (void)tsapi_core_user_del(&admin, actor_id);
    if (victim_created)
        (void)tsapi_core_user_del(&admin, target_id);

    TEST_END;
}
