/** @file
 * @brief Smoke Group
 *
 * Smoke group epilogue.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "smoke/epilogue"

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_evo.h"

int
main(int argc, char **argv)
{
    TEST_START;

    tsapi_evo_analysis_hint("Smoke group epilogue. The group creates no "
                            "data, so there is nothing to clean up.");

    TEST_STEP("Finalize the smoke group");

    TEST_SUCCESS;

cleanup:

    TEST_END;
}
