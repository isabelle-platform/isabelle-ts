/** @file
 * @brief Item Storage Group
 *
 * The identifier in the item body must not decide which item is written.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "itm/id_spoofing"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Where the spoofed identifier is placed. */
typedef enum itm_spoof {
    ITM_SPOOF_CREATE,   /**< Creation whose body names an existing item */
    ITM_SPOOF_EDIT,     /**< Edit of one item whose body names another */
} itm_spoof;

#define ITM_SPOOF_LIST \
    { "create", ITM_SPOOF_CREATE }, \
    { "edit",   ITM_SPOOF_EDIT   }

int
main(int argc, char **argv)
{
    itm_spoof       mode;
    const char     *collection;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    te_string       body = TE_STRING_INIT;
    uint64_t        victim = UINT64_MAX;
    uint64_t        decoy = UINT64_MAX;
    uint64_t        written = UINT64_MAX;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(mode, ITM_SPOOF_LIST);

    collection = tsapi_core_collection();

    tsapi_evo_analysis_hint("Identifier spoofing: the item body travels in "
                            "the multipart part while the identifier comes "
                            "from the query string. A body that carries an "
                            "identifier of its own must not redirect the "
                            "write.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Create the item the spoofed identifier will point at");
    CHECK_RC(tsapi_core_item_add(&sess, collection,
                                 "{\"strs\":{\"name\":\"ts-victim\"}}",
                                 &victim));

    TEST_STEP("Create the item the request legitimately addresses");
    CHECK_RC(tsapi_core_item_add(&sess, collection,
                                 "{\"strs\":{\"name\":\"ts-decoy\"}}",
                                 &decoy));

    CHECK_RC(tsapi_str_append(&body,
                              "{\"id\":%" PRIu64 ",\"strs\":"
                              "{\"name\":\"ts-spoofed\"}}", victim));
    RING("Item body: %s", body.ptr);

    switch (mode)
    {
        case ITM_SPOOF_CREATE:
            TEST_STEP("Create an item with a body that names the victim");
            CHECK_RC(tsapi_core_item_add(&sess, collection, body.ptr,
                                         &written));
            RING("Server assigned id %" PRIu64, written);

            if (written == victim)
            {
                TEST_VERDICT("A creation whose body carried an identifier "
                             "was written over the item it named");
            }
            break;

        case ITM_SPOOF_EDIT:
            TEST_STEP("Edit the decoy with a body that names the victim");
            CHECK_RC(tsapi_core_item_edit(&sess, collection, decoy, body.ptr,
                                          TRUE));
            written = decoy;

            TEST_SUBSTEP("Check the addressed item took the change");
            CHECK_RC(tsapi_core_item_get(&sess, collection, decoy, &resp));
            if (resp.status != 200 ||
                !tsapi_http_body_has(&resp, "ts-spoofed"))
            {
                RING("Response body: %s", resp.body.ptr);
                TEST_VERDICT("The item named by the query string was not "
                             "the one that changed");
            }
            break;

        default:
            TEST_FAIL("Unknown mode value: %d", mode);
    }

    TEST_STEP("Check the victim is untouched");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_core_item_get(&sess, collection, victim, &resp));
    if (resp.status != 200)
        TEST_VERDICT("The item named by the body disappeared");

    if (!tsapi_http_body_has(&resp, "ts-victim"))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("The item named by the body was overwritten");
    }

    TEST_STEP("Delete the items");
    CHECK_RC(tsapi_core_item_del(&sess, collection, victim));
    CHECK_RC(tsapi_core_item_del(&sess, collection, decoy));
    if (written != UINT64_MAX && written != decoy)
        CHECK_RC(tsapi_core_item_del(&sess, collection, written));
    victim = decoy = written = UINT64_MAX;

    TEST_SUCCESS;

cleanup:

    if (victim != UINT64_MAX)
        (void)tsapi_core_item_del(&sess, tsapi_core_collection(), victim);
    if (decoy != UINT64_MAX)
        (void)tsapi_core_item_del(&sess, tsapi_core_collection(), decoy);
    if (written != UINT64_MAX && written != decoy)
        (void)tsapi_core_item_del(&sess, tsapi_core_collection(), written);

    te_string_free(&body);
    tsapi_http_resp_free(&resp);

    TEST_END;
}
