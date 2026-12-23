/** @file
 * @brief Item Storage Group
 *
 * An item body that cannot be read must not be written as an empty item.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "itm/broken_body"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** What is wrong with the item. */
typedef enum itm_broken {
    ITM_BROKEN_TRUNCATED,   /**< JSON that stops half way */
    ITM_BROKEN_NOT_UTF8,    /**< Bytes that are not text */
    ITM_BROKEN_WRONG_TYPE,  /**< JSON that is not an item */
} itm_broken;

#define ITM_BROKEN_LIST \
    { "truncated",  ITM_BROKEN_TRUNCATED  }, \
    { "not_utf8",   ITM_BROKEN_NOT_UTF8   }, \
    { "wrong_type", ITM_BROKEN_WRONG_TYPE }

int
main(int argc, char **argv)
{
    itm_broken       body;
    const char      *collection;
    tsapi_session    sess;
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field field = { "item", NULL };
    uint64_t         id = UINT64_MAX;
    char             path[256];
    int              status;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(body, ITM_BROKEN_LIST);

    collection = tsapi_core_collection();

    tsapi_evo_analysis_hint("Unreadable item: an edit that does not merge "
                            "replaces the record with what the body says. A "
                            "body the server cannot read says nothing, and "
                            "taking that for an empty item erases the "
                            "record while the client is told all is well.");

    switch (body)
    {
        case ITM_BROKEN_TRUNCATED:
            field.value = "{\"strs\":{\"name\":\"ts-new";
            break;

        case ITM_BROKEN_NOT_UTF8:
            field.value = "{\"strs\":{\"name\":\"\xff\xfe\"}}";
            break;

        case ITM_BROKEN_WRONG_TYPE:
            field.value = "{\"strs\":[1,2,3]}";
            break;

        default:
            TEST_FAIL("Unknown body value: %d", body);
    }

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Create the item the edit addresses");
    CHECK_RC(tsapi_core_item_add(&sess, collection,
                                 "{\"strs\":{\"name\":\"ts-kept\"}}", &id));

    TEST_STEP("Replace it with a body that cannot be read");
    TE_SPRINTF(path, "/itm/edit?collection=%s&merge=false&id=%" PRIu64,
               collection, id);
    CHECK_RC(tsapi_http_post_form(&sess, path, &field, 1, &resp));
    status = resp.status;
    RING("Edit with an unreadable item answered %d", status);

    TEST_STEP("Check the item is as it was");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_core_item_get(&sess, collection, id, &resp));
    if (resp.status != 200 || !tsapi_http_body_has(&resp, "ts-kept"))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("An item body that cannot be read erased the item");
    }

    TEST_STEP("Check the edit was refused as malformed");
    if (status != 400)
    {
        ERROR("Edit answered %d, expected 400", status);
        TEST_VERDICT("An item body that cannot be read was not refused");
    }

    TEST_SUCCESS;

cleanup:

    if (id != UINT64_MAX)
        CLEANUP_CHECK_RC(tsapi_core_item_del(&sess, tsapi_core_collection(),
                                             id));

    tsapi_http_resp_free(&resp);

    TEST_END;
}
