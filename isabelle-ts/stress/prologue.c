/** @file
 * @brief Stress Group
 *
 * Stress group prologue.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "stress/prologue"

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

int
main(int argc, char **argv)
{
    tsapi_session sess;

    TEST_START;

    tsapi_evo_analysis_hint("Stress group prologue. Making sure the server "
                            "is up and the test collection is empty before "
                            "anything starts hammering it.");

    TEST_STEP("Wait until the server answers");
    if (tsapi_core_wait_ready(30) != 0)
        TEST_VERDICT("Isabelle Core is not reachable");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    if (tsapi_core_login_admin(&sess) != 0)
        TEST_VERDICT("Seeded administrator cannot log in");

    TEST_STEP("Empty the test collection");
    if (tsapi_core_collection_wipe(&sess, tsapi_core_collection(), NULL) != 0)
        TEST_VERDICT("Test collection cannot be emptied");

    TEST_SUCCESS;

cleanup:

    TEST_END;
}
