/** @file
 * @brief Stress Group
 *
 * Stress group epilogue.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "stress/epilogue"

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

    tsapi_evo_analysis_hint("Stress group epilogue. Checking the server "
                            "outlived the group and clearing what it left "
                            "behind.");

    TEST_STEP("Check the server is still answering");
    if (tsapi_http_get(NULL, "/is_logged_in", &resp) != 0 ||
        resp.status != 200)
    {
        TEST_VERDICT("Isabelle Core stopped answering during the group");
    }

    TEST_STEP("Empty the test collection");
    tsapi_session_init(&sess);
    if (tsapi_core_login_admin(&sess) != 0)
        TEST_VERDICT("Seeded administrator cannot log in");
    if (tsapi_core_collection_wipe(&sess, tsapi_core_collection(), NULL) != 0)
        TEST_VERDICT("Test collection cannot be emptied");

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
