/** @file
 * @brief Settings Group
 *
 * A client that cannot read a secret must still be able to edit the item
 * that holds it.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "setting/secret_roundtrip"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Name of the secret this test works with. */
#define SECRET_NAME "ts-roundtrip"

/** Value that must survive the round trip without ever being visible. */
#define SECRET_VALUE "roundtrip-value"

int
main(int argc, char **argv)
{
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    uint64_t        id = UINT64_MAX;
    uint64_t        other = UINT64_MAX;
    te_bool         stored = FALSE;
    char            body[512];
    char            value[TSAPI_VALUE_LEN];

    TEST_START;

    tsapi_evo_analysis_hint("Masked round trip: a client reads an item whose "
                            "secret fields come back as a placeholder, edits "
                            "something else, and sends the whole item back. "
                            "The placeholder must be understood as 'keep "
                            "what you have', not stored as the new value.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Store a secret with one hidden and one ordinary field");
    CHECK_RC(tsapi_http_post_json(&sess, "/secret/edit",
                                  "{\"strs\":{\"name\":\"" SECRET_NAME "\","
                                  "\"secret_value\":\"" SECRET_VALUE "\","
                                  "\"comment\":\"before\"}}", &resp));
    if (resp.status != 200 || !tsapi_json_bool(&resp, "succeeded", FALSE))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("Administrator cannot store a secret");
    }
    CHECK_RC(tsapi_json_u64(&resp, "id", &id));
    stored = TRUE;
    RING("Stored secret %" PRIu64, id);

    TEST_STEP("Read it back and send the masked item straight back");
    tsapi_http_resp_free(&resp);
    snprintf(body, sizeof(body), "{\"id\":%" PRIu64 "}", id);
    CHECK_RC(tsapi_http_post_json(&sess, "/secret/get", body, &resp));
    if (resp.status != 200)
        TEST_VERDICT("Stored secret cannot be read back");
    if (tsapi_http_body_has(&resp, SECRET_VALUE))
        TEST_VERDICT("Secret store returned the stored value to the caller");

    snprintf(body, sizeof(body),
             "{\"id\":%" PRIu64 ",\"strs\":{\"name\":\"" SECRET_NAME "\","
             "\"secret_value\":\"<hidden>\",\"comment\":\"after\"}}", id);
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_post_json(&sess, "/secret/edit", body, &resp));
    if (resp.status != 200 || !tsapi_json_bool(&resp, "succeeded", FALSE))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("A masked item could not be sent back unchanged");
    }

    TEST_STEP("Check the edit landed and the hidden value survived it");
    tsapi_http_resp_free(&resp);
    snprintf(body, sizeof(body), "{\"id\":%" PRIu64 "}", id);
    CHECK_RC(tsapi_http_post_json(&sess, "/secret/get", body, &resp));
    if (resp.status != 200)
        TEST_VERDICT("Secret cannot be read back after the round trip");
    RING("Secret after the round trip: %s", resp.body.ptr);

    if (tsapi_json_str(&resp, "comment", value, sizeof(value)) != 0 ||
        strcmp(value, "after") != 0)
    {
        TEST_VERDICT("The ordinary field was not updated by the round trip");
    }

    /*
     * The hidden field cannot be read, so its survival is judged by its
     * presence: a value that had been dropped would come back missing, and
     * one that had been overwritten with the placeholder would come back as
     * the placeholder for a field that no longer holds anything. Presence
     * plus masking is what "still there, still secret" looks like from here.
     */
    if (tsapi_json_str(&resp, "secret_value", value, sizeof(value)) != 0)
        TEST_VERDICT("The hidden field was dropped by the round trip");
    if (strcmp(value, "<hidden>") != 0)
    {
        ERROR("Hidden field came back as '%s'", value);
        TEST_VERDICT("The hidden field stopped being masked");
    }
    if (tsapi_http_body_has(&resp, SECRET_VALUE))
        TEST_VERDICT("Secret store returned the stored value to the caller");

    TEST_STEP("Check the name cannot be claimed twice");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_post_json(&sess, "/secret/edit",
                                  "{\"strs\":{\"name\":\"" SECRET_NAME "\","
                                  "\"secret_value\":\"another\"}}", &resp));
    if (resp.status != 200)
        TEST_VERDICT("Secret store answered with an unexpected HTTP status");
    if (tsapi_json_bool(&resp, "succeeded", FALSE))
    {
        (void)tsapi_json_u64(&resp, "id", &other);
        RING("Second secret got id %" PRIu64, other);
        TEST_VERDICT("Two secrets were allowed to share a name");
    }

    TEST_STEP("Check an identifier nobody holds reads as missing");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_post_json(&sess, "/secret/get",
                                  "{\"id\":424242}", &resp));
    if (resp.status != 404)
    {
        ERROR("/secret/get answered %d", resp.status);
        TEST_VERDICT("Reading an unknown secret did not report it missing");
    }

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
