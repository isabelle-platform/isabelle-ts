/** @file
 * @brief Fuzzing Group
 *
 * Request bodies that no client would build on purpose.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "fuzz/body"

#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_fuzz.h"
#include "tsapi_http.h"

/** JSON bodies that are broken in a specific way. */
static const char *fuzz_json[] = {
    "",
    "{",
    "}",
    "[]",
    "null",
    "0",
    "\"string\"",
    "{\"id\":}",
    "{\"id\":\"not-a-number\"}",
    "{\"id\":-1}",
    "{\"id\":1e400}",
    "{\"id\":18446744073709551616}",
    "{\"id\":[1,2,3]}",
    "{\"id\":{\"$ne\":null}}",
    "{\"strs\":[]}",
    "{\"strs\":{\"name\":null}}",
    "{\"strs\":{\"name\":42}}",
    "{\"strs\":{\"name\":{\"nested\":\"deep\"}}}",
    "{\"bools\":{\"flag\":\"yes\"}}",
    "{\"u64s\":{\"n\":-1}}",
    "{\"u64s\":{\"n\":\"1\"}}",
    "{\"unknown_field\":1}",
    "{\"strs\":{\"\":\"\"}}",
    "{\"strs\":{\"a\":\"\\ud800\"}}",
    "{\"strs\":{\"a\":\"\\u0000\"}}",
    "{\"strs\":{\"a\":\"\\\"}}",
    "[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]]",
    "{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":1}}}}}}}}}",
};

/** Multipart bodies that break the framing in a specific way. */
static const char *fuzz_multipart[] = {
    "",
    "--wrong-boundary--\r\n",
    "------isabelletsboundary\r\n",
    "------isabelletsboundary\r\nContent-Disposition: form-data\r\n\r\nx\r\n",
    "------isabelletsboundary\r\n"
        "Content-Disposition: form-data; name=\"item\"\r\n\r\n",
    "------isabelletsboundary\r\n"
        "Content-Disposition: form-data; name=\"item\"\r\n\r\n{\r\n",
    "------isabelletsboundary\r\n"
        "Content-Disposition: form-data; name=\"\"\r\n\r\nx\r\n"
        "------isabelletsboundary--\r\n",
    "------isabelletsboundary\r\n"
        "Content-Disposition: form-data; name=\"item\"\r\n\r\nA\r\n"
        "------isabelletsboundary\r\n"
        "Content-Disposition: form-data; name=\"item\"\r\n\r\nB\r\n"
        "------isabelletsboundary--\r\n",
    "\r\n\r\n\r\n",
    "------isabelletsboundary\r\nContent-Disposition: form-data; "
        "name=\"item\"\r\nContent-Type: application/json\r\n\r\n"
        "{\"strs\":{\"name\":\"\x01\x02\x03\"}}\r\n"
        "------isabelletsboundary--\r\n",
};

/** Shape of the body the iteration sends. */
typedef enum fuzz_shape {
    FUZZ_SHAPE_JSON,        /**< JSON bodies to the secret endpoints */
    FUZZ_SHAPE_MULTIPART,   /**< Multipart bodies to the form endpoints */
    FUZZ_SHAPE_RANDOM,      /**< Random bytes to both */
} fuzz_shape;

#define FUZZ_SHAPE_LIST \
    { "json",      FUZZ_SHAPE_JSON      }, \
    { "multipart", FUZZ_SHAPE_MULTIPART }, \
    { "random",    FUZZ_SHAPE_RANDOM    }

