/** @file
 * @brief TS API - Adversarial sweeps
 *
 * Hostile input corpus and the bookkeeping that turns a long sweep into a
 * short verdict list.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "te_config.h"
#include "te_defs.h"
#include "te_errno.h"
#include "te_string.h"
#include "logger_api.h"
#include "tapi_test_log.h"

#include "tsapi_core.h"
#include "tsapi_fuzz.h"
#include "tsapi_http.h"

/**
 * The corpus.
 *
 * Every entry is here because it has broken something somewhere: parsers
 * that trust a number to be a number, decoders handed a truncated escape,
 * comparisons that stop at the first NUL, and query languages that read
 * their own operators out of user input.
 */
static const char *tsapi_fuzz_corpus[] = {
    "",
    " ",
    "0",
    "-1",
    "-9223372036854775808",
    "18446744073709551615",
    "18446744073709551616",
    "99999999999999999999999999999999",
    "1e309",
    "0x10",
    "007",
    "+1",
    "1.5",
    "NaN",
    "null",
    "true",
    "abc",
    "%",
    "%%",
    "%zz",
    "%0",
    "%00",
    "%2500",
    "%0d%0aX-Injected:%201",
    "%c0%af",
    "..%2f..%2fetc%2fpasswd",
    "'",
    "\"",
    "\\",
    "`",
    ";",
    "|",
    "&",
    "=",
    "[]",
    "{}",
    "{\"$ne\":null}",
    "$where",
    "$gt",
    "*",
    "?",
    "#",
    "<script>alert(1)</script>",
    "../../../../etc/passwd",
    "\xef\xbb\xbf",
    "\xf0\x9f\x9a\x80",
    "\xd1\x82\xd0\xb5\xd1\x81\xd1\x82",
    "\xc3\x28",
    "line1%0aline2",
    "a b",
    "a+b",
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
};

/** Names of the failure classes, in the order of ::tsapi_fuzz_class. */
static const char *tsapi_fuzz_class_name[TSAPI_FUZZ_CLASS_MAX] = {
    "no answer",
    "server error",
    "accepted hostile input",
    "unaccountable status",
    "server died",
};

void
tsapi_fuzz_begin(tsapi_fuzz_stats *stats)
{
    unsigned int seed;

    memset(stats, 0, sizeof(*stats));

    seed = (unsigned int)strtoul(tsapi_core_env("TE_ISABELLE_FUZZ_SEED",
                                                "20260802"), NULL, 10);
    srand(seed);
    RING("Sweep seed: %u (override with TE_ISABELLE_FUZZ_SEED)", seed);
}

unsigned int
tsapi_fuzz_value_count(void)
{
    return TE_ARRAY_LEN(tsapi_fuzz_corpus);
}

const char *
tsapi_fuzz_value(unsigned int index)
{
    return tsapi_fuzz_corpus[index % TE_ARRAY_LEN(tsapi_fuzz_corpus)];
}

te_errno
tsapi_fuzz_random(te_string *out, size_t len)
{
    static const char alphabet[] =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
        "%$[]{}\"'\\/:;,.<>|&=+-_*#@!~^()?";
    size_t   i;
    te_errno rc = 0;

    for (i = 0; rc == 0 && i < len; i++)
    {
        char c = alphabet[rand_range(0, (int)sizeof(alphabet) - 2)];

        rc = te_string_append_buf(out, &c, 1);
    }

    return rc;
}

/**
 * Remember the first case that hit a class.
 *
 * @param stats  Bookkeeping
 * @param cls    Class that fired
 * @param desc   Description of the case
 */
static void
tsapi_fuzz_hit(tsapi_fuzz_stats *stats, tsapi_fuzz_class cls,
               const char *desc)
{
    if (stats->hits[cls] == 0)
    {
        snprintf(stats->first[cls], sizeof(stats->first[cls]), "%s",
                 desc == NULL ? "" : desc);
        ERROR("First case of '%s': %s", tsapi_fuzz_class_name[cls],
              stats->first[cls]);
    }
    stats->hits[cls]++;
}

