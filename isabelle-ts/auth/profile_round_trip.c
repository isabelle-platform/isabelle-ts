/** @file
 * @brief Authentication Group
 *
 * Whether saving an account's own record, unchanged, costs it its password.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author midair <midair@localhost>
 */

#define TE_TEST_NAME    "auth/profile_round_trip"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"
#include "tsapi_store.h"

/** Hypothesis this test settles. */
#define ROUND_TRIP_HYPOTHESIS "admin-can-write-otp-and-sign-in-as-another-user"

/** Login of the account that saves its own record. */
#define ROUND_LOGIN "tsroundtrip"

int
main(int argc, char **argv)
{
    tsapi_session   admin;
    tsapi_session   own;
    tsapi_session   again;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    uint64_t        id = UINT64_MAX;
    te_bool         created = FALSE;
    te_bool         ok = FALSE;
    te_bool         saved = FALSE;
    te_string       record = TE_STRING_INIT;
    char            name[TSAPI_VALUE_LEN];
    char            hash[512];
    char            error[TSAPI_VALUE_LEN];

    TEST_START;

    tsapi_evo_analysis_hint("Profile round trip: a client that reads its "
                            "record and writes it back unchanged is the "
                            "normal way a profile page saves. If the read "
                            "hides a field and the write replaces the record "
                            "whole, the save silently drops that field - "
                            "and a dropped password hash is a locked-out "
                            "account.");

    TEST_STEP("Provision an account that will save its own record");
    tsapi_session_init(&admin);
    tsapi_session_init(&own);
    tsapi_session_init(&again);
    CHECK_RC(tsapi_core_login_admin(&admin));
    CHECK_RC(tsapi_core_user_add(&admin, ROUND_LOGIN,
                                 ROUND_LOGIN "@isabelle.test",
                                 "{\"role_is_active\":true}", &id));
    created = TRUE;

    TEST_STEP("Control: the account signs in with its password");
    CHECK_RC(tsapi_core_login(&own, ROUND_LOGIN, tsapi_core_user_password(),
                              &ok, NULL, 0));
    if (!ok)
        TEST_FAIL("The control account cannot sign in before the save");

    TEST_STEP("Read the own record");
    CHECK_RC(tsapi_core_item_get(&own, "user", id, &resp));
    if (resp.status != 200 || resp.body.ptr == NULL)
        TEST_FAIL("The account cannot read its own record");
    if (tsapi_json_str(&resp, "name", name, sizeof(name)) != 0)
        name[0] = '\0';
    if (tsapi_json_str(&resp, "password", hash, sizeof(hash)) != 0)
        hash[0] = '\0';
    RING("The record was read; it %s a stored password",
         hash[0] != '\0' ? "shows" : "does not show");

    TEST_STEP("Write the record back unchanged, replacing the stored one");
    /*
     * What the client saw is what it writes: the fields the read showed, the
     * fields it did not show stay out of the body.
     */
    CHECK_RC(te_string_append(&record, "{\"id\":%" PRIu64 ",\"strs\":{"
                              "\"login\":\"%s\",\"email\":\"%s@isabelle.test\"",
                              id, ROUND_LOGIN, ROUND_LOGIN));
    if (name[0] != '\0')
    {
        CHECK_RC(te_string_append(&record, ",\"name\":\"%s\"", name));
    }
    if (hash[0] != '\0')
    {
        CHECK_RC(te_string_append(&record, ",\"password\":\"%s\"", hash));
    }
    CHECK_RC(te_string_append(&record, "},\"bools\":{\"role_is_active\":true}}"));
    CHECK_RC(tsapi_core_item_edit_result(&own, "user", id, record.ptr, FALSE,
                                         &saved, error, sizeof(error)));
    RING("The save was %s %s", saved ? "accepted" : "refused", error);

    TEST_STEP("Sign in again with the same password");
    CHECK_RC(tsapi_core_login(&again, ROUND_LOGIN, tsapi_core_user_password(),
                              &ok, NULL, 0));
    if (!ok)
    {
        RING("Hypothesis %s: the password no longer signs in",
             ROUND_TRIP_HYPOTHESIS);
        ERROR_VERDICT("A profile round trip erased the stored password hash");
        TEST_STOP;
    }

    TEST_STEP("Record what was found");
    TEST_ARTIFACT("Hypothesis %s: the save was %s and the password still "
                  "signs in", ROUND_TRIP_HYPOTHESIS,
                  saved ? "accepted" : "refused");

    TEST_STEP("Remove the account");
    CHECK_RC(tsapi_core_user_del(&admin, id));
    created = FALSE;

    TEST_SUCCESS;

cleanup:

    if (created)
        (void)tsapi_core_user_del(&admin, id);
    te_string_free(&record);
    tsapi_http_resp_free(&resp);

    TEST_END;
}
