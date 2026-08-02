/** @file
 * @brief Fuzzing Group
 *
 * Requests written by hand, below the level any client library works at.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "fuzz/protocol"

#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_fuzz.h"
#include "tsapi_http.h"

/** One hand-written request. */
typedef struct fuzz_request {
    const char *name;       /**< What is wrong with it */
    const char *request;    /**< The bytes, with %s for the host */
    te_bool     framed;     /**< Whether a well-framed answer is expected */
} fuzz_request;

/** Requests whose acceptance is itself the defect. */
static const char *fuzz_must_refuse[] = {
    "Transfer-Encoding and Content-Length together",
};

/**
 * Whether accepting this request would be a defect.
 *
 * @param name  Name of the request
 *
 * @return @c TRUE when a success answer is not allowed.
 */
static te_bool
fuzz_refusal_required(const char *name)
{
    unsigned int i;

    for (i = 0; i < TE_ARRAY_LEN(fuzz_must_refuse); i++)
    {
        if (strcmp(name, fuzz_must_refuse[i]) == 0)
            return TRUE;
    }

    return FALSE;
}

/**
 * Requests that break a rule of the protocol.
 *
 * The server is free to refuse every one of them - that is the point - but
 * it has to do so as a server: an answer, or a close, and never a second
 * request smuggled past the first.
 */
static const fuzz_request fuzz_requests[] = {
    { "no Host header",
      "GET /is_logged_in HTTP/1.1\r\nConnection: close\r\n\r\n", TRUE },
    { "HTTP/1.0",
      "GET /is_logged_in HTTP/1.0\r\nHost: %s\r\n\r\n", TRUE },
    { "unknown version",
      "GET /is_logged_in HTTP/9.9\r\nHost: %s\r\nConnection: close\r\n\r\n",
      FALSE },
    { "no version",
      "GET /is_logged_in\r\nHost: %s\r\n\r\n", FALSE },
    { "lone LF line endings",
      "GET /is_logged_in HTTP/1.1\nHost: %s\nConnection: close\n\n", TRUE },
    { "absurd method",
      "FROBNICATE /is_logged_in HTTP/1.1\r\nHost: %s\r\n"
      "Connection: close\r\n\r\n", FALSE },
    { "lowercase method",
      "get /is_logged_in HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n",
      FALSE },
    { "space in the path",
      "GET /is logged in HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n",
      FALSE },
    { "absolute URI",
      "GET http://%s/is_logged_in HTTP/1.1\r\nHost: %s\r\n"
      "Connection: close\r\n\r\n", TRUE },
    { "duplicate Content-Length",
      "POST /login HTTP/1.1\r\nHost: %s\r\nContent-Length: 0\r\n"
      "Content-Length: 5\r\nConnection: close\r\n\r\n", FALSE },
    { "Content-Length larger than the body",
      "POST /login HTTP/1.1\r\nHost: %s\r\nContent-Length: 100\r\n"
      "Connection: close\r\n\r\nshort", FALSE },
    { "negative Content-Length",
      "POST /login HTTP/1.1\r\nHost: %s\r\nContent-Length: -1\r\n"
      "Connection: close\r\n\r\n", FALSE },
    /*
     * Two framings in one message. Whoever reads it has to choose, and an
     * intermediary that chooses differently from the server behind it is
     * how one request becomes two. The standard says such a message must
     * not be forwarded or processed as it stands.
     */
    { "Transfer-Encoding and Content-Length together",
      "POST /login HTTP/1.1\r\nHost: %s\r\nContent-Length: 6\r\n"
      "Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n0\r\n\r\n",
      TRUE },
    { "chunked body with a bad chunk size",
      "POST /login HTTP/1.1\r\nHost: %s\r\nTransfer-Encoding: chunked\r\n"
      "Connection: close\r\n\r\nZZZ\r\nbody\r\n0\r\n\r\n", FALSE },
    { "header without a colon",
      "GET /is_logged_in HTTP/1.1\r\nHost: %s\r\nBrokenHeader\r\n"
      "Connection: close\r\n\r\n", FALSE },
    { "header with an empty name",
      "GET /is_logged_in HTTP/1.1\r\nHost: %s\r\n: value\r\n"
      "Connection: close\r\n\r\n", FALSE },
    { "header value with a control character",
      "GET /is_logged_in HTTP/1.1\r\nHost: %s\r\nX-Bad: a\x01""b\r\n"
      "Connection: close\r\n\r\n", FALSE },
    { "two requests in one write",
      "GET /is_logged_in HTTP/1.1\r\nHost: %s\r\n\r\n"
      "GET /setting/list HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n",
      TRUE },
    { "body on a GET",
      "GET /is_logged_in HTTP/1.1\r\nHost: %s\r\nContent-Length: 4\r\n"
      "Connection: close\r\n\r\nbody", TRUE },
    { "nothing but a newline",
      "\r\n", FALSE },
};

