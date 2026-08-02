/** @file
 * @brief Smoke Group
 *
 * Protected endpoints reject a caller without a session.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "smoke/unauthorized"

#include <stdio.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Endpoint the iteration calls without a session. */
typedef enum smoke_endpoint {
    SMOKE_ENDPOINT_ITM_LIST,        /**< GET /itm/list */
    SMOKE_ENDPOINT_ITM_EDIT,        /**< POST /itm/edit */
    SMOKE_ENDPOINT_ITM_DEL,         /**< POST /itm/del */
    SMOKE_ENDPOINT_SETTING_LIST,    /**< GET /setting/list */
    SMOKE_ENDPOINT_SETTING_EDIT,    /**< POST /setting/edit */
    SMOKE_ENDPOINT_SECRET_LIST,     /**< GET /secret/list */
} smoke_endpoint;

#define SMOKE_ENDPOINT_LIST \
    { "itm_list",     SMOKE_ENDPOINT_ITM_LIST     }, \
    { "itm_edit",     SMOKE_ENDPOINT_ITM_EDIT     }, \
    { "itm_del",      SMOKE_ENDPOINT_ITM_DEL      }, \
    { "setting_list", SMOKE_ENDPOINT_SETTING_LIST }, \
    { "setting_edit", SMOKE_ENDPOINT_SETTING_EDIT }, \
    { "secret_list",  SMOKE_ENDPOINT_SECRET_LIST  }

int
main(int argc, char **argv)
{
    smoke_endpoint   endpoint;
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field field = { "item", "{\"strs\":{\"name\":\"anonymous\"}}" };
    char             path[256];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(endpoint, SMOKE_ENDPOINT_LIST);

    tsapi_evo_analysis_hint("Unauthenticated access check: every protected "
                            "endpoint must answer 401 before it looks at "
                            "anything the caller sent.");

    TEST_STEP("Issue the request without any cookie");
    switch (endpoint)
    {
        case SMOKE_ENDPOINT_ITM_LIST:
            snprintf(path, sizeof(path), "/itm/list?collection=%s",
                     tsapi_core_collection());
            CHECK_RC(tsapi_http_get(NULL, path, &resp));
            break;

        case SMOKE_ENDPOINT_ITM_EDIT:
            snprintf(path, sizeof(path),
                     "/itm/edit?collection=%s&merge=false",
                     tsapi_core_collection());
            CHECK_RC(tsapi_http_post_form(NULL, path, &field, 1, &resp));
            break;

        case SMOKE_ENDPOINT_ITM_DEL:
            snprintf(path, sizeof(path),
                     "/itm/del?collection=%s&merge=false&id=1",
                     tsapi_core_collection());
            CHECK_RC(tsapi_http_post_form(NULL, path, NULL, 0, &resp));
            break;

        case SMOKE_ENDPOINT_SETTING_LIST:
            CHECK_RC(tsapi_http_get(NULL, "/setting/list", &resp));
            break;

        case SMOKE_ENDPOINT_SETTING_EDIT:
            CHECK_RC(tsapi_http_post_form(NULL, "/setting/edit", &field, 1,
                                          &resp));
            break;

        case SMOKE_ENDPOINT_SECRET_LIST:
            CHECK_RC(tsapi_http_get(NULL, "/secret/list", &resp));
            break;

        default:
            TEST_FAIL("Unknown endpoint value: %d", endpoint);
    }

    TEST_STEP("Check that the server refused the anonymous caller");
    RING("Endpoint answered %d", resp.status);
    if (resp.status != 401)
        TEST_VERDICT("Protected endpoint did not answer 401 without a session");

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
