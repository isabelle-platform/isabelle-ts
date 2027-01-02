/** @file
 * @brief Authentication Group
 *
 * Whether an administrator can write a one-time code for somebody else and
 * use it to become that account.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author midair <midair@localhost>
 */

#define TE_TEST_NAME    "auth/admin_otp_write"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"
#include "tsapi_store.h"

/** Hypothesis this test settles. */
#define WRITE_HYPOTHESIS "admin-can-write-otp-and-sign-in-as-another-user"

/** The code the administrator writes. */
#define WRITTEN_CODE "123456789"

/** Login of the account the administrator writes to. */
#define VICTIM_LOGIN "tsotpwrite"

int
main(int argc, char **argv)
{
    tsapi_session   admin;
    tsapi_session   victim;
    tsapi_session   stranger;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    uint64_t        id = UINT64_MAX;
    te_bool         created = FALSE;
    te_bool         ok = FALSE;
    te_bool         edited = FALSE;
    char            item[192];
    char            error[TSAPI_VALUE_LEN];

    TEST_START;

    tsapi_evo_analysis_hint("Admin-written one-time code: the item endpoint "
                            "takes the client's record as it is, and the "
                            "sign-in accepts any live stored code. If both "
                            "are true an administrator can choose the code "
                            "and become the account, and the account's own "
                            "sessions stay open while it happens.");

    TEST_STEP("Log in as the administrator and provision the account");
    tsapi_session_init(&admin);
    tsapi_session_init(&victim);
    tsapi_session_init(&stranger);
    CHECK_RC(tsapi_core_login_admin(&admin));
    CHECK_RC(tsapi_core_user_add(&admin, VICTIM_LOGIN,
                                 VICTIM_LOGIN "@isabelle.test",
                                 "{\"role_is_active\":true}", &id));
    created = TRUE;

    TEST_STEP("Control: the account signs in with its real password");
    CHECK_RC(tsapi_core_login(&victim, VICTIM_LOGIN,
                              tsapi_core_user_password(), &ok, NULL, 0));
    if (!ok)
        TEST_FAIL("The control account cannot sign in before the edit, so "
                  "the rest proves nothing");

    TEST_STEP("Control: the written code is not a password of the account");
    CHECK_RC(tsapi_core_login(&stranger, VICTIM_LOGIN, WRITTEN_CODE, &ok,
                              NULL, 0));
    if (ok)
        TEST_FAIL("The code to be written already signs in");

    TEST_STEP("Write a code and its expiry into the account as the admin");
    snprintf(item, sizeof(item),
             "{\"strs\":{\"otp\":\"%s\"},"
             "\"u64s\":{\"otp_expires_at\":%" PRIu64 "}}",
             WRITTEN_CODE, (uint64_t)time(NULL) + 600);
    CHECK_RC(tsapi_core_item_edit_result(&admin, "user", id, item, TRUE,
                                         &edited, error, sizeof(error)));
    RING("The edit %s the write %s", edited ? "accepted" : "refused", error);

    TEST_STEP("Sign in as the account with the written code");
    CHECK_RC(tsapi_core_login(&stranger, VICTIM_LOGIN, WRITTEN_CODE, &ok,
                              NULL, 0));
    if (ok)
    {
        RING("Hypothesis %s: the written code opened a session", WRITE_HYPOTHESIS);
        ERROR_VERDICT("An admin-written OTP signs in as another account");
        TEST_STOP;
    }

    TEST_STEP("Read the account back as itself and sign in with its password");
    CHECK_RC(tsapi_core_login(&victim, VICTIM_LOGIN,
                              tsapi_core_user_password(), &ok, NULL, 0));
    if (!ok)
    {
        RING("Hypothesis %s: the password no longer signs in",
             WRITE_HYPOTHESIS);
        ERROR_VERDICT("An admin edit erased the stored password hash");
        TEST_STOP;
    }
    CHECK_RC(tsapi_core_item_get(&victim, "user", id, &resp));
    RING("Reading the account back answered %d", resp.status);

    TEST_STEP("Record what was found");
    TEST_ARTIFACT("Hypothesis %s: the edit was %s, the written code did not "
                  "sign in and the password still does", WRITE_HYPOTHESIS,
                  edited ? "accepted" : "refused");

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
