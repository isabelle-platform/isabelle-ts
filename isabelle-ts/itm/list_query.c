/** @file
 * @brief Item Storage Group
 *
 * Pagination and identifier ranges of the listing endpoint.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "itm/list_query"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Number of items the test creates. */
#define ITM_LIST_ITEMS  5

/** Query the iteration issues. */
typedef enum itm_list_mode {
    ITM_LIST_ALL,       /**< No pagination at all */
    ITM_LIST_LIMIT,     /**< First page only */
    ITM_LIST_SKIP,      /**< Everything after the first three items */
    ITM_LIST_ID_RANGE,  /**< A range of identifiers */
} itm_list_mode;

#define ITM_LIST_MODE_LIST \
    { "all",      ITM_LIST_ALL      }, \
    { "limit",    ITM_LIST_LIMIT    }, \
    { "skip",     ITM_LIST_SKIP     }, \
    { "id_range", ITM_LIST_ID_RANGE }

int
main(int argc, char **argv)
{
    itm_list_mode   mode;
    const char     *collection;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    uint64_t        ids[ITM_LIST_ITEMS];
    uint64_t        listed[ITM_LIST_ITEMS * 4];
    size_t          created = 0;
    size_t          num = 0;
    size_t          expected_items;
    uint64_t        expected_total = ITM_LIST_ITEMS;
    char            query[256];
    size_t          i;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(mode, ITM_LIST_MODE_LIST);

    collection = tsapi_core_collection();

    tsapi_evo_analysis_hint("Listing check. The total count describes the "
                            "whole query while the map carries only the "
                            "requested page.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Create the items the queries will page through");
    for (i = 0; i < ITM_LIST_ITEMS; i++)
    {
        char body[128];

        snprintf(body, sizeof(body),
                 "{\"strs\":{\"name\":\"ts-list-%zu\"}}", i);
        CHECK_RC(tsapi_core_item_add(&sess, collection, body, &ids[i]));
        created++;
    }
    RING("Created items %" PRIu64 " .. %" PRIu64, ids[0],
         ids[ITM_LIST_ITEMS - 1]);

    TEST_STEP("Build the query of this iteration");
    switch (mode)
    {
        case ITM_LIST_ALL:
            /*
             * Sorting by id is what makes this "everything": a listing that
             * names neither an id, nor a range, nor a sort key, nor a filter
             * matches nothing at all.
             */
            snprintf(query, sizeof(query), "sort_key=id");
            expected_items = ITM_LIST_ITEMS;
            break;

        case ITM_LIST_LIMIT:
            snprintf(query, sizeof(query), "sort_key=id&limit=2");
            expected_items = 2;
            break;

        case ITM_LIST_SKIP:
            snprintf(query, sizeof(query), "sort_key=id&skip=3&limit=10");
            expected_items = ITM_LIST_ITEMS - 3;
            break;

        case ITM_LIST_ID_RANGE:
            snprintf(query, sizeof(query),
                     "id_min=%" PRIu64 "&id_max=%" PRIu64, ids[1], ids[3]);
            expected_items = 3;
            /* The range narrows the query itself, so the total shrinks too. */
            expected_total = 3;
            break;

        default:
            TEST_FAIL("Unknown mode value: %d", mode);
    }
    RING("Query: '%s'", query);

    TEST_STEP("Issue the listing");
    CHECK_RC(tsapi_core_item_list(&sess, collection, query, &resp));
    if (resp.status != 200)
    {
        ERROR("/itm/list answered %d", resp.status);
        TEST_VERDICT("Listing query was refused");
    }

    TEST_STEP("Check the size of the returned page");
    CHECK_RC(tsapi_core_list_ids(&resp, listed, TE_ARRAY_LEN(listed), &num));
    RING("Listing returned %zu items", num);
    if (num != expected_items)
    {
        ERROR("Expected %zu items, got %zu", expected_items, num);
        TEST_VERDICT("Listing returned a page of the wrong size");
    }

    TEST_STEP("Check the reported total count");
    {
        uint64_t total = 0;

        if (tsapi_json_u64(&resp, "total_count", &total) != 0)
            TEST_VERDICT("Listing returned no total count");

        RING("Listing reported total count %" PRIu64, total);
        if (total != expected_total)
        {
            ERROR("Expected %" PRIu64 ", got %" PRIu64, expected_total,
                  total);
            TEST_VERDICT("Listing reported a wrong total count");
        }
    }

    if (mode == ITM_LIST_SKIP)
    {
        TEST_STEP("Check that the page starts after the skipped items");
        for (i = 0; i < num; i++)
        {
            if (listed[i] < ids[3])
            {
                ERROR("Item %" PRIu64 " should have been skipped", listed[i]);
                TEST_VERDICT("Listing returned an item it was told to skip");
            }
        }
    }

    if (mode == ITM_LIST_ID_RANGE)
    {
        TEST_STEP("Check that the page stays inside the requested range");
        for (i = 0; i < num; i++)
        {
            if (listed[i] < ids[1] || listed[i] > ids[3])
            {
                ERROR("Item %" PRIu64 " is outside the range", listed[i]);
                TEST_VERDICT("Listing returned an item outside the requested "
                             "identifier range");
            }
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

    tsapi_http_resp_free(&resp);

    TEST_END;
}
