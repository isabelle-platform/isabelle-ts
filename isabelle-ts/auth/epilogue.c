/** @file
 * @brief Authentication Group
 *
 * Authentication group epilogue.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/epilogue"

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_evo.h"

int
main(int argc, char **argv)
{
    TEST_START;

    tsapi_evo_analysis_hint("Authentication group epilogue. Sessions are "
                            "per-test, so there is nothing to release.");

    TEST_STEP("Finalize the authentication group");

    TEST_SUCCESS;

cleanup:

    TEST_END;
}