void
tsapi_fuzz_judge(tsapi_fuzz_stats *stats, te_errno rc,
                 const tsapi_http_resp *resp, te_bool accepted,
                 const char *desc)
{
    unsigned int bucket;

    stats->cases++;

    if (rc != 0)
    {
        tsapi_fuzz_hit(stats, TSAPI_FUZZ_NO_ANSWER, desc);
        return;
    }

    stats->answered++;

    bucket = (unsigned int)(resp->status / 100);
    if (bucket < TE_ARRAY_LEN(stats->status))
        stats->status[bucket]++;

    if (resp->status >= 500)
    {
        tsapi_fuzz_hit(stats, TSAPI_FUZZ_SERVER_ERROR, desc);
        return;
    }

    /*
     * Anything outside the range the API actually uses means the request
     * took a path nobody designed - a redirect, a 1xx, a 2xx from an
     * endpoint that should have refused.
     */
    if (resp->status < 200 || resp->status == 204 ||
        (resp->status >= 300 && resp->status < 400))
    {
        tsapi_fuzz_hit(stats, TSAPI_FUZZ_STRANGE_STATUS, desc);
        return;
    }

    if (accepted && resp->status >= 200 && resp->status < 300)
        tsapi_fuzz_hit(stats, TSAPI_FUZZ_ACCEPTED, desc);
}

te_bool
tsapi_fuzz_alive(tsapi_fuzz_stats *stats)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    te_errno        rc;
    te_bool         alive;

    rc = tsapi_http_get(NULL, "/is_logged_in", &resp);
    alive = (rc == 0 && resp.status == 200);
    tsapi_http_resp_free(&resp);

    if (!alive)
        tsapi_fuzz_hit(stats, TSAPI_FUZZ_DEAD, "health check after a case");

    return alive;
}

te_bool
tsapi_fuzz_report(const tsapi_fuzz_stats *stats)
{
    te_bool clean = TRUE;

    RING("Sweep: %u cases, %u answered; 2xx %u, 3xx %u, 4xx %u, 5xx %u",
         stats->cases, stats->answered, stats->status[2], stats->status[3],
         stats->status[4], stats->status[5]);

    if (stats->hits[TSAPI_FUZZ_NO_ANSWER] > 0)
    {
        clean = FALSE;
        ERROR("%u cases left the connection closed, first: %s",
              stats->hits[TSAPI_FUZZ_NO_ANSWER],
              stats->first[TSAPI_FUZZ_NO_ANSWER]);
        ERROR_VERDICT("The sweep found requests that got no answer at all");
    }

    if (stats->hits[TSAPI_FUZZ_SERVER_ERROR] > 0)
    {
        clean = FALSE;
        ERROR("%u cases were answered 5xx, first: %s",
              stats->hits[TSAPI_FUZZ_SERVER_ERROR],
              stats->first[TSAPI_FUZZ_SERVER_ERROR]);
        ERROR_VERDICT("The sweep found requests answered with a server "
                      "error");
    }

    if (stats->hits[TSAPI_FUZZ_ACCEPTED] > 0)
    {
        clean = FALSE;
        ERROR("%u hostile cases were accepted, first: %s",
              stats->hits[TSAPI_FUZZ_ACCEPTED],
              stats->first[TSAPI_FUZZ_ACCEPTED]);
        ERROR_VERDICT("The sweep found hostile input that was accepted");
    }

    if (stats->hits[TSAPI_FUZZ_STRANGE_STATUS] > 0)
    {
        clean = FALSE;
        ERROR("%u cases got an unaccountable status, first: %s",
              stats->hits[TSAPI_FUZZ_STRANGE_STATUS],
              stats->first[TSAPI_FUZZ_STRANGE_STATUS]);
        ERROR_VERDICT("The sweep found requests answered with a status the "
                      "API does not use");
    }

    if (stats->hits[TSAPI_FUZZ_DEAD] > 0)
    {
        clean = FALSE;
        ERROR_VERDICT("The server stopped answering during the sweep");
    }

    return clean;
}
