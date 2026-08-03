/** @file
 * @brief Fuzzing Group
 *
 * Every query parameter of the item endpoints, filled with everything that
 * breaks parsers.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "fuzz/query"

#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_fuzz.h"
#include "tsapi_http.h"

/** Query parameters the listing and write endpoints read. */
static const char *fuzz_params[] = {
    "collection", "id", "id_min", "id_max", "skip", "limit", "sort_key",
    "merge", "context", "filter", "id_list[]",
};

/** Endpoint the iteration sweeps. */
typedef enum fuzz_endpoint {
    FUZZ_ENDPOINT_LIST, /**< Reading */
    FUZZ_ENDPOINT_EDIT, /**< Writing */
    FUZZ_ENDPOINT_DEL,  /**< Removing */
} fuzz_endpoint;

#define FUZZ_ENDPOINT_LIST_ARG \
    { "list", FUZZ_ENDPOINT_LIST }, \
    { "edit", FUZZ_ENDPOINT_EDIT }, \
    { "del",  FUZZ_ENDPOINT_DEL  }

int
main(int argc, char **argv)
{
    fuzz_endpoint    endpoint;
    const char      *route;
    te_bool          is_write;
    tsapi_session    sess;
    tsapi_fuzz_stats stats;
    tsapi_http_field field = { "item", "{\"strs\":{\"name\":\"ts-fuzz\"}}" };
    unsigned int     param;
    unsigned int     value;
    unsigned int     extra;
    unsigned int     random_cases;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(endpoint, FUZZ_ENDPOINT_LIST_ARG);

    switch (endpoint)
    {
        case FUZZ_ENDPOINT_LIST:
            route = "/itm/list";
            is_write = FALSE;
            break;

        case FUZZ_ENDPOINT_EDIT:
            route = "/itm/edit";
            is_write = TRUE;
            break;

        case FUZZ_ENDPOINT_DEL:
            route = "/itm/del";
            is_write = TRUE;
            break;

        default:
            TEST_FAIL("Unknown endpoint value: %d", endpoint);
    }

    tsapi_evo_analysis_hint("Query sweep: every parameter these endpoints "
                            "read, filled with every shape that breaks a "
                            "parser. The bar is low on purpose - the server "
                            "may refuse anything it likes, but it has to "
                            "answer, and it has to keep running.");

    random_cases = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_FUZZ_CASES", "120"), NULL, 10);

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

    TEST_STEP("Sweep the corpus across every query parameter");
    tsapi_fuzz_begin(&stats);

    for (param = 0; param < TE_ARRAY_LEN(fuzz_params); param++)
    {
        for (value = 0; value < tsapi_fuzz_value_count(); value++)
        {
            tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
            te_string       path = TE_STRING_INIT;
            char            desc[TSAPI_FUZZ_CASE_LEN];
            te_errno        rc;

            /*
             * A well-formed collection is kept alongside the hostile
             * parameter so the request reaches the handler rather than
             * being turned away for naming nothing.
             */
            CHECK_RC(te_string_append(&path, "%s?collection=%s&%s=", route,
                                      tsapi_core_collection(),
                                      fuzz_params[param]));
            CHECK_RC(tsapi_url_encode(tsapi_fuzz_value(value), &path));

            snprintf(desc, sizeof(desc), "%s %s=%.128s", route,
                     fuzz_params[param], tsapi_fuzz_value(value));

            if (is_write)
                rc = tsapi_http_post_form(&sess, path.ptr, &field, 1, &resp);
            else
                rc = tsapi_http_get(&sess, path.ptr, &resp);

            tsapi_fuzz_judge(&stats, rc, &resp, FALSE, desc);

            te_string_free(&path);
            tsapi_http_resp_free(&resp);
        }

        if (!tsapi_fuzz_alive(&stats))
            break;
    }

    TEST_STEP("Sweep random parameter names and values");
    for (extra = 0; extra < random_cases; extra++)
    {
        tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
        te_string       path = TE_STRING_INIT;
        char            desc[TSAPI_FUZZ_CASE_LEN];
        te_errno        rc;

        CHECK_RC(te_string_append(&path, "%s?collection=%s&", route,
                                  tsapi_core_collection()));
        CHECK_RC(tsapi_fuzz_random(&path, (size_t)rand_range(1, 24)));
        CHECK_RC(te_string_append(&path, "="));
        CHECK_RC(tsapi_fuzz_random(&path, (size_t)rand_range(1, 64)));

        snprintf(desc, sizeof(desc), "%.400s", path.ptr);

        if (is_write)
            rc = tsapi_http_post_form(&sess, path.ptr, &field, 1, &resp);
        else
            rc = tsapi_http_get(&sess, path.ptr, &resp);

        tsapi_fuzz_judge(&stats, rc, &resp, FALSE, desc);

        te_string_free(&path);
        tsapi_http_resp_free(&resp);
    }

    TEST_STEP("Check the server survived the sweep");
    (void)tsapi_fuzz_alive(&stats);

    TEST_STEP("Report what the sweep found");
    /*
     * Known issue on the write endpoints: they parse the query string with
     * an unwrap, so any parameter the item model reads as a number - id
     * above all - takes the handler down when it is not one. The listing
     * endpoint checks the same parse and answers 400.
     */
    if (!tsapi_fuzz_report(&stats))
        TEST_STOP;

    TEST_SUCCESS;

cleanup:

    tsapi_http_timeout_set(0);

    /* The sweep can create items when a write happens to be well formed. */
    (void)tsapi_core_collection_wipe(&sess, tsapi_core_collection(), NULL);

    TEST_END;
}
