/** @file
 * @brief Smoke Group
 *
 * Smoke group prologue.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "smoke/prologue"

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"

int
main(int argc, char **argv)
{
    TEST_START;

    tsapi_evo_analysis_hint("Smoke group prologue. Checking that the server "
                            "under test is reachable.");

    TEST_STEP("Wait until the server answers");
    if (tsapi_core_wait_ready(30) != 0)
        TEST_VERDICT("Isabelle Core is not reachable");

    TEST_SUCCESS;

cleanup:

    TEST_END;
}
