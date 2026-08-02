/** @file
 * @brief Smoke Group
 *
 * Only configured origins receive CORS headers.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "smoke/cors"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Which origin the request claims to come from. */
typedef enum smoke_origin {
    SMOKE_ORIGIN_ALLOWED,   /**< Origin derived from --pub-url */
    SMOKE_ORIGIN_EXTRA,     /**< Origin passed via --cors-origin */
    SMOKE_ORIGIN_DENIED,    /**< Origin that was never configured */
} smoke_origin;

#define SMOKE_ORIGIN_LIST \
    { "allowed", SMOKE_ORIGIN_ALLOWED }, \
    { "extra",   SMOKE_ORIGIN_EXTRA   }, \
    { "denied",  SMOKE_ORIGIN_DENIED  }

int
main(int argc, char **argv)
{
    smoke_origin     origin;
    const char      *origin_value;
    te_bool          expect_headers;
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field header;
    char             value[TSAPI_VALUE_LEN];
    te_errno         header_rc;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(origin, SMOKE_ORIGIN_LIST);

    tsapi_evo_analysis_hint("CORS check: the allowlist is built from "
                            "--pub-url plus every --cors-origin, and an "
                            "origin outside it gets no CORS headers at all.");

    TEST_STEP("Pick the origin for this iteration");
    switch (origin)
    {
        case SMOKE_ORIGIN_ALLOWED:
            origin_value = tsapi_core_env("TE_ISABELLE_ALLOWED_ORIGIN",
                                          "http://localhost:8080");
            expect_headers = TRUE;
            break;

        case SMOKE_ORIGIN_EXTRA:
            origin_value = tsapi_core_env("TE_ISABELLE_EXTRA_ORIGIN",
                                          "http://ts.isabelle.test");
            expect_headers = TRUE;
            break;

        case SMOKE_ORIGIN_DENIED:
            origin_value = tsapi_core_env("TE_ISABELLE_DENIED_ORIGIN",
                                          "http://evil.isabelle.test");
            expect_headers = FALSE;
            break;

        default:
            TEST_FAIL("Unknown origin value: %d", origin);
    }
    RING("Origin: %s, CORS headers expected: %s", origin_value,
         expect_headers ? "yes" : "no");

    TEST_STEP("Issue a request carrying that Origin header");
    header.name = "Origin";
    header.value = origin_value;
    CHECK_RC(tsapi_http_request(NULL, "GET", "/is_logged_in", &header, 1,
                                NULL, NULL, 0, &resp));

    if (resp.status != 200)
    {
        TEST_VERDICT("Request with an Origin header answered with an "
                     "unexpected HTTP status");
    }

    TEST_STEP("Check the Access-Control-Allow-Origin header");
    header_rc = tsapi_http_header(&resp, "Access-Control-Allow-Origin", value,
                                  sizeof(value));

    if (expect_headers)
    {
        if (header_rc != 0)
            TEST_VERDICT("Configured origin got no CORS headers");
        if (strcmp(value, origin_value) != 0)
        {
            ERROR("Expected %s, got %s", origin_value, value);
            TEST_VERDICT("CORS header names a different origin");
        }
    }
    else
    {
        if (header_rc == 0)
        {
            ERROR("Unexpected header value: %s", value);
            TEST_VERDICT("Unconfigured origin got CORS headers");
        }
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
