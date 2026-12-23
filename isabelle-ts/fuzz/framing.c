/** @file
 * @brief Fuzzing Group
 *
 * Multipart bodies made of framing alone.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "fuzz/framing"

#include "te_config.h"
#include "tapi_test.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Boundary the bodies are written with. */
#define FUZZ_BOUNDARY "----isabelletsframing"

/**
 * Size of the body.
 *
 * Below the payload limit the suite starts the server with, so that it is
 * the lack of any data that gets the request refused and not its length.
 */
#define FUZZ_FRAMING_LEN (3 * 1024 * 1024)

/** What the body is made of. */
typedef enum fuzz_framing {
    FUZZ_FRAMING_HEADER,    /**< One part header that never ends */
    FUZZ_FRAMING_PREAMBLE,  /**< Lines before the first boundary */
    FUZZ_FRAMING_PARTS,     /**< Parts with nothing in them */
} fuzz_framing;

#define FUZZ_FRAMING_LIST \
    { "header",   FUZZ_FRAMING_HEADER   }, \
    { "preamble", FUZZ_FRAMING_PREAMBLE }, \
    { "parts",    FUZZ_FRAMING_PARTS    }

int
main(int argc, char **argv)
{
    fuzz_framing    shape;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    te_string       body = TE_STRING_INIT;
    const char     *piece = NULL;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(shape, FUZZ_FRAMING_LIST);

    tsapi_evo_analysis_hint("Framing without data: a limit counted over the "
                            "contents of the parts does not see a preamble, "
                            "a part header without an end or a part with "
                            "nothing in it, and the decoder keeps the first "
                            "two in memory while it looks for their end. The "
                            "endpoint used here answers to anybody.");

    TEST_STEP("Build a body that carries no data");
    switch (shape)
    {
        case FUZZ_FRAMING_HEADER:
            CHECK_RC(tsapi_str_append(&body, "--" FUZZ_BOUNDARY "\r\n"
                                      "X-Filler: "));
            piece = "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx";
            break;

        case FUZZ_FRAMING_PREAMBLE:
            piece = "this line is before the first boundary\r\n";
            break;

        case FUZZ_FRAMING_PARTS:
            piece = "--" FUZZ_BOUNDARY "\r\n"
                    "Content-Disposition: form-data; name=\"a\"\r\n\r\n\r\n";
            break;

        default:
            TEST_FAIL("Unknown shape value: %d", shape);
    }
    while (body.len < FUZZ_FRAMING_LEN)
        CHECK_RC(tsapi_str_append(&body, "%s", piece));
    if (shape == FUZZ_FRAMING_HEADER)
        CHECK_RC(tsapi_str_append(&body, "\r\n\r\n\r\n"));
    CHECK_RC(tsapi_str_append(&body, "--" FUZZ_BOUNDARY "--\r\n"));
    RING("Body is %zu byte(s)", body.len);

    TEST_STEP("Send it without logging in");
    CHECK_RC(tsapi_http_request(NULL, "POST", "/login", NULL, 0,
                                "multipart/form-data; boundary="
                                FUZZ_BOUNDARY,
                                body.ptr, body.len, &resp));
    RING("Answered %d", resp.status);

    TEST_STEP("Check it was refused for its size");
    if (resp.status != 413)
    {
        ERROR("Answered %d, expected 413", resp.status);
        TEST_VERDICT("A body made of framing alone was read to its end");
    }

    TEST_STEP("Check the server is still answering");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(NULL, "/is_logged_in", &resp));
    if (resp.status != 200)
        TEST_VERDICT("The server stopped answering after a body made of "
                     "framing");

    TEST_SUCCESS;

cleanup:

    te_string_free(&body);
    tsapi_http_resp_free(&resp);

    TEST_END;
}
