/** @file
 * @brief Authentication Group
 *
 * The session cookie: its attributes, and what happens when it is altered.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/cookie"

#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** What the iteration does to the cookie. */
typedef enum auth_cookie_mode {
    AUTH_COOKIE_ATTRIBUTES, /**< Leave it alone, inspect the attributes */
    AUTH_COOKIE_TAMPERED,   /**< Change a byte of the value */
    AUTH_COOKIE_TRUNCATED,  /**< Cut the value short */
    AUTH_COOKIE_FOREIGN,    /**< Replace it with a value of our own making */
} auth_cookie_mode;

#define AUTH_COOKIE_MODE_LIST \
    { "attributes", AUTH_COOKIE_ATTRIBUTES }, \
    { "tampered",   AUTH_COOKIE_TAMPERED   }, \
    { "truncated",  AUTH_COOKIE_TRUNCATED  }, \
    { "foreign",    AUTH_COOKIE_FOREIGN    }

int
main(int argc, char **argv)
{
    auth_cookie_mode mode;
    tsapi_session    sess;
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field field[2];
    char             jar[TSAPI_COOKIE_LEN];
    char             probe[256];
    size_t           len;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(mode, AUTH_COOKIE_MODE_LIST);

    tsapi_evo_analysis_hint("Session cookie: it is the whole credential, so "
                            "it has to be marked as unreadable by scripts "
                            "and has to be rejected the moment a single byte "
                            "of it no longer matches its signature.");

    snprintf(probe, sizeof(probe), "/itm/list?collection=%s&sort_key=id",
             tsapi_core_collection());

    TEST_STEP("Log in and capture the cookie the server set");
    tsapi_session_init(&sess);

    field[0].name = "username";
    field[0].value = tsapi_core_user_login();
    field[1].name = "password";
    field[1].value = tsapi_core_user_password();
    CHECK_RC(tsapi_http_post_form(&sess, "/login", field, TE_ARRAY_LEN(field),
                                  &resp));
    if (resp.status != 200 || !tsapi_json_bool(&resp, "succeeded", FALSE))
        TEST_VERDICT("Seeded regular user cannot log in");

    if (mode == AUTH_COOKIE_ATTRIBUTES)
    {
        char header[TSAPI_HEADER_LEN];

        TEST_STEP("Check the attributes the cookie carries");
        if (tsapi_http_header(&resp, "Set-Cookie", header,
                              sizeof(header)) != 0)
        {
            TEST_VERDICT("Login answered without setting a cookie");
        }
        RING("Set-Cookie: %s", header);

        if (strstr(header, "HttpOnly") == NULL)
        {
            TEST_VERDICT("Session cookie is not marked HttpOnly, so page "
                         "scripts can read the session");
        }
        if (strstr(header, "SameSite") == NULL)
        {
            TEST_VERDICT("Session cookie carries no SameSite attribute, so "
                         "another site can make requests with it");
        }

        TEST_STEP("Check the cookie does not carry the identity in clear");
        if (strstr(header, tsapi_core_user_email()) != NULL ||
            strstr(header, tsapi_core_user_login()) != NULL)
        {
            TEST_VERDICT("Session cookie carries the account name in clear");
        }

        TEST_SUCCESS;
    }

    TEST_STEP("Check the captured cookie works before it is altered");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&sess, probe, &resp));
    if (resp.status != 200)
    {
        ERROR("%s answered %d", probe, resp.status);
        TEST_VERDICT("A freshly issued session cookie was not accepted");
    }

    TEST_STEP("Alter the cookie");
    snprintf(jar, sizeof(jar), "%s", tsapi_session_cookie(&sess));
    len = strlen(jar);
    if (len < 8)
        TEST_FAIL("Captured cookie is too short to alter: '%s'", jar);

    switch (mode)
    {
        case AUTH_COOKIE_TAMPERED:
            /* Flip one character in the middle of the value. */
            jar[len / 2] = (jar[len / 2] == 'A') ? 'B' : 'A';
            break;

        case AUTH_COOKIE_TRUNCATED:
            jar[len - 4] = '\0';
            break;

        case AUTH_COOKIE_FOREIGN:
        {
            char *eq = strchr(jar, '=');

            if (eq == NULL)
                TEST_FAIL("Captured cookie has no value: '%s'", jar);
            snprintf(eq + 1, sizeof(jar) - (size_t)(eq + 1 - jar),
                     "forged-session-value");
            break;
        }

        default:
            TEST_FAIL("Unknown mode value: %d", mode);
    }
    tsapi_session_set_cookie(&sess, jar);

    TEST_STEP("Check the altered cookie is refused");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_http_get(&sess, probe, &resp));
    RING("%s answered %d", probe, resp.status);
    if (resp.status != 401)
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("An altered session cookie was accepted");
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
