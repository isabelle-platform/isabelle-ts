/** @file
 * @brief Settings Group
 *
 * Which fields of a stored secret come back masked.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "setting/secret_fields"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Value that must never come back to the caller. */
#define SECRET_VALUE "must-not-be-readable"

/** Which field name the iteration stores the value under. */
typedef enum secret_field {
    SECRET_FIELD_PREFIXED,      /**< A name the masking rule recognises */
    SECRET_FIELD_CREDENTIAL,    /**< A credential name it does not */
} secret_field;

#define SECRET_FIELD_LIST \
    { "prefixed",   SECRET_FIELD_PREFIXED   }, \
    { "credential", SECRET_FIELD_CREDENTIAL }

int
main(int argc, char **argv)
{
    secret_field    field;
    const char     *key;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    uint64_t        id = UINT64_MAX;
    te_bool         stored = FALSE;
    char            body[512];
    char            value[TSAPI_VALUE_LEN];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(field, SECRET_FIELD_LIST);

    tsapi_evo_analysis_hint("Secret masking: the store hides a field when its "
                            "name says the field is a secret. Everything that "
                            "goes into the store is a secret by construction, "
                            "so the interesting question is what happens to a "
                            "field whose name does not follow the rule.");

    TEST_STEP("Pick the field name for this iteration");
    switch (field)
    {
        case SECRET_FIELD_PREFIXED:
            key = "secret_token";
            break;

        case SECRET_FIELD_CREDENTIAL:
            /*
             * A name any operator would consider a credential, and one the
             * suite's own listing guard refuses to filter on - but not one
             * the masking rule recognises.
             */
            key = "password";
            break;

        default:
            TEST_FAIL("Unknown field value: %d", field);
    }
    RING("Storing the value under the field name '%s'", key);

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Store a secret carrying that field");
    snprintf(body, sizeof(body),
             "{\"strs\":{\"name\":\"ts-fields\",\"%s\":\"" SECRET_VALUE
             "\"}}", key);
    CHECK_RC(tsapi_http_post_json(&sess, "/secret/edit", body, &resp));
    if (resp.status != 200 || !tsapi_json_bool(&resp, "succeeded", FALSE))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("Administrator cannot store a secret");
    }
    CHECK_RC(tsapi_json_u64(&resp, "id", &id));
    stored = TRUE;

    TEST_STEP("Read it back");
    tsapi_http_resp_free(&resp);
    snprintf(body, sizeof(body), "{\"id\":%" PRIu64 "}", id);
    CHECK_RC(tsapi_http_post_json(&sess, "/secret/get", body, &resp));
    if (resp.status != 200)
        TEST_VERDICT("Stored secret cannot be read back");
    RING("Secret as it comes back: %s", resp.body.ptr);

    TEST_STEP("Check the value did not come back with it");
    /*
     * Known issue for the unprefixed name. Masking is decided by a name
     * prefix, so a value stored under any other name - password, api_key,
     * token - is handed back in clear to every administrator session,
     * including one riding a stolen cookie. The store is the one place in
     * the system whose whole purpose is that reading is not possible.
     */
    if (tsapi_json_str(&resp, key, value, sizeof(value)) != 0)
        TEST_VERDICT("The stored field is missing from the secret");

    if (strcmp(value, "<hidden>") != 0)
    {
        TEST_VERDICT("A field of a stored secret came back in clear");
    }

    if (tsapi_http_body_has(&resp, SECRET_VALUE))
        TEST_VERDICT("Secret store returned the stored value to the caller");

    TEST_STEP("Delete the secret");
    tsapi_http_resp_free(&resp);
    snprintf(body, sizeof(body), "{\"id\":%" PRIu64 "}", id);
    CHECK_RC(tsapi_http_post_json(&sess, "/secret/del", body, &resp));
    if (resp.status != 200 || !tsapi_json_bool(&resp, "succeeded", FALSE))
        TEST_VERDICT("Stored secret cannot be deleted");
    stored = FALSE;

    TEST_SUCCESS;

cleanup:

    if (stored)
    {
        tsapi_http_resp resp_del = TSAPI_HTTP_RESP_INIT;

        snprintf(body, sizeof(body), "{\"id\":%" PRIu64 "}", id);
        (void)tsapi_http_post_json(&sess, "/secret/del", body, &resp_del);
        tsapi_http_resp_free(&resp_del);
    }

    tsapi_http_resp_free(&resp);

    TEST_END;
}
