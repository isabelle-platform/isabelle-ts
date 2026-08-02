/** @file
 * @brief Transport Group
 *
 * Transport group epilogue.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "net/epilogue"

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

int
main(int argc, char **argv)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;

    TEST_START;

    tsapi_evo_analysis_hint("Transport group epilogue. Checking the server "
                            "outlived everything the group did to its "
                            "connections.");

    TEST_STEP("Check the server is still answering");
    if (tsapi_http_get(NULL, "/is_logged_in", &resp) != 0 ||
        resp.status != 200)
    {
        TEST_VERDICT("Isabelle Core stopped answering during the group");
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
