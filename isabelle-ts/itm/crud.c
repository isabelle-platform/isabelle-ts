/** @file
 * @brief Item Storage Group
 *
 * Creation, reading, editing and removal of an item.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "itm/crud"

#include <inttypes.h>
#include <stdint.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

int
main(int argc, char **argv)
{
    te_bool         merge;
    const char     *collection;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    uint64_t        id = UINT64_MAX;
    te_bool         created = FALSE;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_BOOL_PARAM(merge);

    collection = tsapi_core_collection();

    tsapi_evo_analysis_hint("Item lifecycle check. The merge flag decides "
                            "whether an edit updates the stored item or "
                            "replaces it outright.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Create an item carrying two fields");
    CHECK_RC(tsapi_core_item_add(&sess, collection,
                                 "{\"strs\":{\"name\":\"ts-crud\","
                                 "\"note\":\"first\"}}", &id));
    created = TRUE;
    RING("Created item %" PRIu64 " in collection %s", id, collection);

    TEST_STEP("Read the item back and check both fields");
    CHECK_RC(tsapi_core_item_get(&sess, collection, id, &resp));
    if (resp.status != 200)
        TEST_VERDICT("Freshly created item cannot be read back");
    if (!tsapi_http_body_has(&resp, "\"ts-crud\"") ||
        !tsapi_http_body_has(&resp, "\"first\""))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("Created item does not carry the fields it was created "
                     "with");
    }

    TEST_STEP("Edit the item sending only one of the fields");
    CHECK_RC(tsapi_core_item_edit(&sess, collection, id,
                                  "{\"strs\":{\"note\":\"second\"}}",
                                  merge));

    TEST_STEP("Read the item back and check what survived the edit");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_core_item_get(&sess, collection, id, &resp));
    if (resp.status != 200)
        TEST_VERDICT("Edited item cannot be read back");

    if (!tsapi_http_body_has(&resp, "\"second\""))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("Edit did not update the field it was given");
    }

    if (merge)
    {
        if (!tsapi_http_body_has(&resp, "\"ts-crud\""))
        {
            RING("Response body: %s", resp.body.ptr);
            TEST_VERDICT("Merging edit dropped a field it was not given");
        }
    }
    else
    {
        if (tsapi_http_body_has(&resp, "\"ts-crud\""))
        {
            RING("Response body: %s", resp.body.ptr);
            TEST_VERDICT("Replacing edit kept a field it was not given");
        }
    }

    TEST_STEP("Delete the item");
    CHECK_RC(tsapi_core_item_del(&sess, collection, id));
    created = FALSE;

    TEST_STEP("Check the item is gone");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_core_item_get(&sess, collection, id, &resp));
    if (resp.status == 200)
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("Deleted item is still readable");
    }

    TEST_SUCCESS;

cleanup:

    if (created)
        (void)tsapi_core_item_del(&sess, tsapi_core_collection(), id);

    tsapi_http_resp_free(&resp);

    TEST_END;
}
