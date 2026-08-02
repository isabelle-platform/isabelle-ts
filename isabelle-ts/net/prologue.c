/** @file
 * @brief Transport Group
 *
 * Transport group prologue.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "net/prologue"

#include "te_config.h"
#include "tapi_test.h"
#include "tapi_rpc.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

int
main(int argc, char **argv)
{
    rcf_rpc_server *pco = NULL;

    TEST_START;

    tsapi_evo_analysis_hint("Transport group prologue. Checking that the "
                            "Test Agent answers and that the server under "
                            "test is up, before anything starts abusing "
                            "either.");

    TEST_STEP("Wait until the server answers");
    if (tsapi_core_wait_ready(30) != 0)
        TEST_VERDICT("Isabelle Core is not reachable");

    TEST_STEP("Bring up an RPC server on the agent");
    CHECK_RC(rcf_rpc_server_create(tsapi_core_ta(), "pco_prologue", &pco));
    RING("RPC server is up on agent %s", tsapi_core_ta());

    TEST_SUCCESS;

cleanup:

    if (pco != NULL)
        CLEANUP_CHECK_RC(rcf_rpc_server_destroy(pco));

    TEST_END;
}
