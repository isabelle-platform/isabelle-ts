/** @file
 * @brief Settings Group
 *
 * What a settings write does to the settings it does not mention.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "setting/replacement"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** A setting the site exposes to everyone. */
#define SETTING_PUBLIC "Isabelle TS Replacement"

/** A setting that must stay behind the administrator check. */
#define SETTING_PRIVATE "hunter2-not-for-the-public"

int
main(int argc, char **argv)
{
    tsapi_session    sess;
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field field;
    char             value[TSAPI_VALUE_LEN];

    TEST_START;

    tsapi_evo_analysis_hint("Settings writes: the endpoint takes an item and "
                            "stores it as the settings object. Whether that "
                            "is a merge or a replacement decides what a "
                            "client that sends one field does to all the "
                            "others.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Write two settings at once");
    field.name = "item";
    field.value = "{\"strs\":{\"site_name\":\"" SETTING_PUBLIC "\","
                  "\"smtp_password\":\"" SETTING_PRIVATE "\"}}";
    CHECK_RC(tsapi_http_post_form(&sess, "/setting/edit", &field, 1, &resp));
    if (resp.status != 200)
        TEST_VERDICT("Administrator cannot write the settings");

    TEST_STEP("Check both were stored");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&sess, "/setting/list", &resp));
    if (resp.status != 200)
        TEST_VERDICT("Administrator cannot read the settings");
    if (!tsapi_http_body_has(&resp, SETTING_PUBLIC) ||
        !tsapi_http_body_has(&resp, SETTING_PRIVATE))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("A settings write did not store what it was given");
    }

    TEST_STEP("Check the private setting stays behind the login");
    /*
     * The status endpoint is unauthenticated and serves a handful of
     * settings to whoever asks - the site name, the logo, the licence line.
     * Everything else in the same object must stay where it is.
     */
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(NULL, "/is_logged_in", &resp));
    if (tsapi_json_str(&resp, "site_name", value, sizeof(value)) != 0 ||
        strcmp(value, SETTING_PUBLIC) != 0)
    {
        TEST_VERDICT("The status endpoint does not report the site name that "
                     "was written");
    }
    if (tsapi_http_body_has(&resp, SETTING_PRIVATE) ||
        tsapi_http_body_has(&resp, "smtp_password"))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("The unauthenticated status endpoint serves settings "
                     "that are not meant to be public");
    }

    TEST_STEP("Write one of the two settings again, on its own");
    tsapi_http_resp_free(&resp);
    field.value = "{\"strs\":{\"site_name\":\"" SETTING_PUBLIC "\"}}";
    CHECK_RC(tsapi_http_post_form(&sess, "/setting/edit", &field, 1, &resp));
    if (resp.status != 200)
        TEST_VERDICT("Administrator cannot write the settings");

    TEST_STEP("Check what happened to the setting that was not mentioned");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&sess, "/setting/list", &resp));
    RING("Settings after the partial write: %s", resp.body.ptr);

    /*
     * A settings write is a replacement, not a merge: the object that
     * arrives becomes the settings object outright. A client that reads the
     * settings, changes one field and sends only that field back therefore
     * deletes every other setting - which is exactly what the shape of the
     * endpoint invites it to do. The behaviour is pinned here so that a
     * change in either direction is noticed.
     */
    if (tsapi_http_body_has(&resp, SETTING_PRIVATE))
    {
        RING("The settings write merged into the stored object");
        TEST_VERDICT("Settings writes merge, while the suite expects them to "
                     "replace");
    }

    RING("A settings write replaces the whole object: the setting that was "
         "not mentioned is gone");

    TEST_STEP("Clear the settings again");
    tsapi_http_resp_free(&resp);
    field.value = "{\"strs\":{\"site_name\":\"\"}}";
    CHECK_RC(tsapi_http_post_form(&sess, "/setting/edit", &field, 1, &resp));
    if (resp.status != 200)
        TEST_VERDICT("Settings could not be restored");

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