int
main(int argc, char **argv)
{
    fuzz_shape       shape;
    tsapi_session    sess;
    tsapi_fuzz_stats stats;
    unsigned int     i;
    unsigned int     random_cases;
    char             edit_path[256];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(shape, FUZZ_SHAPE_LIST);

    tsapi_evo_analysis_hint("Body sweep: the endpoints decode JSON and "
                            "multipart from whatever the caller sends. Both "
                            "decoders are reached before any check the "
                            "handler makes, so both are the first thing a "
                            "caller can aim at.");

    random_cases = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_FUZZ_CASES", "120"), NULL, 10);

    snprintf(edit_path, sizeof(edit_path),
             "/itm/edit?collection=%s&merge=false", tsapi_core_collection());

    /*
     * Wide enough to outlast the deadline the server puts on reading a body
     * it cannot finish, so a refusal that takes its time still counts as an
     * answer, and narrow enough that a case which truly goes unanswered does
     * not cost the full default.
     */
    tsapi_http_timeout_set((unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_FUZZ_TIMEOUT", "40"), NULL, 10));

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    tsapi_fuzz_begin(&stats);

    if (shape == FUZZ_SHAPE_JSON)
    {
        TEST_STEP("Send broken JSON to the endpoints that decode it");
        for (i = 0; i < TE_ARRAY_LEN(fuzz_json); i++)
        {
            static const char *routes[] = {
                "/secret/edit", "/secret/get", "/secret/del",
            };
            unsigned int r;

            for (r = 0; r < TE_ARRAY_LEN(routes); r++)
            {
                tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
                char            desc[TSAPI_FUZZ_CASE_LEN];
                te_errno        rc;

                snprintf(desc, sizeof(desc), "%s <- %.200s", routes[r],
                         fuzz_json[i]);
                rc = tsapi_http_post_json(&sess, routes[r], fuzz_json[i],
                                          &resp);
                tsapi_fuzz_judge(&stats, rc, &resp, FALSE, desc);
                tsapi_http_resp_free(&resp);
            }

            if (!tsapi_fuzz_alive(&stats))
                break;
        }
    }
    else if (shape == FUZZ_SHAPE_MULTIPART)
    {
        TEST_STEP("Send broken multipart to the endpoints that decode it");
        for (i = 0; i < TE_ARRAY_LEN(fuzz_multipart); i++)
        {
            static const char *routes[] = { "/login", "/gen_otp", "/register" };
            unsigned int       r;

            for (r = 0; r < TE_ARRAY_LEN(routes); r++)
            {
                tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
                char            desc[TSAPI_FUZZ_CASE_LEN];
                te_errno        rc;

                snprintf(desc, sizeof(desc), "%s <- %.200s", routes[r],
                         fuzz_multipart[i]);
                rc = tsapi_http_request(&sess, "POST", routes[r], NULL, 0,
                                        "multipart/form-data; "
                                        "boundary=----isabelletsboundary",
                                        fuzz_multipart[i],
                                        strlen(fuzz_multipart[i]), &resp);
                tsapi_fuzz_judge(&stats, rc, &resp, FALSE, desc);
                tsapi_http_resp_free(&resp);
            }

            /* The same bodies against a write endpoint. */
            {
                tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
                char            desc[TSAPI_FUZZ_CASE_LEN];
                te_errno        rc;

                snprintf(desc, sizeof(desc), "%s <- %.200s", edit_path,
                         fuzz_multipart[i]);
                rc = tsapi_http_request(&sess, "POST", edit_path, NULL, 0,
                                        "multipart/form-data; "
                                        "boundary=----isabelletsboundary",
                                        fuzz_multipart[i],
                                        strlen(fuzz_multipart[i]), &resp);
                tsapi_fuzz_judge(&stats, rc, &resp, FALSE, desc);
                tsapi_http_resp_free(&resp);
            }

            if (!tsapi_fuzz_alive(&stats))
                break;
        }
    }
    else
    {
        TEST_STEP("Send random bytes as both shapes");
        for (i = 0; i < random_cases; i++)
        {
            tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
            te_string       body = TE_STRING_INIT;
            char            desc[TSAPI_FUZZ_CASE_LEN];
            te_errno        rc;
            te_bool         as_json = (rand_range(0, 1) == 0);

            CHECK_RC(tsapi_fuzz_random(&body, (size_t)rand_range(1, 512)));
            snprintf(desc, sizeof(desc), "%s <- %.200s",
                     as_json ? "/secret/edit" : edit_path, body.ptr);

            if (as_json)
            {
                rc = tsapi_http_post_json(&sess, "/secret/edit", body.ptr,
                                          &resp);
            }
            else
            {
                rc = tsapi_http_request(&sess, "POST", edit_path, NULL, 0,
                                        "multipart/form-data; "
                                        "boundary=----isabelletsboundary",
                                        body.ptr, body.len, &resp);
            }

            tsapi_fuzz_judge(&stats, rc, &resp, FALSE, desc);

            te_string_free(&body);
            tsapi_http_resp_free(&resp);

            if ((i % 32) == 31 && !tsapi_fuzz_alive(&stats))
                break;
        }
    }

    TEST_STEP("Check the server survived the sweep");
    (void)tsapi_fuzz_alive(&stats);

    TEST_STEP("Report what the sweep found");
    if (!tsapi_fuzz_report(&stats))
        TEST_STOP;

    TEST_SUCCESS;

cleanup:

    tsapi_http_timeout_set(0);

    (void)tsapi_core_collection_wipe(&sess, tsapi_core_collection(), NULL);

    TEST_END;
}
