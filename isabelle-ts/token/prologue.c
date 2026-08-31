/** @file
 * @brief API Token Group
 *
 * Authentication group prologue.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "token/prologue"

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

    tsapi_evo_analysis_hint("API token group prologue. Confirming the server "
                            "answers and the seeded accounts are usable.");

    TEST_STEP("Wait until the server answers");
    if (tsapi_core_wait_ready(30) != 0)
        TEST_VERDICT("Isabelle Core is not reachable");

    TEST_STEP("Log in as the seeded administrator");
    tsapi_session_init(&sess);
    if (tsapi_core_login_admin(&sess) != 0)
        TEST_VERDICT("Seeded administrator cannot log in");

    TEST_STEP("Log in as the seeded regular user");
    tsapi_session_init(&sess);
    if (tsapi_core_login_user(&sess) != 0)
        TEST_VERDICT("Seeded regular user cannot log in");

    TEST_SUCCESS;

cleanup:

    TEST_END;
}
