/** @file
 * @brief Item Storage Group
 *
 * What survives a trip through the store unchanged.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "itm/data_fidelity"

#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Length of the string the long-value iteration stores. */
#define ITM_LONG_LEN 100000

/** Which kind of value the iteration round-trips. */
typedef enum itm_fidelity {
    ITM_FIDELITY_U64,       /**< Integers around the limits of a double */
    ITM_FIDELITY_UNICODE,   /**< Non-ASCII text and JSON escapes */
    ITM_FIDELITY_DOTTED,    /**< Field names containing a dot */
    ITM_FIDELITY_LONG,      /**< A value far longer than a line */
    ITM_FIDELITY_TYPED,     /**< Every typed map an item carries */
} itm_fidelity;

#define ITM_FIDELITY_LIST \
    { "u64_extremes", ITM_FIDELITY_U64     }, \
    { "unicode",      ITM_FIDELITY_UNICODE }, \
    { "dotted_keys",  ITM_FIDELITY_DOTTED  }, \
    { "long_string",  ITM_FIDELITY_LONG    }, \
    { "typed_maps",   ITM_FIDELITY_TYPED   }

/**
 * Check that a string field came back exactly as it was written.
 *
 * @param resp      Response holding the stored item
 * @param key       Field name
 * @param expected  Value that was written
 *
 * @return @c TRUE when the field matches.
 */
static te_bool
field_matches(const tsapi_http_resp *resp, const char *key,
              const char *expected)
{
    char value[TSAPI_VALUE_LEN];

    if (tsapi_json_str(resp, key, value, sizeof(value)) != 0)
    {
        ERROR("Field %s is missing from the stored item", key);
        return FALSE;
    }

    if (strcmp(value, expected) != 0)
    {
        ERROR("Field %s came back as '%s', expected '%s'", key, value,
              expected);
        return FALSE;
    }

    return TRUE;
}

