/** @file
 * @brief Settings Group
 *
 * Settings group epilogue.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "setting/epilogue"

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

int
main(int argc, char **argv)
{
    tsapi_session    sess;
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field field = { "item", "{\"strs\":{\"site_name\":\"\"}}" };

    TEST_START;

    tsapi_evo_analysis_hint("Settings group epilogue. Clearing the site name "
                            "the tests wrote.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    if (tsapi_core_login_admin(&sess) != 0)
        TEST_VERDICT("Seeded administrator cannot log in");

    TEST_STEP("Clear the site name");
    CHECK_RC(tsapi_http_post_form(&sess, "/setting/edit", &field, 1, &resp));
    if (resp.status != 200)
    {
        ERROR("/setting/edit answered %d", resp.status);
        TEST_VERDICT("Settings could not be restored");
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
