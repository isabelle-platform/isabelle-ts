/** @file
 * @brief API Token Group
 *
 * Authentication group epilogue.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "token/epilogue"

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_evo.h"

int
main(int argc, char **argv)
{
    TEST_START;

    tsapi_evo_analysis_hint("API token group epilogue. Every token these tests "
                            "issue is revoked by the test that made it.");

    TEST_STEP("Finalize the API token group");

    TEST_SUCCESS;

cleanup:

    TEST_END;
}
