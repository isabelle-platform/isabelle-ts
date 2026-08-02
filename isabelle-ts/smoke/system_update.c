/** @file
 * @brief Smoke Group
 *
 * The endpoint that runs an operator-configured command.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "smoke/system_update"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Who calls the endpoint. */
typedef enum smoke_caller {
    SMOKE_CALLER_ANONYMOUS, /**< No session at all */
    SMOKE_CALLER_USER,      /**< A plain account */
    SMOKE_CALLER_ADMIN,     /**< An administrator */
} smoke_caller;

#define SMOKE_CALLER_LIST \
    { "anonymous", SMOKE_CALLER_ANONYMOUS }, \
    { "user",      SMOKE_CALLER_USER      }, \
    { "admin",     SMOKE_CALLER_ADMIN     }

int
main(int argc, char **argv)
{
    smoke_caller    caller;
    tsapi_session   sess;
    tsapi_session  *sess_ptr = &sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    int             expect_status;
    char            value[TSAPI_VALUE_LEN];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(caller, SMOKE_CALLER_LIST);

    tsapi_evo_analysis_hint("System update: this endpoint runs a command line "
                            "the operator configured. It is the only place "
                            "where an HTTP request reaches the shell, so who "
                            "may call it, and what it does when nothing is "
                            "configured, are both worth pinning.");

    TEST_STEP("Log in as the caller for this iteration");
    tsapi_session_init(&sess);
    switch (caller)
    {
        case SMOKE_CALLER_ANONYMOUS:
            sess_ptr = NULL;
            expect_status = 401;
            break;

        case SMOKE_CALLER_USER:
            CHECK_RC(tsapi_core_login_user(&sess));
            expect_status = 403;
            break;

        case SMOKE_CALLER_ADMIN:
            CHECK_RC(tsapi_core_login_admin(&sess));
            expect_status = 200;
            break;

        default:
            TEST_FAIL("Unknown caller value: %d", caller);
    }

    TEST_STEP("Ask the server to update itself");
    CHECK_RC(tsapi_http_post_form(sess_ptr, "/system/update", NULL, 0,
                                  &resp));
    RING("/system/update answered %d", resp.status);

    TEST_STEP("Check the caller got the treatment its role deserves");
    if (resp.status != expect_status)
    {
        RING("Response body: %s", resp.body.ptr);
        if (caller == SMOKE_CALLER_ADMIN)
        {
            TEST_VERDICT("The update endpoint refused an administrator");
        }
        TEST_VERDICT("The update endpoint did not refuse a caller without "
                     "the admin role");
    }

    if (caller != SMOKE_CALLER_ADMIN)
        TEST_SUCCESS;

    TEST_STEP("Check an unconfigured update is reported, not attempted");
    /*
     * The suite starts the server without an update command, so this is the
     * path every deployment sees before an operator configures one. It has
     * to come back as a plain refusal - not a crash, and above all not an
     * empty command line handed to the shell.
     */
    if (tsapi_json_bool(&resp, "succeeded", TRUE))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("The update endpoint reported success with no update "
                     "command configured");
    }

    if (tsapi_json_str(&resp, "error", value, sizeof(value)) != 0 ||
        value[0] == '\0')
    {
        TEST_VERDICT("The update endpoint refused without saying why");
    }
    RING("Refusal: %s", value);

    TEST_STEP("Check the server is still answering");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(NULL, "/is_logged_in", &resp));
    if (resp.status != 200)
        TEST_VERDICT("The server stopped answering after an update request");

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
