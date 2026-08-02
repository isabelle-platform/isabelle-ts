/** @file
 * @brief Item Storage Group
 *
 * Listing a set of identifiers named by the caller.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "itm/list_ids"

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
#define ITM_IDS_ITEMS 4

/** Shape of the identifier list the iteration sends. */
typedef enum itm_ids_mode {
    ITM_IDS_SUBSET,     /**< Two of the created items */
    ITM_IDS_MISSING,    /**< One that exists and one that does not */
    ITM_IDS_PAGED,      /**< Three, asked for one page at a time */
    ITM_IDS_INDEXED,    /**< The same list written in the indexed form */
    ITM_IDS_BAD_VALUE,  /**< A list holding something that is not a number */
} itm_ids_mode;

#define ITM_IDS_MODE_LIST \
    { "subset",    ITM_IDS_SUBSET    }, \
    { "missing",   ITM_IDS_MISSING   }, \
    { "paged",     ITM_IDS_PAGED     }, \
    { "indexed",   ITM_IDS_INDEXED   }, \
    { "bad_value", ITM_IDS_BAD_VALUE }

int
main(int argc, char **argv)
{
    itm_ids_mode    mode;
    const char     *collection;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    te_string       query = TE_STRING_INIT;
    uint64_t        ids[ITM_IDS_ITEMS];
    uint64_t        listed[ITM_IDS_ITEMS * 2];
    uint64_t        total = 0;
    size_t          created = 0;
    size_t          num = 0;
    size_t          expect_items;
    uint64_t        expect_total;
    te_bool         expect_accepted = TRUE;
    size_t          i;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(mode, ITM_IDS_MODE_LIST);

    collection = tsapi_core_collection();

    tsapi_evo_analysis_hint("Listing by identifier list: a caller naming the "
                            "items it wants is a separate code path from the "
                            "range and filter queries, with its own counting "
                            "and its own pagination.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Create the items to name");
    for (i = 0; i < ITM_IDS_ITEMS; i++)
    {
        char item[128];

        snprintf(item, sizeof(item), "{\"strs\":{\"name\":\"ts-ids-%zu\"}}",
                 i);
        CHECK_RC(tsapi_core_item_add(&sess, collection, item, &ids[i]));
        created++;
    }

    TEST_STEP("Build the identifier list for this iteration");
    switch (mode)
    {
        case ITM_IDS_SUBSET:
            CHECK_RC(te_string_append(&query,
                                      "id_list[]=%" PRIu64 "&id_list[]=%"
                                      PRIu64, ids[0], ids[2]));
            expect_items = 2;
            expect_total = 2;
            break;

        case ITM_IDS_MISSING:
            /* The count must describe what exists, not what was asked for. */
            CHECK_RC(te_string_append(&query,
                                      "id_list[]=%" PRIu64
                                      "&id_list[]=999999", ids[1]));
            expect_items = 1;
            expect_total = 1;
            break;

        case ITM_IDS_PAGED:
            CHECK_RC(te_string_append(&query,
                                      "id_list[]=%" PRIu64 "&id_list[]=%"
                                      PRIu64 "&id_list[]=%" PRIu64
                                      "&skip=1&limit=1",
                                      ids[0], ids[1], ids[2]));
            expect_items = 1;
            expect_total = 3;
            break;

        case ITM_IDS_INDEXED:
            /*
             * The indexed form of the same list. Both spellings are things a
             * client library produces on its own, so both have to select the
             * same items rather than one of them quietly selecting none.
             */
            CHECK_RC(te_string_append(&query,
                                      "id_list[0]=%" PRIu64 "&id_list[1]=%"
                                      PRIu64, ids[0], ids[2]));
            expect_items = 2;
            expect_total = 2;
            break;

        case ITM_IDS_BAD_VALUE:
            CHECK_RC(te_string_append(&query, "id_list[]=abc"));
            expect_items = 0;
            expect_total = 0;
            expect_accepted = FALSE;
            break;

        default:
            TEST_FAIL("Unknown mode value: %d", mode);
    }
    RING("Query: %s", query.ptr);

    TEST_STEP("Issue the listing");
    CHECK_RC(tsapi_core_item_list(&sess, collection, query.ptr, &resp));
    RING("Listing answered %d", resp.status);

    if (!expect_accepted)
    {
        TEST_STEP("Check the unusable list is refused, not misread");
        if (resp.status != 400)
        {
            RING("Response body: %s", resp.body.ptr);
            TEST_VERDICT("An identifier list the endpoint cannot parse was "
                         "not refused with 400");
        }

        TEST_SUCCESS;
    }

    if (resp.status != 200)
        TEST_VERDICT("A listing by identifier list was refused");

    TEST_STEP("Check the page and the count");
    CHECK_RC(tsapi_core_list_ids(&resp, listed, TE_ARRAY_LEN(listed), &num));
    if (tsapi_json_u64(&resp, "total_count", &total) != 0)
        TEST_VERDICT("Listing returned no total count");

    RING("Returned %zu items, total count %" PRIu64, num, total);

    if (num != expect_items)
    {
        ERROR("Expected %zu items, got %zu", expect_items, num);
        TEST_VERDICT("Listing by identifier list returned the wrong number "
                     "of items");
    }

    if (total != expect_total)
    {
        ERROR("Expected total %" PRIu64 ", got %" PRIu64, expect_total,
              total);
        TEST_VERDICT("Listing by identifier list reported a wrong total "
                     "count");
    }

    if (mode == ITM_IDS_INDEXED)
    {
        /* The answer maps identifiers to items, and a map has no order. */
        te_bool first = FALSE;
        te_bool second = FALSE;

        for (i = 0; i < num; i++)
        {
            first = first || (listed[i] == ids[0]);
            second = second || (listed[i] == ids[2]);
        }

        if (!first || !second)
        {
            TEST_VERDICT("The two spellings of an identifier list select "
                         "different items");
        }
    }

    if (mode == ITM_IDS_MISSING && num == 1 && listed[0] != ids[1])
    {
        TEST_VERDICT("Listing by identifier list returned an item that was "
                     "not asked for");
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
