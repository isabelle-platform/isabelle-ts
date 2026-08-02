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

#include <stdio.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

int
main(int argc, char **argv)
{
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;

    TEST_START;

    tsapi_evo_analysis_hint("Account collection exposure: the account records "
                            "hold password hashes and live one-time codes, "
                            "and the item endpoints serve them like any "
                            "other collection unless something redacts them. "
                            "Redaction is supplied by plugins, so this is "
                            "what a deployment gets before it installs one.");

    TEST_STEP("Log in as a plain account");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_user(&sess));

    TEST_STEP("Check the unauthenticated status endpoint leaks nothing");
    CHECK_RC(tsapi_http_get(NULL, "/is_logged_in", &resp));
    if (tsapi_http_body_has(&resp, "password") ||
        tsapi_http_body_has(&resp, "argon2"))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("The status endpoint carries credential material");
    }

    TEST_STEP("Read the account collection as that account");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_core_item_list(&sess, "user", "sort_key=id", &resp));
    RING("Listing the account collection answered %d", resp.status);

    if (resp.status != 200)
    {
        TEST_STEP("Reading is refused, so nothing can leak this way");
        TEST_SUCCESS;
    }

    TEST_STEP("Check the records carry no credential material");
    /*
     * Known issue. With no list filter hook configured, every logged-in
     * account can read every other account in full: the stored password
     * hash, which is an offline cracking target, and the one-time code,
     * which is a live credential for as long as it has not expired.
     */
    if (tsapi_http_body_has(&resp, "argon2"))
    {
        TEST_VERDICT("A plain account can read stored password hashes from "
                     "the account collection");
    }

    if (tsapi_http_body_has(&resp, "\"otp\""))
    {
        TEST_VERDICT("A plain account can read one-time codes from the "
                     "account collection");
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
