/** @file
 * @brief Security Plugin Group
 *
 * Two accounts that would answer to the same credential.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "sec/unique_identity"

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

/** Login of the account the collisions are aimed at. */
#define SEC_BASE_LOGIN "tssec_uniq_base"

/** What the iteration tries to create. */
typedef enum sec_scenario {
    SEC_UNIQ_FRESH,         /**< A login and an e-mail nobody holds */
    SEC_UNIQ_DUP_LOGIN,     /**< A login somebody already holds */
    SEC_UNIQ_DUP_EMAIL,     /**< An e-mail somebody already holds */
    SEC_UNIQ_EMPTY_EMAIL,   /**< No e-mail at all */
} sec_scenario;

#define SEC_SCENARIO_LIST \
    { "fresh",       SEC_UNIQ_FRESH       }, \
    { "dup_login",   SEC_UNIQ_DUP_LOGIN   }, \
    { "dup_email",   SEC_UNIQ_DUP_EMAIL   }, \
    { "empty_email", SEC_UNIQ_EMPTY_EMAIL }

int
main(int argc, char **argv)
{
    sec_scenario  scenario;
    const char   *login;
    const char   *email;
    const char   *lookup_login;
    te_bool       expect_success = FALSE;
    tsapi_session admin;
    te_string     item = TE_STRING_INIT;
    uint64_t      base_id = UINT64_MAX;
    uint64_t      created_id = UINT64_MAX;
    te_bool       base_created = FALSE;
    te_bool       succeeded = FALSE;
    char          error[TSAPI_VALUE_LEN];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(scenario, SEC_SCENARIO_LIST);

    tsapi_evo_analysis_hint("A login and an e-mail are both credentials "
                            "here - either of them logs an account in. A "
                            "second account holding one of them makes the "
                            "credential ambiguous, and which of the two "
                            "answers is then a matter of iteration order.");

    switch (scenario)
    {
        case SEC_UNIQ_FRESH:
            login = "tssec_uniq_fresh";
            email = SEC_EMAIL("tssec_uniq_fresh");
            expect_success = TRUE;
            break;

        case SEC_UNIQ_DUP_LOGIN:
            login = SEC_BASE_LOGIN;
            email = SEC_EMAIL("tssec_uniq_dup_login");
            expect_success = FALSE;
            break;

        case SEC_UNIQ_DUP_EMAIL:
            login = "tssec_uniq_dup_email";
            email = SEC_EMAIL(SEC_BASE_LOGIN);
            expect_success = FALSE;
            break;

        case SEC_UNIQ_EMPTY_EMAIL:
            login = "tssec_uniq_empty_email";
            email = "";
            expect_success = FALSE;
            break;

        default:
            TEST_FAIL("Unknown scenario value: %d", scenario);
    }
    RING("Creating login '%s' with e-mail '%s'", login, email);

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&admin);
    CHECK_RC(tsapi_core_login_admin(&admin));

    TEST_STEP("Provision the account the collision is aimed at");
    sec_account_drop(&admin, SEC_BASE_LOGIN);
    sec_account_drop(&admin, login);
    CHECK_RC(tsapi_core_user_add(&admin, SEC_BASE_LOGIN,
                                 SEC_EMAIL(SEC_BASE_LOGIN), SEC_PLAIN_ROLE,
                                 &base_id));
    base_created = TRUE;

    TEST_STEP("Create the account this iteration describes");
    CHECK_RC(te_string_append(&item,
                              "{\"strs\":{\"name\":\"%s\",\"login\":\"%s\","
                              "\"email\":\"%s\"},\"bools\":%s}",
                              login, login, email, SEC_PLAIN_ROLE));

    CHECK_RC(tsapi_core_item_edit_result(&admin, "user", UINT64_MAX,
                                         item.ptr, FALSE, &succeeded, error,
                                         sizeof(error)));
    RING("Creation: succeeded=%s, error='%s'", succeeded ? "true" : "false",
         error);

    if (succeeded != expect_success)
    {
        if (expect_success)
            TEST_VERDICT("Creating an account on free names was refused");

        switch (scenario)
        {
            case SEC_UNIQ_DUP_LOGIN:
                TEST_VERDICT("Two accounts were allowed to share a login");
                break;

            case SEC_UNIQ_DUP_EMAIL:
                TEST_VERDICT("Two accounts were allowed to share an e-mail");
                break;

            case SEC_UNIQ_EMPTY_EMAIL:
                TEST_VERDICT("An account was created without an e-mail");
                break;

            default:
                TEST_FAIL("Unknown scenario value: %d", scenario);
                break;
        }
    }

    TEST_STEP("Check whether an account appeared");
    /*
     * The duplicate-login iteration asks after the login the base account
     * already holds, so finding it there proves nothing. What it must not
     * find is a second account: the lookup warns about that on its own, and
     * the identifier it returns is the base one.
     */
    lookup_login = (scenario == SEC_UNIQ_DUP_LOGIN) ? SEC_BASE_LOGIN : login;

    if (expect_success)
    {
        if (tsapi_core_user_find(&admin, lookup_login, &created_id) != 0)
            TEST_VERDICT("An accepted account cannot be found afterwards");
        RING("Created account id %" PRIu64, created_id);
    }
    else if (tsapi_core_user_find(&admin, lookup_login, &created_id) == 0 &&
             created_id != base_id)
    {
        ERROR("A record with login '%s' appeared as id %" PRIu64,
              lookup_login, created_id);
        TEST_VERDICT("A refused account creation stored the account anyway");
    }

    TEST_SUCCESS;

cleanup:

    te_string_free(&item);

    if (expect_success && created_id != UINT64_MAX)
        (void)tsapi_core_user_del(&admin, created_id);
    if (base_created)
        (void)tsapi_core_user_del(&admin, base_id);

    TEST_END;
}
