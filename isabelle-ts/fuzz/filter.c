/** @file
 * @brief Fuzzing Group
 *
 * Query documents aimed at the listing filter, including the ones that must
 * never get through.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "fuzz/filter"

#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_fuzz.h"
#include "tsapi_http.h"

/**
 * Filters that must be refused.
 *
 * Each one either evaluates something - a pattern, an expression, a piece of
 * JavaScript - or names a field whose contents are a credential. Both give a
 * caller a way to read, one bit at a time, data the listing would never hand
 * over as an item, because the count of matches comes back before anything
 * redacts anything.
 */
static const char *fuzz_hostile[] = {
    "{\"strs.name\":{\"$regex\":\"^a\"}}",
    "{\"strs.name\":{\"$regex\":\".*\",\"$options\":\"i\"}}",
    "{\"$where\":\"this.id > 0\"}",
    "{\"$expr\":{\"$gt\":[\"$id\",0]}}",
    "{\"$function\":{\"body\":\"function(){return true}\"}}",
    "{\"strs.name\":{\"$exists\":true}}",
    "{\"strs.name\":{\"$in\":\"a\"}}",
    "{\"strs.name\":{\"$in\":[{\"$regex\":\"^a\"}]}}",
    "{\"strs.name\":{\"$nin\":[[\"a\"]]}}",
    "{\"strs.otp\":{\"$in\":[\"1\",\"2\"]}}",
    "{\"strs.password\":{\"$nin\":[\"a\"]}}",
    "{\"strs.name\":{\"$not\":{\"$eq\":\"a\"}}}",
    "{\"$nor\":[{\"strs.name\":\"a\"}]}",
    "{\"strs.name\":{\"$mod\":[2,0]}}",
    "{\"$text\":{\"$search\":\"a\"}}",
    "{\"strs.password\":{\"$gte\":\"a\"}}",
    "{\"strs.password\":\"x\"}",
    "{\"strs.otp\":{\"$gt\":\"1\"}}",
    "{\"strs.otp\":{\"$eq\":\"123456789\"}}",
    "{\"u64s.otp_expires_at\":{\"$gt\":0}}",
    "{\"strs.secret_value\":{\"$gt\":\"\"}}",
    "{\"strs.api_key\":{\"$gt\":\"\"}}",
    "{\"strs.salt\":{\"$gt\":\"\"}}",
    "{\"$and\":[{\"$and\":[{\"$and\":[{\"$and\":[{\"$and\":"
        "[{\"strs.name\":\"a\"}]}]}]}]}]}",
    "{\"$and\":[]}",
    "{\"$or\":{}}",
    "{\"$and\":\"not-an-array\"}",
    "{\"strs.name\":{\"$eq\":{\"nested\":1}}}",
    "{\"strs.name\":{\"$eq\":[1,2]}}",
    "{\"strs.name\":{\"$unknown\":1}}",
    "{\"$comment\":\"hi\"}",
    "{\"strs$.name\":\"a\"}",
    "{\"\":\"a\"}",
    "{\"strs..name\":\"a\"}",
};

/** Filters the user interface actually builds. */
static const char *fuzz_benign[] = {
    "",
    "{}",
    "{\"strs.name\":\"ts-filter\"}",
    "{\"strs.name\":{\"$eq\":\"ts-filter\"}}",
    "{\"u64s.count\":{\"$gte\":0}}",
    "{\"$and\":[{\"strs.name\":{\"$ne\":\"x\"}},{\"u64s.count\":{\"$lt\":9}}]}",
    "{\"$or\":[{\"strs.name\":\"a\"},{\"strs.name\":\"b\"}]}",
    "{\"strs.name\":{\"$in\":[\"a\",\"b\"]}}",
    "{\"strs.name\":{\"$nin\":[\"a\"]}}",
};

