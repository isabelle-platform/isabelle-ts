/** @file
 * @brief Isabelle Core Test Suite
 *
 * Test Suite prologue.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "prologue"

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

    tsapi_evo_analysis_hint("Isabelle Core test suite. The server under test "
                            "is started outside the Tester and is reached "
                            "over plain HTTP.");

    TEST_STEP("Log the configuration of the run");
    RING("Isabelle Core URL: %s", tsapi_core_url());
    RING("Administrator: %s <%s>", tsapi_core_admin_login(),
         tsapi_core_admin_email());
    RING("Regular user: %s <%s>", tsapi_core_user_login(),
         tsapi_core_user_email());
    RING("Item collection: %s", tsapi_core_collection());

    TEST_STEP("Wait until the server answers");
    if (tsapi_core_wait_ready(60) != 0)
        TEST_VERDICT("Isabelle Core is not reachable");

    TEST_STEP("Log in as the seeded administrator");
    tsapi_session_init(&sess);
    if (tsapi_core_login_admin(&sess) != 0)
        TEST_VERDICT("Seeded administrator cannot log in");

    TEST_STEP("Log out again to leave no session behind");
    if (tsapi_core_logout(&sess) != 0)
        TEST_VERDICT("Logout of the seeded administrator failed");

    TEST_SUCCESS;

cleanup:

    TEST_END;
}