int
main(int argc, char **argv)
{
    itm_fidelity    kind;
    const char     *collection;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    te_string       item = TE_STRING_INIT;
    char           *filler = NULL;
    uint64_t        id = UINT64_MAX;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(kind, ITM_FIDELITY_LIST);

    collection = tsapi_core_collection();

    tsapi_evo_analysis_hint("Storage fidelity: an item written through the "
                            "API is converted to the database representation "
                            "and back, and every conversion is a chance to "
                            "lose precision, mangle an encoding or drop a "
                            "field.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Build the item for this iteration");
    switch (kind)
    {
        case ITM_FIDELITY_U64:
            /*
             * 2^53 + 1 is the first integer a double cannot hold, and
             * 2^64 - 2 is as large as the type goes; a conversion that
             * passes through a float silently rounds both.
             */
            CHECK_RC(te_string_append(&item,
                                      "{\"strs\":{\"name\":\"ts-fidelity\"},"
                                      "\"u64s\":{\"zero\":0,\"one\":1,"
                                      "\"beyond_double\":9007199254740993,"
                                      "\"almost_max\":18446744073709551614}}"));
            break;

        case ITM_FIDELITY_UNICODE:
            CHECK_RC(te_string_append(&item,
                                      "{\"strs\":{\"name\":\"ts-fidelity\","
                                      "\"cyrillic\":\"\\u0442\\u0435\\u0441\\u0442\","
                                      "\"quotes\":\"say \\\"hi\\\" \\\\ now\","
                                      "\"newline\":\"a\\nb\","
                                      "\"tab\":\"a\\tb\"}}"));
            break;

        case ITM_FIDELITY_DOTTED:
            /*
             * A dot is the path separator of the query language the filters
             * speak, so a field name containing one is the case where the
             * name and the path stop meaning the same thing.
             */
            CHECK_RC(te_string_append(&item,
                                      "{\"strs\":{\"name\":\"ts-fidelity\","
                                      "\"a.b\":\"dotted\","
                                      "\"a.b.c\":\"deeper\"}}"));
            break;

        case ITM_FIDELITY_LONG:
            filler = TE_ALLOC(ITM_LONG_LEN + 1);
            memset(filler, 'x', ITM_LONG_LEN);
            filler[ITM_LONG_LEN] = '\0';
            CHECK_RC(te_string_append(&item,
                                      "{\"strs\":{\"name\":\"ts-fidelity\","
                                      "\"long\":\"%s\"}}", filler));
            break;

        case ITM_FIDELITY_TYPED:
            CHECK_RC(te_string_append(&item,
                                      "{\"strs\":{\"name\":\"ts-fidelity\"},"
                                      "\"bools\":{\"yes\":true,\"no\":false},"
                                      "\"u64s\":{\"count\":42},"
                                      "\"strstrs\":{\"nested\":"
                                      "{\"inner\":\"value\"}}}"));
            break;

        default:
            TEST_FAIL("Unknown kind value: %d", kind);
    }

    TEST_STEP("Store the item");
    CHECK_RC(tsapi_core_item_add(&sess, collection, item.ptr, &id));

    TEST_STEP("Read it back");
    CHECK_RC(tsapi_core_item_get(&sess, collection, id, &resp));
    if (resp.status != 200)
        TEST_VERDICT("The stored item cannot be read back");

    TEST_STEP("Compare what came back with what was written");
    switch (kind)
    {
        case ITM_FIDELITY_U64:
        {
            static const struct {
                const char *key;
                uint64_t    value;
            } expected[] = {
                { "zero",          0ULL                  },
                { "one",           1ULL                  },
                { "beyond_double", 9007199254740993ULL   },
                { "almost_max",    18446744073709551614ULL },
            };
            unsigned i;

            for (i = 0; i < TE_ARRAY_LEN(expected); i++)
            {
                uint64_t got = 0;

                if (tsapi_json_u64(&resp, expected[i].key, &got) != 0)
                {
                    ERROR("Field %s is missing", expected[i].key);
                    TEST_VERDICT("An integer field did not survive storage");
                }
                RING("%s: %" PRIu64, expected[i].key, got);
                if (got != expected[i].value)
                {
                    ERROR("%s came back as %" PRIu64 ", expected %" PRIu64,
                          expected[i].key, got, expected[i].value);
                    TEST_VERDICT("An integer changed value in storage");
                }
            }
            break;
        }

        case ITM_FIDELITY_UNICODE:
            if (!field_matches(&resp, "cyrillic", "\xd1\x82\xd0\xb5\xd1\x81\xd1\x82") ||
                !field_matches(&resp, "quotes", "say \"hi\" \\ now") ||
                !field_matches(&resp, "newline", "a\nb") ||
                !field_matches(&resp, "tab", "a\tb"))
            {
                TEST_VERDICT("Text did not survive storage unchanged");
            }
            break;

        case ITM_FIDELITY_DOTTED:
            if (!field_matches(&resp, "a.b", "dotted") ||
                !field_matches(&resp, "a.b.c", "deeper"))
            {
                TEST_VERDICT("A field name containing a dot did not survive "
                             "storage");
            }
            break;

        case ITM_FIDELITY_LONG:
        {
            char *value = TE_ALLOC(ITM_LONG_LEN + 16);

            if (tsapi_json_str(&resp, "long", value, ITM_LONG_LEN + 16) != 0)
                TEST_VERDICT("The long field is missing from the item");

            RING("Stored %u characters, read back %zu", ITM_LONG_LEN,
                 strlen(value));
            if (strlen(value) != ITM_LONG_LEN ||
                strcmp(value, filler) != 0)
            {
                free(value);
                TEST_VERDICT("A long value was truncated or altered in "
                             "storage");
            }
            free(value);
            break;
        }

        case ITM_FIDELITY_TYPED:
            if (!tsapi_json_bool(&resp, "yes", FALSE))
                TEST_VERDICT("A boolean set to true came back otherwise");
            if (tsapi_json_bool(&resp, "no", TRUE))
                TEST_VERDICT("A boolean set to false came back otherwise");
            {
                uint64_t count = 0;

                if (tsapi_json_u64(&resp, "count", &count) != 0 ||
                    count != 42)
                {
                    TEST_VERDICT("An integer field did not survive storage");
                }
            }
            if (!tsapi_http_body_has(&resp, "\"nested\"") ||
                !field_matches(&resp, "inner", "value"))
            {
                RING("Response body: %s", resp.body.ptr);
                TEST_VERDICT("A nested map did not survive storage");
            }
            break;

        default:
            TEST_FAIL("Unknown kind value: %d", kind);
    }

    TEST_STEP("Delete the item");
    CHECK_RC(tsapi_core_item_del(&sess, collection, id));
    id = UINT64_MAX;

    TEST_SUCCESS;

cleanup:

    if (id != UINT64_MAX)
        (void)tsapi_core_item_del(&sess, tsapi_core_collection(), id);

    free(filler);
    te_string_free(&item);
    tsapi_http_resp_free(&resp);

    TEST_END;
}
