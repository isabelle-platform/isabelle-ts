/** @file
 * @brief Security Plugin Group
 *
 * Security group prologue.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "sec/prologue"

#include <inttypes.h>
#include <stdint.h>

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
    uint64_t        user_id = UINT64_MAX;

    TEST_START;

    tsapi_evo_analysis_hint("Security group prologue. Confirming the server "
                            "under test was built with the security plugin, "
                            "which is what every test in the group asks "
                            "about.");

    TEST_STEP("Wait until the server answers");
    if (tsapi_core_wait_ready(30) != 0)
        TEST_VERDICT("Isabelle Core is not reachable");

    TEST_STEP("Log in as the seeded regular user");
    tsapi_session_init(&sess);
    if (tsapi_core_login_user(&sess) != 0)
    {
        /*
         * The plugin re-hashes an account that has a password but no salt,
         * which turns a seeded credential into one nobody holds. Saying so
         * here saves the reader a search through eleven identical failures.
         */
        TEST_VERDICT("Seeded regular user cannot log in - if the seed lost "
                     "its salt, the plugin has re-hashed the stored hashes");
    }

    TEST_STEP("Read the account back and look for the stored password hash");
    CHECK_RC(tsapi_core_user_find(&sess, tsapi_core_user_login(), &user_id));
    CHECK_RC(tsapi_core_item_get(&sess, "user", user_id, &resp));
    if (resp.status != 200)
        TEST_VERDICT("An account cannot read itself back");

    if (tsapi_http_body_has(&resp, "\"password\""))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("The account still carries its password hash - the "
                     "server under test has no security plugin, so the "
                     "group would be asking it about hooks it does not have");
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
