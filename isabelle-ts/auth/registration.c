/** @file
 * @brief Authentication Group
 *
 * Self-registration: what it creates, and what it refuses to touch.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/registration"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Login the fresh-registration iteration claims. */
#define REG_LOGIN "tsnewcomer"

/** What the iteration submits to the registration endpoint. */
typedef enum auth_registration {
    AUTH_REG_FRESH,         /**< A login and an e-mail nobody holds */
    AUTH_REG_TAKEN_LOGIN,   /**< The administrator's login, own e-mail */
    AUTH_REG_TAKEN_EMAIL,   /**< Own login, the administrator's e-mail */
    AUTH_REG_UNUSABLE,      /**< A login the lookup could never find again */
} auth_registration;

#define AUTH_REGISTRATION_LIST \
    { "fresh",       AUTH_REG_FRESH       }, \
    { "taken_login", AUTH_REG_TAKEN_LOGIN }, \
    { "taken_email", AUTH_REG_TAKEN_EMAIL }, \
    { "unusable",    AUTH_REG_UNUSABLE    }

int
main(int argc, char **argv)
{
    auth_registration scenario;
    const char       *login;
    const char       *email;
    te_bool           expect_success;
    tsapi_session     admin;
    tsapi_session     sess;
    tsapi_http_resp   resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field  fields[3];
    uint64_t          created_id = UINT64_MAX;
    te_bool           created = FALSE;
    te_bool           succeeded = FALSE;
    char              value[TSAPI_VALUE_LEN];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(scenario, AUTH_REGISTRATION_LIST);

    tsapi_evo_analysis_hint("Self-registration is an unauthenticated write "
                            "into the account collection. It must create an "
                            "account with no usable credential, and it must "
                            "never touch an account that already exists.");

    TEST_STEP("Build the registration for this iteration");
    switch (scenario)
    {
        case AUTH_REG_FRESH:
            login = REG_LOGIN;
            email = REG_LOGIN "@isabelle.test";
            expect_success = TRUE;
            break;

        case AUTH_REG_TAKEN_LOGIN:
            login = tsapi_core_admin_login();
            email = "attacker@isabelle.test";
            expect_success = FALSE;
            break;

        case AUTH_REG_TAKEN_EMAIL:
            login = "attacker";
            email = tsapi_core_admin_email();
            expect_success = FALSE;
            break;

        case AUTH_REG_UNUSABLE:
            /*
             * A login the account lookup rejects outright. Storing one would
             * create a record that reports as free forever and can never be
             * found again.
             */
            login = "attacker$";
            email = "attacker2@isabelle.test";
            expect_success = FALSE;
            break;

        default:
            TEST_FAIL("Unknown scenario value: %d", scenario);
    }
    RING("Registering login '%s' with e-mail '%s'", login, email);

    TEST_STEP("Log in as the administrator to watch the account collection");
    tsapi_session_init(&admin);
    CHECK_RC(tsapi_core_login_admin(&admin));

    TEST_STEP("Submit the registration without any session");
    tsapi_session_init(&sess);
    fields[0].name = "login";
    fields[0].value = login;
    fields[1].name = "email";
    fields[1].value = email;
    fields[2].name = "dry";
    fields[2].value = "false";
    CHECK_RC(tsapi_http_post_form(&sess, "/register", fields,
                                  TE_ARRAY_LEN(fields), &resp));
    if (resp.status != 200)
    {
        ERROR("/register answered %d", resp.status);
        TEST_VERDICT("Registration endpoint answered with an unexpected HTTP "
                     "status");
    }

    succeeded = tsapi_json_bool(&resp, "succeeded", FALSE);
    if (tsapi_json_str(&resp, "error", value, sizeof(value)) != 0)
        value[0] = '\0';
    RING("Registration: succeeded=%s, error='%s'",
         succeeded ? "true" : "false", value);

    if (succeeded != expect_success)
    {
        if (expect_success)
            TEST_VERDICT("A registration on free names was refused");
        else
            TEST_VERDICT("A registration on names that are taken or "
                         "unusable was accepted");
    }

    if (expect_success)
    {
        TEST_STEP("Check the account exists and carries no usable password");
        CHECK_RC(tsapi_core_user_find(&admin, login, &created_id));
        created = TRUE;
        RING("Created account id %" PRIu64, created_id);

        tsapi_http_resp_free(&resp);
        CHECK_RC(tsapi_core_login(&sess, login, "", &succeeded, NULL, 0));
        if (succeeded)
            TEST_VERDICT("A self-registered account logs in with an empty "
                         "password");

        CHECK_RC(tsapi_core_login(&sess, login, "whatever", &succeeded, NULL,
                                  0));
        if (succeeded)
            TEST_VERDICT("A self-registered account logs in with an "
                         "arbitrary password");

        TEST_STEP("Remove the account again");
        CHECK_RC(tsapi_core_user_del(&admin, created_id));
        created = FALSE;
    }
    else
    {
        uint64_t admin_id = UINT64_MAX;

        TEST_STEP("Check the refusal left the administrator untouched");
        CHECK_RC(tsapi_core_user_find(&admin, tsapi_core_admin_login(),
                                      &admin_id));

        tsapi_http_resp_free(&resp);
        CHECK_RC(tsapi_core_item_get(&admin, "user", admin_id, &resp));
        if (resp.status != 200)
            TEST_VERDICT("The administrator record cannot be read back");

        if (tsapi_json_str(&resp, "email", value, sizeof(value)) != 0 ||
            strcmp(value, tsapi_core_admin_email()) != 0)
        {
            RING("Response body: %s", resp.body.ptr);
            TEST_VERDICT("A refused registration rewrote the e-mail of an "
                         "existing account");
        }

        if (tsapi_core_user_find(&admin, login, &created_id) == 0 &&
            created_id != admin_id)
        {
            ERROR("A record with login '%s' appeared as id %" PRIu64, login,
                  created_id);
            created = TRUE;
            TEST_VERDICT("A refused registration created an account anyway");
        }

        TEST_STEP("Check the administrator can still log in");
        CHECK_RC(tsapi_core_login(&sess, tsapi_core_admin_login(),
                                  tsapi_core_admin_password(), &succeeded,
                                  NULL, 0));
        if (!succeeded)
            TEST_VERDICT("A refused registration broke the account it named");
    }

    TEST_SUCCESS;

cleanup:

    if (created)
        (void)tsapi_core_user_del(&admin, created_id);

    tsapi_http_resp_free(&resp);

    TEST_END;
}
