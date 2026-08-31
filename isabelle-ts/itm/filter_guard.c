/** @file
 * @brief Item Storage Group
 *
 * Which client-supplied filters and sort keys the listing accepts.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "itm/filter_guard"

#include <inttypes.h>
#include <stdint.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Number of items the test creates. */
#define ITM_FILTER_ITEMS 2

/** Filter or sort key the iteration sends. */
typedef enum itm_filter {
    ITM_FILTER_ALLOWED,             /**< Equality on an ordinary field */
    ITM_FILTER_REGEX,               /**< Pattern matching */
    ITM_FILTER_CREDENTIAL_FIELD,    /**< Equality on a credential field */
    ITM_FILTER_BAD_SORT_KEY,        /**< Sort key naming a credential field */
    ITM_FILTER_DEEP,                /**< Combinators nested past the limit */
} itm_filter;

#define ITM_FILTER_LIST \
    { "allowed",          ITM_FILTER_ALLOWED          }, \
    { "regex",            ITM_FILTER_REGEX            }, \
    { "credential_field", ITM_FILTER_CREDENTIAL_FIELD }, \
    { "bad_sort_key",     ITM_FILTER_BAD_SORT_KEY     }, \
    { "deep",             ITM_FILTER_DEEP             }

int
main(int argc, char **argv)
{
    itm_filter      filter;
    const char     *collection;
    const char     *filter_json = NULL;
    const char     *sort_key = NULL;
    te_bool         expect_accepted;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    te_string       query = TE_STRING_INIT;
    uint64_t        ids[ITM_FILTER_ITEMS];
    size_t          created = 0;
    size_t          i;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(filter, ITM_FILTER_LIST);

    collection = tsapi_core_collection();

    tsapi_evo_analysis_hint("Listing filter guard. Only equality and range "
                            "comparisons on ordinary fields are accepted; "
                            "anything that can evaluate a pattern or name a "
                            "credential field is refused outright.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Create two items that differ in one field");
    CHECK_RC(tsapi_core_item_add(&sess, collection,
                                 "{\"strs\":{\"name\":\"ts-filter-a\"}}",
                                 &ids[0]));
    created++;
    CHECK_RC(tsapi_core_item_add(&sess, collection,
                                 "{\"strs\":{\"name\":\"ts-filter-b\"}}",
                                 &ids[1]));
    created++;

    TEST_STEP("Build the filter of this iteration");
    switch (filter)
    {
        case ITM_FILTER_ALLOWED:
            filter_json = "{\"strs.name\":{\"$eq\":\"ts-filter-a\"}}";
            expect_accepted = TRUE;
            break;

        case ITM_FILTER_REGEX:
            filter_json = "{\"strs.name\":{\"$regex\":\"^ts-filter\"}}";
            expect_accepted = FALSE;
            break;

        case ITM_FILTER_CREDENTIAL_FIELD:
            filter_json = "{\"strs.password\":{\"$gte\":\"a\"}}";
            expect_accepted = FALSE;
            break;

        case ITM_FILTER_BAD_SORT_KEY:
            sort_key = "strs.otp";
            expect_accepted = FALSE;
            break;

        case ITM_FILTER_DEEP:
            filter_json = "{\"$and\":[{\"$and\":[{\"$and\":[{\"$and\":"
                          "[{\"$and\":[{\"strs.name\":\"ts-filter-a\"}]}]}]}"
                          "]}]}";
            expect_accepted = FALSE;
            break;

        default:
            TEST_FAIL("Unknown filter value: %d", filter);
    }

    if (filter_json != NULL)
    {
        CHECK_RC(tsapi_str_append(&query, "filter="));
        CHECK_RC(tsapi_url_encode(filter_json, &query));
        RING("Filter: %s", filter_json);
    }
    if (sort_key != NULL)
    {
        CHECK_RC(tsapi_str_append(&query, "sort_key="));
        CHECK_RC(tsapi_url_encode(sort_key, &query));
        RING("Sort key: %s", sort_key);
    }

    TEST_STEP("Issue the listing with that filter");
    CHECK_RC(tsapi_core_item_list(&sess, collection, query.ptr, &resp));
    RING("Listing answered %d", resp.status);

    TEST_STEP("Check whether the server accepted the query");
    if (expect_accepted)
    {
        uint64_t total = 0;

        if (resp.status != 200)
            TEST_VERDICT("A filter the UI builds was refused");

        if (tsapi_json_u64(&resp, "total_count", &total) != 0)
            TEST_VERDICT("Listing returned no total count");

        if (total != 1)
        {
            ERROR("Expected 1 item, got %" PRIu64, total);
            TEST_VERDICT("Accepted filter selected the wrong number of items");
        }

        if (!tsapi_http_body_has(&resp, "ts-filter-a"))
            TEST_VERDICT("Accepted filter selected the wrong item");
    }
    else
    {
        if (resp.status != 400)
        {
            RING("Response body: %s", resp.body.ptr);
            TEST_VERDICT("A filter that must be refused was not rejected "
                         "with 400");
        }
    }

    TEST_STEP("Delete the items");
    for (i = 0; i < created; i++)
        CHECK_RC(tsapi_core_item_del(&sess, collection, ids[i]));
    created = 0;

    TEST_SUCCESS;

cleanup:

    for (i = 0; i < created; i++)
        (void)tsapi_core_item_del(&sess, tsapi_core_collection(), ids[i]);

    te_string_free(&query);
    tsapi_http_resp_free(&resp);

    TEST_END;
}