int
main(int argc, char **argv)
{
    tsapi_fuzz_stats stats;
    char             host[256];
    unsigned int     i;
    unsigned int     long_header_len;

    TEST_START;

    tsapi_evo_analysis_hint("Protocol sweep: requests written by hand, below "
                            "the level a client library works at. A server "
                            "may refuse all of them; what it may not do is "
                            "answer twice, hang, or fall over.");

    snprintf(host, sizeof(host), "%s:%u", tsapi_core_host(),
             (unsigned int)tsapi_core_port());

    tsapi_fuzz_begin(&stats);

    TEST_STEP("Send each hand-written request");
    for (i = 0; i < TE_ARRAY_LEN(fuzz_requests); i++)
    {
        tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
        te_string       request = TE_STRING_INIT;
        char            desc[TSAPI_FUZZ_CASE_LEN];
        te_errno        rc;

        /* Every template takes the host at most three times. */
        CHECK_RC(te_string_append(&request, fuzz_requests[i].request, host,
                                  host, host));

        snprintf(desc, sizeof(desc), "%s", fuzz_requests[i].name);

        rc = tsapi_http_raw(request.ptr, request.len, &resp);

        /*
         * A close without a byte in reply is a legitimate way to refuse a
         * request that never became one, so it is only counted for the
         * requests that are well formed enough to deserve an answer.
         */
        if (rc != 0 && !fuzz_requests[i].framed)
        {
            RING("%s: server closed without answering", desc);
            stats.cases++;
        }
        else
        {
            tsapi_fuzz_judge(&stats, rc, &resp,
                             fuzz_refusal_required(fuzz_requests[i].name),
                             desc);
            RING("%s: answered %d", desc, resp.status);
        }

        te_string_free(&request);
        tsapi_http_resp_free(&resp);

        if (!tsapi_fuzz_alive(&stats))
            break;
    }

    TEST_STEP("Send a request with an outsized header");
    long_header_len = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_FUZZ_HEADER", "65536"), NULL, 10);
    {
        tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
        te_string       request = TE_STRING_INIT;
        unsigned int    n;
        te_errno        rc;

        CHECK_RC(te_string_append(&request,
                                  "GET /is_logged_in HTTP/1.1\r\nHost: %s\r\n"
                                  "X-Long: ", host));
        for (n = 0; n < long_header_len; n++)
            CHECK_RC(te_string_append(&request, "A"));
        CHECK_RC(te_string_append(&request, "\r\nConnection: close\r\n\r\n"));

        rc = tsapi_http_raw(request.ptr, request.len, &resp);
        if (rc != 0)
        {
            RING("outsized header: server closed without answering");
            stats.cases++;
        }
        else
        {
            tsapi_fuzz_judge(&stats, rc, &resp, FALSE, "outsized header");
            RING("outsized header: answered %d", resp.status);
        }

        te_string_free(&request);
        tsapi_http_resp_free(&resp);
    }

    TEST_STEP("Send a request with a very long path");
    {
        tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
        te_string       request = TE_STRING_INIT;
        unsigned int    n;
        te_errno        rc;

        CHECK_RC(te_string_append(&request, "GET /is_logged_in?x="));
        for (n = 0; n < 8192; n++)
            CHECK_RC(te_string_append(&request, "B"));
        CHECK_RC(te_string_append(&request,
                                  " HTTP/1.1\r\nHost: %s\r\n"
                                  "Connection: close\r\n\r\n", host));

        rc = tsapi_http_raw(request.ptr, request.len, &resp);
        if (rc != 0)
        {
            RING("very long path: server closed without answering");
            stats.cases++;
        }
        else
        {
            tsapi_fuzz_judge(&stats, rc, &resp, FALSE, "very long path");
            RING("very long path: answered %d", resp.status);
        }

        te_string_free(&request);
        tsapi_http_resp_free(&resp);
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
