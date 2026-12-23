/** @file
 * @brief Settings Group
 *
 * Reading and writing site settings, and who may do it.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "setting/settings"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Site name the test writes. */
#define SETTING_SITE_NAME "Isabelle TS Site"

/** Site name before that; `public_settings` in the seed names its key. */
#define SETTING_OLD_NAME "Isabelle TS Before"

/** Value of a setting `public_settings` does not name. */
#define SETTING_PRIVATE "ts-for-administrators"

/** Account the iteration acts as. */
typedef enum setting_role {
    SETTING_ROLE_ADMIN, /**< Seeded administrator */
    SETTING_ROLE_USER,  /**< Seeded regular user */
} setting_role;

#define SETTING_ROLE_LIST \
    { "admin", SETTING_ROLE_ADMIN }, \
    { "user",  SETTING_ROLE_USER  }

int
main(int argc, char **argv)
{
    setting_role     role;
    te_bool          is_admin;
    tsapi_session    sess;
    tsapi_session    admin;
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field write = {
        "item", "{\"strs\":{\"site_name\":\"" SETTING_SITE_NAME "\"}}"
    };
    tsapi_http_field prepare = {
        "item", "{\"strs\":{\"site_name\":\"" SETTING_OLD_NAME "\","
                "\"ts_private\":\"" SETTING_PRIVATE "\"}}"
    };
    tsapi_http_field clear = { "item", "{\"strs\":{\"site_name\":\"\"}}" };
    char             value[TSAPI_VALUE_LEN];
    te_bool          written = FALSE;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(role, SETTING_ROLE_LIST);

    is_admin = (role == SETTING_ROLE_ADMIN);

    tsapi_evo_analysis_hint("Settings check. The settings object is both "
                            "read and written by administrators only, and "
                            "what it holds shows up on the unauthenticated "
                            "status endpoint.");

    TEST_STEP("Store, as the administrator, a setting for everybody and one "
              "for administrators");
    tsapi_session_init(&admin);
    CHECK_RC(tsapi_core_login_admin(&admin));
    CHECK_RC(tsapi_http_post_form(&admin, "/setting/edit", &prepare, 1,
                                  &resp));
    if (resp.status != 200)
        TEST_VERDICT("Administrator cannot write the settings");
    written = TRUE;

    TEST_STEP("Log in");
    tsapi_session_init(&sess);
    if (is_admin)
        CHECK_RC(tsapi_core_login_admin(&sess));
    else
        CHECK_RC(tsapi_core_login_user(&sess));

    TEST_STEP("Read the settings");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&sess, "/setting/list", &resp));
    RING("/setting/list answered %d", resp.status);

    if (resp.status != 200)
        TEST_VERDICT("An active account cannot read the settings");
    if (!tsapi_http_body_has(&resp, SETTING_OLD_NAME))
        TEST_VERDICT("A setting meant for every reader is not served");
    if (is_admin && !tsapi_http_body_has(&resp, SETTING_PRIVATE))
        TEST_VERDICT("Administrator is not given every setting");
    if (!is_admin && (tsapi_http_body_has(&resp, SETTING_PRIVATE) ||
                      tsapi_http_body_has(&resp, "ts_private")))
        TEST_VERDICT("Regular user was given a setting that is not public");

    TEST_STEP("Write a new site name");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_post_form(&sess, "/setting/edit", &write, 1, &resp));
    RING("/setting/edit answered %d", resp.status);

    if (!is_admin)
    {
        if (resp.status != 403)
            TEST_VERDICT("Regular user was allowed to write the settings");

        TEST_STEP("Check the refusal changed nothing");
        tsapi_http_resp_free(&resp);
        CHECK_RC(tsapi_http_get(NULL, "/is_logged_in", &resp));
        if (tsapi_http_body_has(&resp, SETTING_SITE_NAME))
            TEST_VERDICT("Refused settings write took effect anyway");

        TEST_SUCCESS;
    }

    if (resp.status != 200)
        TEST_VERDICT("Administrator cannot write the settings");

    TEST_STEP("Read the settings back");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&sess, "/setting/list", &resp));
    if (resp.status != 200)
        TEST_VERDICT("Settings cannot be read back after a write");

    if (tsapi_json_str(&resp, "site_name", value, sizeof(value)) != 0 ||
        strcmp(value, SETTING_SITE_NAME) != 0)
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("Settings do not carry the site name that was written");
    }

    TEST_STEP("Check the status endpoint reports the new site name");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(NULL, "/is_logged_in", &resp));
    if (tsapi_json_str(&resp, "site_name", value, sizeof(value)) != 0 ||
        strcmp(value, SETTING_SITE_NAME) != 0)
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("Status endpoint does not report the written site name");
    }

    TEST_STEP("Clear the site name again");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_post_form(&sess, "/setting/edit", &clear, 1, &resp));
    if (resp.status != 200)
        TEST_VERDICT("Site name cannot be cleared");
    written = FALSE;

    TEST_SUCCESS;

cleanup:

    if (written)
    {
        tsapi_http_resp resp_clear = TSAPI_HTTP_RESP_INIT;

        (void)tsapi_http_post_form(&admin, "/setting/edit", &clear, 1,
                                   &resp_clear);
        tsapi_http_resp_free(&resp_clear);
    }

    tsapi_http_resp_free(&resp);

    TEST_END;
}
