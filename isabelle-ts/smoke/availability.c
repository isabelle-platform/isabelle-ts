/** @file
 * @brief Smoke Group
 *
 * The server answers requests, and answers unknown paths with 404.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "smoke/availability"

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** What the iteration asks the server for. */
typedef enum smoke_probe {
    SMOKE_PROBE_IS_LOGGED_IN,   /**< Unauthenticated status endpoint */
    SMOKE_PROBE_UNKNOWN_PATH,   /**< A path no route matches */
} smoke_probe;

#define SMOKE_PROBE_LIST \
    { "is_logged_in", SMOKE_PROBE_IS_LOGGED_IN }, \
    { "unknown_path", SMOKE_PROBE_UNKNOWN_PATH }

int
main(int argc, char **argv)
{
    smoke_probe     probe;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    char            value[TSAPI_VALUE_LEN];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(probe, SMOKE_PROBE_LIST);

    tsapi_evo_analysis_hint("Availability check: the server answers its "
                            "status endpoint and reports unknown paths as "
                            "missing.");

    switch (probe)
    {
        case SMOKE_PROBE_IS_LOGGED_IN:
            TEST_STEP("Request the status endpoint without a session");
            CHECK_RC(tsapi_http_get(NULL, "/is_logged_in", &resp));

            if (resp.status != 200)
            {
                TEST_VERDICT("Status endpoint answered with an unexpected "
                             "HTTP status");
            }

            TEST_STEP("Check that the answer describes the site");
            if (tsapi_json_str(&resp, "site_name", value,
                               sizeof(value)) != 0 || value[0] == '\0')
            {
                TEST_VERDICT("Status endpoint returned no site name");
            }
            RING("Site name: %s", value);

            TEST_STEP("Check that no user is reported as logged in");
            if (tsapi_json_str(&resp, "username", value,
                               sizeof(value)) != 0)
            {
                TEST_VERDICT("Status endpoint returned no username field");
            }
            if (value[0] != '\0')
                TEST_VERDICT("Status endpoint reported a logged-in user");
            break;

        case SMOKE_PROBE_UNKNOWN_PATH:
            TEST_STEP("Request a path no route matches");
            CHECK_RC(tsapi_http_get(NULL, "/no/such/endpoint", &resp));

            if (resp.status != 404)
            {
                TEST_VERDICT("Unknown path answered with an unexpected HTTP "
                             "status");
            }
            break;

        default:
            TEST_FAIL("Unknown probe value: %d", probe);
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