/** Which side of the guard the iteration probes. */
typedef enum fuzz_side {
    FUZZ_SIDE_HOSTILE,  /**< Filters that must be refused */
    FUZZ_SIDE_BENIGN,   /**< Filters that must be accepted */
    FUZZ_SIDE_RANDOM,   /**< Random text in the filter parameter */
} fuzz_side;

#define FUZZ_SIDE_LIST \
    { "hostile", FUZZ_SIDE_HOSTILE }, \
    { "benign",  FUZZ_SIDE_BENIGN  }, \
    { "random",  FUZZ_SIDE_RANDOM  }

int
main(int argc, char **argv)
{
    fuzz_side        side;
    tsapi_session    sess;
    tsapi_fuzz_stats stats;
    unsigned int     i;
    unsigned int     random_cases;
    unsigned int     refused = 0;
    unsigned int     accepted = 0;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(side, FUZZ_SIDE_LIST);

    tsapi_evo_analysis_hint("Filter sweep: the listing endpoint hands the "
                            "caller's filter to the database, and the count "
                            "of matches comes back before anything redacts "
                            "anything. A filter that can evaluate, or that "
                            "can name a credential field, is a way to read "
                            "one bit at a time what the endpoint would never "
                            "return as an item.");

    random_cases = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_FUZZ_CASES", "120"), NULL, 10);

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    tsapi_fuzz_begin(&stats);

    TEST_STEP("Sweep the filters of this iteration");
    {
        const char  **corpus;
        unsigned int  count;
        te_bool       must_refuse;

        switch (side)
        {
            case FUZZ_SIDE_HOSTILE:
                corpus = fuzz_hostile;
                count = TE_ARRAY_LEN(fuzz_hostile);
                must_refuse = TRUE;
                break;

            case FUZZ_SIDE_BENIGN:
                corpus = fuzz_benign;
                count = TE_ARRAY_LEN(fuzz_benign);
                must_refuse = FALSE;
                break;

            case FUZZ_SIDE_RANDOM:
                corpus = NULL;
                count = random_cases;
                must_refuse = FALSE;
                break;

            default:
                TEST_FAIL("Unknown side value: %d", side);
        }

        for (i = 0; i < count; i++)
        {
            tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
            te_string       query = TE_STRING_INIT;
            te_string       generated = TE_STRING_INIT;
            const char     *filter;
            char            desc[TSAPI_FUZZ_CASE_LEN];
            te_errno        rc;

            if (corpus != NULL)
            {
                filter = corpus[i];
            }
            else
            {
                CHECK_RC(tsapi_fuzz_random(&generated,
                                           (size_t)rand_range(1, 96)));
                filter = generated.ptr;
            }

            CHECK_RC(tsapi_str_append(&query, "filter="));
            CHECK_RC(tsapi_url_encode(filter, &query));

            snprintf(desc, sizeof(desc), "filter=%.400s", filter);

            rc = tsapi_core_item_list(&sess, tsapi_core_collection(),
                                      query.ptr, &resp);

            /*
             * For the hostile corpus a success answer is itself the defect,
             * so it is reported as one rather than counted as a pass.
             */
            tsapi_fuzz_judge(&stats, rc, &resp, must_refuse, desc);

            if (rc == 0)
            {
                if (resp.status == 400)
                    refused++;
                else if (resp.status >= 200 && resp.status < 300)
                    accepted++;
            }

            te_string_free(&generated);
            te_string_free(&query);
            tsapi_http_resp_free(&resp);
        }
    }

    RING("%u filters refused, %u accepted", refused, accepted);

    if (side == FUZZ_SIDE_BENIGN && refused > 0)
    {
        ERROR_VERDICT("The guard refuses filters the user interface builds");
        TEST_STOP;
    }

    TEST_STEP("Check the server survived the sweep");
    (void)tsapi_fuzz_alive(&stats);

    TEST_STEP("Report what the sweep found");
    if (!tsapi_fuzz_report(&stats))
        TEST_STOP;

    TEST_SUCCESS;

cleanup:

    TEST_END;
}
