/** @file
 * @brief Smoke Group
 *
 * The CORS preflight a browser sends before a cross-origin write.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "smoke/preflight"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Which origin the preflight claims to come from. */
typedef enum smoke_preflight {
    SMOKE_PREFLIGHT_ALLOWED,    /**< A configured origin */
    SMOKE_PREFLIGHT_DENIED,     /**< An origin that was never configured */
} smoke_preflight;

#define SMOKE_PREFLIGHT_LIST \
    { "allowed", SMOKE_PREFLIGHT_ALLOWED }, \
    { "denied",  SMOKE_PREFLIGHT_DENIED  }

int
main(int argc, char **argv)
{
    smoke_preflight  origin;
    const char      *origin_value;
    te_bool          expect_allowed;
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field headers[3];
    char             value[TSAPI_VALUE_LEN];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(origin, SMOKE_PREFLIGHT_LIST);

    tsapi_evo_analysis_hint("Preflight: a cross-origin POST carrying JSON is "
                            "preceded by an OPTIONS request, and what that "
                            "request is told decides whether the write ever "
                            "happens. The plain request checked elsewhere "
                            "does not exercise this path.");

    TEST_STEP("Pick the origin for this iteration");
    switch (origin)
    {
        case SMOKE_PREFLIGHT_ALLOWED:
            origin_value = tsapi_core_env("TE_ISABELLE_ALLOWED_ORIGIN",
                                          "http://localhost:8080");
            expect_allowed = TRUE;
            break;

        case SMOKE_PREFLIGHT_DENIED:
            origin_value = tsapi_core_env("TE_ISABELLE_DENIED_ORIGIN",
                                          "http://evil.isabelle.test");
            expect_allowed = FALSE;
            break;

        default:
            TEST_FAIL("Unknown origin value: %d", origin);
    }
    RING("Origin: %s, preflight expected to be honoured: %s", origin_value,
         expect_allowed ? "yes" : "no");

    TEST_STEP("Send the preflight for a cross-origin write");
    headers[0].name = "Origin";
    headers[0].value = origin_value;
    headers[1].name = "Access-Control-Request-Method";
    headers[1].value = "POST";
    headers[2].name = "Access-Control-Request-Headers";
    headers[2].value = "content-type";
    CHECK_RC(tsapi_http_request(NULL, "OPTIONS", "/itm/edit", headers,
                                TE_ARRAY_LEN(headers), NULL, NULL, 0,
                                &resp));
    RING("Preflight answered %d", resp.status);

    if (!expect_allowed)
    {
        TEST_STEP("Check the preflight of an unconfigured origin is refused");
        if (resp.status == 200)
            TEST_VERDICT("Preflight from an unconfigured origin succeeded");

        if (tsapi_http_header(&resp, "Access-Control-Allow-Origin", value,
                              sizeof(value)) == 0)
        {
            ERROR("Unexpected header value: %s", value);
            TEST_VERDICT("Refused preflight still carried CORS headers");
        }

        TEST_SUCCESS;
    }

    TEST_STEP("Check the preflight of a configured origin is honoured");
    if (resp.status != 200)
        TEST_VERDICT("Preflight from a configured origin was refused");

    if (tsapi_http_header(&resp, "Access-Control-Allow-Origin", value,
                          sizeof(value)) != 0 ||
        strcmp(value, origin_value) != 0)
    {
        TEST_VERDICT("Preflight answer did not name the requesting origin");
    }

    TEST_STEP("Check the write method the browser asked about is allowed");
    if (tsapi_http_header(&resp, "Access-Control-Allow-Methods", value,
                          sizeof(value)) != 0 ||
        strstr(value, "POST") == NULL)
    {
        ERROR("Allowed methods: %s", value);
        TEST_VERDICT("Preflight answer did not allow the requested method");
    }

    TEST_STEP("Check the request may carry the session cookie");
    /*
     * Without this the browser sends the write without the session, and the
     * server answers 401 to a caller that is in fact logged in.
     */
    if (tsapi_http_header(&resp, "Access-Control-Allow-Credentials", value,
                          sizeof(value)) != 0 ||
        strcmp(value, "true") != 0)
    {
        TEST_VERDICT("Preflight answer did not allow credentials");
    }

    TEST_STEP("Check the header the write needs is allowed");
    if (tsapi_http_header(&resp, "Access-Control-Allow-Headers", value,
                          sizeof(value)) != 0 ||
        strstr(value, "content-type") == NULL)
    {
        ERROR("Allowed headers: %s", value);
        TEST_VERDICT("Preflight answer did not allow the requested header");
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
