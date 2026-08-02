/** @file
 * @brief Settings Group
 *
 * Settings group prologue.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "setting/prologue"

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

    tsapi_evo_analysis_hint("Settings group prologue. Confirming the "
                            "settings endpoint answers an administrator.");

    TEST_STEP("Wait until the server answers");
    if (tsapi_core_wait_ready(30) != 0)
        TEST_VERDICT("Isabelle Core is not reachable");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    if (tsapi_core_login_admin(&sess) != 0)
        TEST_VERDICT("Seeded administrator cannot log in");

    TEST_STEP("Read the settings once");
    CHECK_RC(tsapi_http_get(&sess, "/setting/list", &resp));
    if (resp.status != 200)
    {
        ERROR("/setting/list answered %d", resp.status);
        TEST_VERDICT("Settings endpoint refused the administrator");
    }
    RING("Current settings: %s", resp.body.ptr);

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
