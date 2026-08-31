/** @file
 * @brief Item Storage Group
 *
 * Listing queries at their boundaries.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "itm/list_edges"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Number of items the test creates. */
#define ITM_EDGE_ITEMS 4

/** Query the iteration issues. */
typedef enum itm_edge {
    ITM_EDGE_LIMIT_ZERO,    /**< A page of no items */
    ITM_EDGE_SKIP_PAST_END, /**< A page past the last item */
    ITM_EDGE_NO_MATCH,      /**< A filter nothing satisfies */
    ITM_EDGE_OR_FILTER,     /**< Two alternatives, both present */
} itm_edge;

#define ITM_EDGE_LIST \
    { "limit_zero",    ITM_EDGE_LIMIT_ZERO    }, \
    { "skip_past_end", ITM_EDGE_SKIP_PAST_END }, \
    { "no_match",      ITM_EDGE_NO_MATCH      }, \
    { "or_filter",     ITM_EDGE_OR_FILTER     }

int
main(int argc, char **argv)
{
    itm_edge        mode;
    const char     *collection;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    te_string       query = TE_STRING_INIT;
    uint64_t        ids[ITM_EDGE_ITEMS];
    uint64_t        listed[ITM_EDGE_ITEMS * 2];
    uint64_t        total = 0;
    size_t          created = 0;
    size_t          num = 0;
    size_t          expect_items;
    uint64_t        expect_total;
    size_t          i;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(mode, ITM_EDGE_LIST);

    collection = tsapi_core_collection();

    tsapi_evo_analysis_hint("Listing boundaries: an empty page, a page past "
                            "the end and a filter that matches nothing are "
                            "all things a paginating client produces on its "
                            "own, without anybody meaning to.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Start the collection from empty and fill it");
    CHECK_RC(tsapi_core_collection_wipe(&sess, collection, NULL));
    for (i = 0; i < ITM_EDGE_ITEMS; i++)
    {
        char item[128];

        snprintf(item, sizeof(item), "{\"strs\":{\"name\":\"ts-edge-%zu\"}}",
                 i);
        CHECK_RC(tsapi_core_item_add(&sess, collection, item, &ids[i]));
        created++;
    }

    TEST_STEP("Build the query for this iteration");
    switch (mode)
    {
        case ITM_EDGE_LIMIT_ZERO:
            /*
             * Known issue. A page of zero items is what a client asks for
             * when it only wants the count - the first request of a
             * paginated view often looks exactly like this. The limit is
             * handed to the database as it stands, where zero means "no
             * limit", so the caller gets the entire collection instead.
             */
            CHECK_RC(tsapi_str_append(&query, "sort_key=id&limit=0"));
            expect_items = 0;
            expect_total = ITM_EDGE_ITEMS;
            break;

        case ITM_EDGE_SKIP_PAST_END:
            CHECK_RC(tsapi_str_append(&query, "sort_key=id&skip=100"));
            expect_items = 0;
            expect_total = ITM_EDGE_ITEMS;
            break;

        case ITM_EDGE_NO_MATCH:
            CHECK_RC(tsapi_str_append(&query, "filter="));
            CHECK_RC(tsapi_url_encode(
                "{\"strs.name\":{\"$eq\":\"nothing-here\"}}", &query));
            expect_items = 0;
            expect_total = 0;
            break;

        case ITM_EDGE_OR_FILTER:
            CHECK_RC(tsapi_str_append(&query, "filter="));
            CHECK_RC(tsapi_url_encode(
                "{\"$or\":[{\"strs.name\":{\"$eq\":\"ts-edge-0\"}},"
                "{\"strs.name\":{\"$eq\":\"ts-edge-2\"}}]}", &query));
            expect_items = 2;
            expect_total = 2;
            break;

        default:
            TEST_FAIL("Unknown mode value: %d", mode);
    }
    RING("Query: %s", query.ptr);

    TEST_STEP("Issue the listing");
    CHECK_RC(tsapi_core_item_list(&sess, collection, query.ptr, &resp));
    if (resp.status != 200)
    {
        ERROR("/itm/list answered %d", resp.status);
        TEST_VERDICT("A boundary listing query was refused");
    }

    CHECK_RC(tsapi_core_list_ids(&resp, listed, TE_ARRAY_LEN(listed), &num));
    if (tsapi_json_u64(&resp, "total_count", &total) != 0)
        TEST_VERDICT("Listing returned no total count");

    RING("Returned %zu items, total count %" PRIu64, num, total);

    TEST_STEP("Check the size of the page");
    if (num != expect_items)
    {
        ERROR("Expected %zu items, got %zu", expect_items, num);
        if (mode == ITM_EDGE_LIMIT_ZERO)
        {
            TEST_VERDICT("A page limited to zero items came back holding the "
                         "whole collection");
        }
        TEST_VERDICT("A boundary listing query returned the wrong number of "
                     "items");
    }

    TEST_STEP("Check the count still describes the whole query");
    if (total != expect_total)
    {
        ERROR("Expected total %" PRIu64 ", got %" PRIu64, expect_total,
              total);
        TEST_VERDICT("A boundary listing query reported a wrong total count");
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
