/** @file
 * @brief Smoke Group
 *
 * What the routes do with a method they were not registered for.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "smoke/methods"

#include <stdio.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Method and route the iteration combines. */
typedef enum smoke_method {
    SMOKE_METHOD_GET_ON_POST,   /**< GET on a route registered for POST */
    SMOKE_METHOD_POST_ON_GET,   /**< POST on a route registered for GET */
    SMOKE_METHOD_HEAD_ON_GET,   /**< HEAD on a route registered for GET */
    SMOKE_METHOD_DELETE,        /**< A method no route uses at all */
} smoke_method;

#define SMOKE_METHOD_LIST \
    { "get_on_post",  SMOKE_METHOD_GET_ON_POST }, \
    { "post_on_get",  SMOKE_METHOD_POST_ON_GET }, \
    { "head_on_get",  SMOKE_METHOD_HEAD_ON_GET }, \
    { "delete",       SMOKE_METHOD_DELETE      }

int
main(int argc, char **argv)
{
    smoke_method    probe;
    const char     *method;
    const char     *path;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(probe, SMOKE_METHOD_LIST);

    tsapi_evo_analysis_hint("Method handling: routes are registered for one "
                            "method each, so anything else falls through to "
                            "the router's default. What that default is "
                            "decides what a proxy, a crawler or a client "
                            "issuing HEAD is told.");

    TEST_STEP("Pick the method and the route");
    switch (probe)
    {
        case SMOKE_METHOD_GET_ON_POST:
            method = "GET";
            path = "/login";
            break;

        case SMOKE_METHOD_POST_ON_GET:
            method = "POST";
            path = "/is_logged_in";
            break;

        case SMOKE_METHOD_HEAD_ON_GET:
            method = "HEAD";
            path = "/is_logged_in";
            break;

        case SMOKE_METHOD_DELETE:
            method = "DELETE";
            path = "/is_logged_in";
            break;

        default:
            TEST_FAIL("Unknown probe value: %d", probe);
    }
    RING("%s %s", method, path);

    TEST_STEP("Issue the request");
    CHECK_RC(tsapi_http_request(NULL, method, path, NULL, 0, NULL, NULL, 0,
                               &resp));
    RING("Answered %d", resp.status);

    TEST_STEP("Check the route did not act on the request");
    /*
     * A route that answers a method it was not registered for would be
     * acting on a request nobody meant to make; the router answering "no
     * such thing" instead is the safe outcome, even though a method-aware
     * answer would be the more informative one.
     */
    if (resp.status == 200)
        TEST_VERDICT("A route answered a method it is not registered for");

    if (resp.status != 404 && resp.status != 405)
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("An unregistered method produced neither 404 nor 405");
    }

    TEST_STEP("Check the server is unharmed");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(NULL, "/is_logged_in", &resp));
    if (resp.status != 200)
        TEST_VERDICT("The server stopped answering after an unregistered "
                     "method");

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
