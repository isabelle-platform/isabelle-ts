/** @file
 * @brief API Token Group
 *
 * A token is issued, used, and taken back.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "token/lifecycle"

#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Ask with the token and no session, and hand back the status. */
static int
probe(const char *token, const char *path)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    int             status = 0;

    /* NULL session on purpose: the credential has to stand on its own,
     * which is the entire case the mechanism exists for. */
    if (tsapi_core_token_call(NULL, token, "GET", path, &resp) == 0)
        status = resp.status;

    tsapi_http_resp_free(&resp);

    return status;
}

int
main(int argc, char **argv)
{
    tsapi_session sess;
    char          token[TSAPI_VALUE_LEN] = "";
    char          path[256];
    uint64_t      id;
    int           status;

    TEST_START;

    tsapi_evo_analysis_hint("Token lifetime: a token works while it is meant "
                            "to, an invented one never did, and a revoked "
                            "one stops at once.");

    snprintf(path, sizeof(path), "/itm/list?collection=%s&sort_key=id",
             tsapi_core_collection());

    TEST_STEP("Log in and issue a token");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_user(&sess));
    CHECK_RC(tsapi_core_token_issue(&sess, "lifecycle", "[\"read\"]", token,
                                    sizeof(token)));
    if (token[0] == '\0')
        TEST_VERDICT("The server issued no token");
    RING("issued %.12s…", token);

    TEST_STEP("It opens what it was issued for");
    status = probe(token, path);
    if (status != 200)
        TEST_VERDICT("A fresh token answered %d rather than 200", status);

    TEST_STEP("A token nobody issued opens nothing");
    /* The identifier travels in the open, so the secret beside it has to be
     * the only thing that counts. */
    status = probe("mid_1_thisSecretWasNeverIssuedToAnybodyAtAll", path);
    if (status != 401)
        TEST_VERDICT("An invented token answered %d rather than 401", status);

    TEST_STEP("Nor does a token that is not shaped like one");
    status = probe("not-a-token-at-all", path);
    if (status != 401)
    {
        TEST_VERDICT("A malformed credential answered %d rather than 401",
                     status);
    }

    TEST_STEP("Revoke it");
    id = tsapi_core_token_id(token);
    if (id == 0)
        TEST_VERDICT("The issued token carries no identifier: %s", token);
    CHECK_RC(tsapi_core_token_revoke(&sess, id));

    TEST_STEP("It opens nothing afterwards");
    status = probe(token, path);
    if (status != 401)
    {
        TEST_VERDICT("A revoked token answered %d rather than 401: revoking "
                     "is the only way to take a credential back, and it has "
                     "to be immediate", status);
    }

    TEST_SUCCESS;

cleanup:

    TEST_END;
}
