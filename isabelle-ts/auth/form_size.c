/** @file
 * @brief Authentication Group
 *
 * How much of a body the server takes from a caller it does not know.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/form_size"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_alloc.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/**
 * Size of the field.
 *
 * Far more than a name or a password can be, and far less than the payload
 * limit the suite starts the server with.
 */
#define AUTH_FIELD_LEN (256 * 1024)

/** Endpoint the iteration posts to. */
typedef enum auth_form {
    AUTH_FORM_LOGIN,        /**< @c /login */
    AUTH_FORM_GEN_OTP,      /**< @c /gen_otp */
    AUTH_FORM_REGISTER,     /**< @c /register */
} auth_form;

#define AUTH_FORM_LIST \
    { "login",    AUTH_FORM_LOGIN    }, \
    { "gen_otp",  AUTH_FORM_GEN_OTP  }, \
    { "register", AUTH_FORM_REGISTER }

int
main(int argc, char **argv)
{
    auth_form        form;
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field field = { "username", NULL };
    const char      *path = NULL;
    char            *filler = NULL;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(form, AUTH_FORM_LIST);

    tsapi_evo_analysis_hint("Forms open to anybody: these are read into "
                            "memory before the caller is known. The payload "
                            "limit is sized for uploads, so applying it here "
                            "lets a stranger hold that much memory with "
                            "every connection.");

    switch (form)
    {
        case AUTH_FORM_LOGIN:
            path = "/login";
            break;

        case AUTH_FORM_GEN_OTP:
            path = "/gen_otp";
            break;

        case AUTH_FORM_REGISTER:
            path = "/register";
            field.name = "login";
            break;

        default:
            TEST_FAIL("Unknown form value: %d", form);
    }

    TEST_STEP("Post a field far larger than the form can need");
    filler = TE_ALLOC(AUTH_FIELD_LEN + 1);
    memset(filler, 'x', AUTH_FIELD_LEN);
    field.value = filler;
    CHECK_RC(tsapi_http_post_form(NULL, path, &field, 1, &resp));
    RING("%s answered %d", path, resp.status);

    TEST_STEP("Check it was refused for its size");
    if (resp.status != 413)
    {
        ERROR("%s answered %d, expected 413", path, resp.status);
        TEST_VERDICT("A stranger's form was read far past any size it can "
                     "need");
    }

    TEST_SUCCESS;

cleanup:

    free(filler);
    tsapi_http_resp_free(&resp);

    TEST_END;
}
