/** @file
 * @brief Smoke Group
 *
 * The guard on how large a request body may be.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "smoke/payload_limit"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** How far past the limit the oversized bodies go. */
#define PAYLOAD_OVERSHOOT 65536

/** Which body the iteration sends. */
typedef enum smoke_payload {
    SMOKE_PAYLOAD_UNDER,        /**< A body comfortably inside the limit */
    SMOKE_PAYLOAD_JSON_OVER,    /**< A JSON body past the limit */
    SMOKE_PAYLOAD_FORM_OVER,    /**< A multipart body past the limit */
} smoke_payload;

#define SMOKE_PAYLOAD_LIST \
    { "under",     SMOKE_PAYLOAD_UNDER     }, \
    { "json_over", SMOKE_PAYLOAD_JSON_OVER }, \
    { "form_over", SMOKE_PAYLOAD_FORM_OVER }

int
main(int argc, char **argv)
{
    smoke_payload    body;
    size_t           limit;
    size_t           filler_len;
    char            *filler = NULL;
    tsapi_session    sess;
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field field;
    te_string        json = TE_STRING_INIT;
    char             path[256];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(body, SMOKE_PAYLOAD_LIST);

    limit = (size_t)strtoull(tsapi_core_env("TE_ISABELLE_MAX_PAYLOAD",
                                            "4194304"), NULL, 10);
    RING("Configured payload limit: %zu bytes", limit);

    tsapi_evo_analysis_hint("Payload limit: the server takes a maximum body "
                            "size on the command line, and a limit that is "
                            "not applied on every path that reads a body is "
                            "a way to make the server hold as much memory as "
                            "the caller cares to send.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Build the body for this iteration");
    filler_len = (body == SMOKE_PAYLOAD_UNDER) ? 4096
                                               : limit + PAYLOAD_OVERSHOOT;
    filler = TE_ALLOC(filler_len + 1);
    memset(filler, 'x', filler_len);
    filler[filler_len] = '\0';
    RING("Body filler: %zu bytes", filler_len);

    switch (body)
    {
        case SMOKE_PAYLOAD_UNDER:
        case SMOKE_PAYLOAD_FORM_OVER:
            TEST_STEP("Send it as a multipart item");
            snprintf(path, sizeof(path),
                     "/itm/edit?collection=%s&merge=false",
                     tsapi_core_collection());
            CHECK_RC(tsapi_str_append(&json,
                                      "{\"strs\":{\"name\":\"ts-payload\","
                                      "\"blob\":\"%s\"}}", filler));
            field.name = "item";
            field.value = json.ptr;
            CHECK_RC(tsapi_http_post_form(&sess, path, &field, 1, &resp));
            break;

        case SMOKE_PAYLOAD_JSON_OVER:
            TEST_STEP("Send it as a JSON body");
            CHECK_RC(tsapi_str_append(&json,
                                      "{\"strs\":{\"name\":\"ts-payload\","
                                      "\"blob\":\"%s\"}}", filler));
            CHECK_RC(tsapi_http_post_json(&sess, "/secret/edit", json.ptr,
                                          &resp));
            break;

        default:
            TEST_FAIL("Unknown body value: %d", body);
    }
    RING("Answered %d", resp.status);

    if (body == SMOKE_PAYLOAD_UNDER)
    {
        uint64_t id = UINT64_MAX;

        TEST_STEP("Check a body inside the limit is accepted");
        if (resp.status != 200)
            TEST_VERDICT("A request inside the payload limit was refused");

        if (tsapi_json_u64(&resp, "id", &id) == 0)
            (void)tsapi_core_item_del(&sess, tsapi_core_collection(), id);

        TEST_SUCCESS;
    }

    if (resp.status == 200)
    {
        uint64_t id = UINT64_MAX;

        /* Take the stored item back out before reporting the finding. */
        if (tsapi_json_u64(&resp, "id", &id) == 0)
            (void)tsapi_core_item_del(&sess, tsapi_core_collection(), id);
    }

    TEST_STEP("Check the oversized body was refused");
    /*
     * Known issue for the multipart path. The limit is carried by the
     * payload configuration, which the JSON extractor consults and the
     * multipart reader does not - and multipart is the shape the endpoints
     * that accept uploads use, so the limit does not cover the requests it
     * exists for.
     */
    if (resp.status != 413)
    {
        TEST_VERDICT("A request past the configured payload limit was not "
                     "refused");
    }

    TEST_STEP("Check the server is still answering");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(NULL, "/is_logged_in", &resp));
    if (resp.status != 200)
        TEST_VERDICT("The server stopped answering after an oversized body");

    TEST_SUCCESS;

cleanup:

    free(filler);
    te_string_free(&json);
    tsapi_http_resp_free(&resp);

    TEST_END;
}
