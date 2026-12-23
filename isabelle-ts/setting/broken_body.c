/** @file
 * @brief Settings Group
 *
 * A settings body that cannot be read must not replace the settings.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "setting/broken_body"

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Value the settings must still hold afterwards. */
#define SETTING_KEPT "ts-setting-kept"

/** What is wrong with the body. */
typedef enum setting_broken {
    SETTING_BROKEN_TRUNCATED,   /**< JSON that stops half way */
    SETTING_BROKEN_ABSENT,      /**< A form with no item in it */
} setting_broken;

#define SETTING_BROKEN_LIST \
    { "truncated", SETTING_BROKEN_TRUNCATED }, \
    { "absent",    SETTING_BROKEN_ABSENT    }

int
main(int argc, char **argv)
{
    setting_broken   body;
    tsapi_session    sess;
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field field = { "item", NULL };
    te_bool          written = FALSE;
    int              status;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(body, SETTING_BROKEN_LIST);

    tsapi_evo_analysis_hint("Unreadable settings: a settings write replaces "
                            "the whole object, so a body the server cannot "
                            "read, taken for an empty one, leaves an "
                            "installation with no settings at all.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Store a setting");
    field.value = "{\"strs\":{\"ts_kept\":\"" SETTING_KEPT "\"}}";
    CHECK_RC(tsapi_http_post_form(&sess, "/setting/edit", &field, 1, &resp));
    if (resp.status != 200)
        TEST_VERDICT("An administrator cannot store a setting");
    written = TRUE;

    TEST_STEP("Send the body of this iteration");
    if (body == SETTING_BROKEN_TRUNCATED)
    {
        field.value = "{\"strs\":{\"ts_kept\":\"ts-new";
    }
    else
    {
        field.name = "other";
        field.value = "nothing";
    }
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_post_form(&sess, "/setting/edit", &field, 1, &resp));
    status = resp.status;
    RING("The write answered %d", status);

    TEST_STEP("Check the setting is as it was");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&sess, "/setting/list", &resp));
    if (resp.status != 200 || !tsapi_http_body_has(&resp, SETTING_KEPT))
        TEST_VERDICT("A settings body that cannot be read erased the "
                     "settings");

    TEST_STEP("Check the write was refused as malformed");
    if (status != 400)
    {
        ERROR("The write answered %d, expected 400", status);
        TEST_VERDICT("A settings body that cannot be read was not refused");
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    if (written)
    {
        field.name = "item";
        field.value = "{}";
        CLEANUP_CHECK_RC(tsapi_http_post_form(&sess, "/setting/edit", &field,
                                              1, &resp));
        tsapi_http_resp_free(&resp);
    }

    TEST_END;
}
