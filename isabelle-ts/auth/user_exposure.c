/** @file
 * @brief Authentication Group
 *
 * What a plain account can read out of the account collection.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/user_exposure"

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
#define EXPOSURE_HYPOTHESIS "user-list-serves-own-password-hash-and-otp"

/**
 * Whether an item carries credential material.
 *
 * @param resp  Response holding one account record
 *
 * @return @c TRUE when a stored hash or a one-time code is in it.
 */
static te_bool
exposure_has_credentials(const tsapi_http_resp *resp)
{
    return tsapi_http_body_has(resp, "argon2") ||
           tsapi_http_body_has(resp, "\"otp\"");
}

int
main(int argc, char **argv)
{
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    tsapi_session   admin;
    uint64_t        other = UINT64_MAX;
    te_bool         other_created = FALSE;
    te_bool         signed_in = FALSE;
    te_bool         admin_sees_otp = FALSE;
    char            marker[128] = "";
    char            seen[TSAPI_VALUE_LEN] = "";
    uint64_t        ids[64];
    uint64_t        own = UINT64_MAX;
    size_t          num = 0;
    size_t          i;
    unsigned int    others = 0;
    te_bool         own_exposed = FALSE;

    TEST_START;

    tsapi_evo_analysis_hint("Account collection exposure: the account records "
                            "hold password hashes and live one-time codes, "
                            "and the item endpoints serve them like any "
                            "other collection unless something redacts them. "
                            "The question is whose records a plain account "
                            "gets to see in full.");

    TEST_STEP("Log in as a plain account");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_user(&sess));

    TEST_STEP("Check the unauthenticated status endpoint leaks nothing");
    CHECK_RC(tsapi_http_get(NULL, "/is_logged_in", &resp));
    if (exposure_has_credentials(&resp))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("The status endpoint carries credential material");
    }

    TEST_STEP("Find out which account the caller is");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&sess, "/is_logged_in", &resp));
    CHECK_RC(tsapi_json_u64(&resp, "id", &own));
    RING("The caller is account %" PRIu64, own);

    TEST_STEP("Read the account collection as that account");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_core_item_list(&sess, "user", "sort_key=id", &resp));
    RING("Listing the account collection answered %d", resp.status);

    if (resp.status != 200)
    {
        TEST_STEP("Reading is refused, so nothing can leak this way");
        TEST_SUCCESS;
    }

    CHECK_RC(tsapi_core_list_ids(&resp, ids, TE_ARRAY_LEN(ids), &num));
    if (num < 2)
        TEST_FAIL("The listing holds %zu accounts, too few to judge", num);

    TEST_STEP("Check every other account comes back redacted");
    /*
     * Each record is fetched on its own, because a hash somewhere in a
     * listing of every account says nothing about whose it is.
     */
    for (i = 0; i < num; i++)
    {
        tsapi_http_resp one = TSAPI_HTTP_RESP_INIT;
        te_bool         exposed;

        CHECK_RC(tsapi_core_item_get(&sess, "user", ids[i], &one));
        exposed = (one.status == 200) &&
                  (exposure_has_credentials(&one) ||
                   tsapi_http_credential_key(&one, NULL, 0));

        if (ids[i] == own)
        {
            own_exposed = exposed;
        }
        else if (exposed)
        {
            others++;
            RING("Account %" PRIu64 " came back with credentials: %s", ids[i],
                 one.body.ptr);
        }

        tsapi_http_resp_free(&one);
    }

    RING("%zu accounts read, %u of them somebody else's and unredacted", num,
         others);

    if (others > 0)
    {
        TEST_VERDICT("A plain account can read stored password hashes from "
                     "the account collection");
    }

    TEST_STEP("Check the stored password is real by signing in with it");
    /* Known-bad control: a record with no password would pass trivially. */
    CHECK_RC(tsapi_core_login(&sess, tsapi_core_user_login(),
                              tsapi_core_user_password(), &signed_in, NULL,
                              0));
    if (!signed_in)
        TEST_FAIL("The control account cannot sign in with its password, so "
                  "a clean record proves nothing");

    TEST_STEP("Check what the caller can still read about itself");
    /*
     * The record the caller owns must not come back whole, stored hash
     * included. Nothing a client does needs it, and a session that leaks - a
     * stolen cookie, a script on the page - hands over material for an
     * offline attack on that one password.
     */
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_core_item_get(&sess, "user", own, &resp));
    if (resp.status == 200 &&
        (exposure_has_credentials(&resp) || own_exposed ||
         tsapi_json_str(&resp, "password", marker, sizeof(marker)) == 0 ||
         tsapi_http_credential_key(&resp, marker, sizeof(marker))))
    {
        RING("Hypothesis %s: the owner's record carries field '%s'",
             EXPOSURE_HYPOTHESIS, marker);
        ERROR_VERDICT("An account can read its own stored password hash");
        TEST_STOP;
    }

    TEST_STEP("Issue a code for the plain account and read it as the admin");
    tsapi_session_init(&admin);
    CHECK_RC(tsapi_core_login_admin(&admin));
    CHECK_RC(tsapi_core_user_add(&admin, "tsexpose", "tsexpose@isabelle.test",
                                 "{\"role_is_active\":true}", &other));
    other_created = TRUE;
    {
        tsapi_http_field field = { "username", "tsexpose" };
        tsapi_http_resp  gen = TSAPI_HTTP_RESP_INIT;

        CHECK_RC(tsapi_http_post_form(NULL, "/gen_otp", &field, 1, &gen));
        tsapi_http_resp_free(&gen);
    }
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_core_item_get(&admin, "user", other, &resp));
    if (resp.status == 200 &&
        tsapi_json_str(&resp, "otp", seen, sizeof(seen)) == 0 &&
        seen[0] != '\0')
        admin_sees_otp = TRUE;
    RING("Admin read of account %" PRIu64 " answered %d, code shown: %s",
         other, resp.status, admin_sees_otp ? "yes" : "no");

    if (admin_sees_otp)
    {
        RING("Hypothesis %s: the admin read a live code of %zu characters",
             EXPOSURE_HYPOTHESIS, strlen(seen));
        ERROR_VERDICT("An admin can read another account's live OTP");
        TEST_STOP;
    }

    TEST_STEP("Record what was found");
    TEST_ARTIFACT("Hypothesis %s: the owner's record and an admin's read of "
                  "another account carry no credential field",
                  EXPOSURE_HYPOTHESIS);

    TEST_STEP("Remove the account");
    CHECK_RC(tsapi_core_user_del(&admin, other));
    other_created = FALSE;

    TEST_SUCCESS;

cleanup:

    if (other_created)
        (void)tsapi_core_user_del(&admin, other);

    tsapi_http_resp_free(&resp);

    TEST_END;
}
