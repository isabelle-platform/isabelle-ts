/** @file
 * @brief Example Addon
 *
 * The collection this addon's own seed contributed.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "addons/example/seeded_collection"

#include <inttypes.h>
#include <stdint.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Collection declared by data-seed/internals.js of this addon. */
#define ADDON_COLLECTION "example_note"

int
main(int argc, char **argv)
{
    tsapi_session   admin;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    uint64_t        id = UINT64_MAX;
    te_bool         created = FALSE;

    TEST_START;

    tsapi_evo_analysis_hint("An addon brings tests and, if it needs them, "
                            "collections of its own. The seed it ships is "
                            "laid over the suite's, so the server the tests "
                            "meet knows about both.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&admin);
    CHECK_RC(tsapi_core_login_admin(&admin));

    TEST_STEP("Create an item in the collection the addon seeded");
    if (tsapi_core_item_add(&admin, ADDON_COLLECTION,
                            "{\"strs\":{\"name\":\"from the addon\"}}",
                            &id) != 0)
    {
        TEST_VERDICT("The collection the addon seeded does not accept "
                     "writes - its seed never reached the server");
    }
    created = TRUE;
    RING("Created item %" PRIu64 " in %s", id, ADDON_COLLECTION);

    TEST_STEP("Read it back");
    CHECK_RC(tsapi_core_item_get(&admin, ADDON_COLLECTION, id, &resp));
    if (resp.status != 200)
        TEST_VERDICT("An item the addon created cannot be read back");

    if (!tsapi_http_body_has(&resp, "from the addon"))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("The item read back is not the one that was written");
    }

    TEST_STEP("Remove it");
    CHECK_RC(tsapi_core_item_del(&admin, ADDON_COLLECTION, id));
    created = FALSE;

    TEST_SUCCESS;

cleanup:

    if (created)
        (void)tsapi_core_item_del(&admin, ADDON_COLLECTION, id);

    tsapi_http_resp_free(&resp);

    TEST_END;
}
