/** @file
 * @brief Settings Group
 *
 * The encrypted secret store, and who may reach it.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "setting/secrets"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Name of the secret the test stores. */
#define SECRET_NAME  "ts-secret"

/** Value of the secret the test stores; must never come back in clear. */
#define SECRET_VALUE "topsecret-value"

/** Account the iteration acts as. */
typedef enum secret_role {
    SECRET_ROLE_ADMIN,  /**< Seeded administrator */
    SECRET_ROLE_USER,   /**< Seeded regular user */
} secret_role;

#define SECRET_ROLE_LIST \
    { "admin", SECRET_ROLE_ADMIN }, \
    { "user",  SECRET_ROLE_USER  }

int
main(int argc, char **argv)
{
    secret_role     role;
    te_bool         is_admin;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    uint64_t        id = UINT64_MAX;
    te_bool         stored = FALSE;
    char            body[256];
    char            value[TSAPI_VALUE_LEN];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(role, SECRET_ROLE_LIST);

    is_admin = (role == SECRET_ROLE_ADMIN);

    tsapi_evo_analysis_hint("Secret store check. Values whose key starts "
                            "with 'secret' come back masked, so a client can "
                            "round-trip an item it is not allowed to read.");

    TEST_STEP("Log in");
    tsapi_session_init(&sess);
    if (is_admin)
        CHECK_RC(tsapi_core_login_admin(&sess));
    else
        CHECK_RC(tsapi_core_login_user(&sess));

    TEST_STEP("Store a secret");
    CHECK_RC(tsapi_http_post_json(&sess, "/secret/edit",
                                  "{\"strs\":{\"name\":\"" SECRET_NAME "\","
                                  "\"secret_value\":\"" SECRET_VALUE "\"}}",
                                  &resp));
    RING("/secret/edit answered %d", resp.status);

    if (!is_admin)
    {
        if (resp.status != 403)
            TEST_VERDICT("Regular user was allowed to write a secret");

        TEST_STEP("Check the listing is refused too");
        tsapi_http_resp_free(&resp);
        CHECK_RC(tsapi_http_get(&sess, "/secret/list", &resp));
        if (resp.status != 403)
            TEST_VERDICT("Regular user was allowed to list the secrets");

        TEST_SUCCESS;
    }

    if (resp.status != 200)
        TEST_VERDICT("Administrator cannot store a secret");
    if (!tsapi_json_bool(&resp, "succeeded", FALSE))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("Storing a secret reported a failure");
    }
    CHECK_RC(tsapi_json_u64(&resp, "id", &id));
    stored = TRUE;
    RING("Stored secret %" PRIu64, id);

    TEST_STEP("List the secrets");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&sess, "/secret/list", &resp));
    if (resp.status != 200)
        TEST_VERDICT("Administrator cannot list the secrets");
    if (!tsapi_http_body_has(&resp, SECRET_NAME))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("Stored secret is missing from the listing");
    }
    if (tsapi_http_body_has(&resp, SECRET_VALUE))
        TEST_VERDICT("Secret listing carries the stored value");

    TEST_STEP("Read the secret back and check the value is masked");
    tsapi_http_resp_free(&resp);
    snprintf(body, sizeof(body), "{\"id\":%" PRIu64 "}", id);
    CHECK_RC(tsapi_http_post_json(&sess, "/secret/get", body, &resp));
    if (resp.status != 200)
        TEST_VERDICT("Stored secret cannot be read back");

    if (tsapi_json_str(&resp, "name", value, sizeof(value)) != 0 ||
        strcmp(value, SECRET_NAME) != 0)
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("Secret came back under a different name");
    }

    if (tsapi_http_body_has(&resp, SECRET_VALUE))
    {
        TEST_VERDICT("Secret store returned the stored value to the caller");
    }

    if (tsapi_json_str(&resp, "secret_value", value, sizeof(value)) != 0 ||
        strcmp(value, "<hidden>") != 0)
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("Secret value did not come back masked");
    }

    TEST_STEP("Delete the secret");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_post_json(&sess, "/secret/del", body, &resp));
    if (resp.status != 200 || !tsapi_json_bool(&resp, "succeeded", FALSE))
        TEST_VERDICT("Stored secret cannot be deleted");
    stored = FALSE;

    TEST_STEP("Check the secret is gone from the listing");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&sess, "/secret/list", &resp));
    if (tsapi_http_body_has(&resp, SECRET_NAME))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("Deleted secret is still listed");
    }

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
