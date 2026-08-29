/** @file
 * @brief Authentication Group
 *
 * Starting a sign-in with an identity provider, and coming back from one.
 *
 * Nothing here talks to Google or Apple: the exchange with the provider is
 * theirs, and what this checks is our half of it — where the browser is sent,
 * what the state parameter is worth, and what happens when a callback arrives
 * that we did not start.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/oauth_flow"

#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

#define CLIENT_ID  "ts-1234.apps.googleusercontent.com"
#define SECRET     "ts-GOCSPX-never-readable"

/** What the iteration checks. */
typedef enum flow_scenario {
    FLOW_UNKNOWN_PROVIDER,  /**< A provider this core does not have */
    FLOW_UNCONFIGURED,      /**< A provider nobody set up */
    FLOW_START,             /**< Where a configured provider sends the browser */
    FLOW_NEXT_CONFINED,     /**< Where it does *not* send it afterwards */
    FLOW_STRAY_CALLBACK,    /**< A callback for a flow that never started */
    FLOW_STATE_ONCE,        /**< A state is worth one callback */
    FLOW_NO_COOKIE,         /**< A callback delivered to another browser */
    FLOW_DENIED,            /**< The provider reporting that the user said no */
} flow_scenario;

#define FLOW_SCENARIO_LIST \
    { "unknown_provider", FLOW_UNKNOWN_PROVIDER }, \
    { "unconfigured",     FLOW_UNCONFIGURED     }, \
    { "start",            FLOW_START            }, \
    { "next_confined",    FLOW_NEXT_CONFINED    }, \
    { "stray_callback",   FLOW_STRAY_CALLBACK   }, \
    { "state_once",       FLOW_STATE_ONCE       }, \
    { "no_cookie",        FLOW_NO_COOKIE        }, \
    { "denied",           FLOW_DENIED           }

static void
forget(tsapi_session *sess, const char *provider)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    char            body[128];

    snprintf(body, sizeof(body), "{\"provider\":\"%s\"}", provider);
    (void)tsapi_http_post_json(sess, "/auth/config/forget", body, &resp);
    tsapi_http_resp_free(&resp);
}

static void
configure_google(tsapi_session *sess)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;

    CHECK_RC(tsapi_http_post_json(sess, "/auth/config",
                                  "{\"provider\":\"google\","
                                  "\"client_id\":\"" CLIENT_ID "\","
                                  "\"client_secret\":\"" SECRET "\"}",
                                  &resp));
    if (!tsapi_json_bool(&resp, "succeeded", FALSE))
        TEST_FAIL("Could not configure a provider for the test: %s",
                  resp.body.ptr == NULL ? "(no answer)" : resp.body.ptr);
    tsapi_http_resp_free(&resp);
}

/** Pull one query parameter out of a URL. */
static te_bool
url_param(const char *url, const char *name, char *out, size_t len)
{
    char        needle[64];
    const char *at;
    const char *end;
    size_t      n;

    snprintf(needle, sizeof(needle), "%s=", name);
    at = strstr(url, needle);
    if (at == NULL)
        return FALSE;
    at += strlen(needle);
    end = strchr(at, '&');
    n = (end == NULL) ? strlen(at) : (size_t)(end - at);
    if (n >= len)
        n = len - 1;
    memcpy(out, at, n);
    out[n] = '\0';
    return TRUE;
}

/** Start a flow and hand back where it sends the browser. */
static void
start_flow(const char *next, char *location, size_t len,
           tsapi_session *browser)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    char            path[256];

    if (next == NULL)
        snprintf(path, sizeof(path), "/auth/google/start");
    else
        snprintf(path, sizeof(path), "/auth/google/start?next=%s", next);

    CHECK_RC(tsapi_http_get(browser, path, &resp));
    if (resp.status != 302)
        TEST_FAIL("Starting a sign-in answered %d, not a redirect",
                  resp.status);
    if (tsapi_http_header(&resp, "location", location, len) != 0)
        TEST_FAIL("A redirect came back without a Location");
    tsapi_http_resp_free(&resp);
}

int
main(int argc, char **argv)
{
    flow_scenario   scenario;
    tsapi_session   admin;
    tsapi_session   browser;
    tsapi_session   stranger;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    char            location[TSAPI_HEADER_LEN];
    char            state[TSAPI_VALUE_LEN];
    /* Big enough for the longest path plus a state of the full width
     * a value can have, which is what the compiler checks. */
    char            path[TSAPI_VALUE_LEN + 128];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(scenario, FLOW_SCENARIO_LIST);

    tsapi_evo_analysis_hint("The half of a provider sign-in that is ours: "
                            "where the browser is sent, that a state is "
                            "worth one callback, and that a callback "
                            "delivered to a browser that did not start the "
                            "flow signs nobody in.");

    tsapi_session_init(&admin);
    tsapi_session_init(&browser);
    tsapi_session_init(&stranger);

    TEST_STEP("Start from a deployment with nothing configured");
    CHECK_RC(tsapi_core_login_admin(&admin));
    forget(&admin, "google");

    switch (scenario)
    {
        case FLOW_UNKNOWN_PROVIDER:
            TEST_STEP("Ask for a provider this core does not have");
            CHECK_RC(tsapi_http_get(NULL, "/auth/nosuchprovider/start", &resp));
            if (resp.status != 404)
                TEST_VERDICT("An unknown provider did not answer 404");

            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(NULL, "/auth/nosuchprovider/callback?code=x",
                                    &resp));
            if (resp.status != 404)
                TEST_VERDICT("A callback for an unknown provider did not "
                             "answer 404");
            break;

        case FLOW_UNCONFIGURED:
            TEST_STEP("Start a sign-in with a provider nobody set up");
            CHECK_RC(tsapi_http_get(NULL, "/auth/google/start?next=/products",
                                    &resp));
            if (resp.status != 302)
                TEST_VERDICT("An unconfigured provider did not redirect back");

            CHECK_RC(tsapi_http_header(&resp, "location", location,
                                       sizeof(location)));
            RING("Location: %s", location);

            TEST_STEP("The browser goes back where it came from, told why");
            if (strstr(location, "accounts.google.com") != NULL)
                TEST_VERDICT("An unconfigured provider was contacted anyway");
            if (strstr(location, "auth_error=") == NULL)
                TEST_VERDICT("A refused sign-in did not say it had failed");
            if (strstr(location, "/products") == NULL)
                TEST_VERDICT("A refused sign-in lost where it was going");
            break;

        case FLOW_START:
            configure_google(&admin);

            TEST_STEP("Start a sign-in");
            CHECK_RC(tsapi_http_get(&browser, "/auth/google/start", &resp));
            if (resp.status != 302)
                TEST_VERDICT("Starting a sign-in did not redirect");
            CHECK_RC(tsapi_http_header(&resp, "location", location,
                                       sizeof(location)));
            RING("Location: %s", location);

            TEST_STEP("It goes to the provider, as an authorization request");
            if (strncmp(location, "https://accounts.google.com/", 27) != 0)
                TEST_VERDICT("A sign-in was not sent to the provider");
            if (strstr(location, "response_type=code") == NULL)
                TEST_VERDICT("The authorization request asked for no code");

            TEST_STEP("It names us, and is bound to this attempt");
            if (strstr(location, CLIENT_ID) == NULL)
                TEST_VERDICT("The authorization request did not name the "
                             "client it was configured with");
            if (!url_param(location, "state", state, sizeof(state)) ||
                strlen(state) < 16)
                TEST_VERDICT("The authorization request carried no usable "
                             "state");
            if (strstr(location, "nonce=") == NULL)
                TEST_VERDICT("The authorization request carried no nonce");
            if (strstr(location, "code_challenge_method=S256") == NULL)
                TEST_VERDICT("The authorization request carried no PKCE "
                             "challenge");

            TEST_STEP("The secret stays here");
            if (strstr(location, SECRET) != NULL)
                TEST_VERDICT("The client secret was put in a URL the browser "
                             "follows");

            TEST_STEP("The browser is given something to come back with");
            if (tsapi_session_cookie(&browser) == NULL ||
                strstr(tsapi_session_cookie(&browser), "isabelle-oauth") == NULL)
            {
                ERROR("Cookies: %s", tsapi_session_cookie(&browser));
                TEST_VERDICT("Starting a sign-in set no cookie to tie the "
                             "callback to this browser");
            }

            TEST_STEP("Two attempts are two different states");
            tsapi_http_resp_free(&resp);
            start_flow(NULL, location, sizeof(location), &browser);
            {
                char second[TSAPI_VALUE_LEN];

                if (!url_param(location, "state", second, sizeof(second)))
                    TEST_VERDICT("A second attempt carried no state");
                if (strcmp(state, second) == 0)
                    TEST_VERDICT("Two sign-ins were given the same state");
            }
            break;

        case FLOW_NEXT_CONFINED:
            configure_google(&admin);

            TEST_STEP("Ask to be sent somewhere else entirely afterwards");
            CHECK_RC(tsapi_http_get(&browser,
                                    "/auth/google/start?next=https%3A%2F%2F"
                                    "evil.example%2Ftake-me", &resp));
            if (resp.status != 302)
                TEST_VERDICT("Starting a sign-in did not redirect");
            CHECK_RC(tsapi_http_header(&resp, "location", location,
                                       sizeof(location)));
            if (!url_param(location, "state", state, sizeof(state)))
                TEST_VERDICT("The authorization request carried no state");

            TEST_STEP("Come back with a refusal, so the destination is used");
            tsapi_http_resp_free(&resp);
            snprintf(path, sizeof(path),
                     "/auth/google/callback?error=access_denied&state=%s",
                     state);
            CHECK_RC(tsapi_http_get(&browser, path, &resp));
            CHECK_RC(tsapi_http_header(&resp, "location", location,
                                       sizeof(location)));
            RING("Sent to: %s", location);

            TEST_STEP("The browser is not sent off this site");
            if (strstr(location, "evil.example") != NULL)
                TEST_VERDICT("A sign-in could send the browser anywhere it "
                             "was asked to");
            break;

        case FLOW_STRAY_CALLBACK:
            configure_google(&admin);

            TEST_STEP("Deliver a callback for a sign-in nobody started");
            CHECK_RC(tsapi_http_get(&browser,
                                    "/auth/google/callback?code=made-up&"
                                    "state=never-issued", &resp));
            if (resp.status != 302)
                TEST_VERDICT("A stray callback did not redirect");
            CHECK_RC(tsapi_http_header(&resp, "location", location,
                                       sizeof(location)));
            if (strstr(location, "auth_error=") == NULL)
                TEST_VERDICT("A stray callback was not reported as a failure");

            TEST_STEP("And it signed nobody in");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(&browser, "/is_logged_in", &resp));
            {
                uint64_t id = 0;

                (void)tsapi_json_u64(&resp, "id", &id);
                if (id != 0)
                    TEST_VERDICT("A stray callback established a session");
            }
            break;

        case FLOW_STATE_ONCE:
            configure_google(&admin);

            TEST_STEP("Start a sign-in and take its state");
            start_flow(NULL, location, sizeof(location), &browser);
            if (!url_param(location, "state", state, sizeof(state)))
                TEST_VERDICT("The authorization request carried no state");

            TEST_STEP("Spend it");
            snprintf(path, sizeof(path),
                     "/auth/google/callback?error=access_denied&state=%s",
                     state);
            CHECK_RC(tsapi_http_get(&browser, path, &resp));
            CHECK_RC(tsapi_http_header(&resp, "location", location,
                                       sizeof(location)));
            if (strstr(location, "auth_error=denied") == NULL)
            {
                ERROR("Location: %s", location);
                TEST_VERDICT("A refusal from the provider was not passed on");
            }

            TEST_STEP("Spend it again");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(&browser, path, &resp));
            CHECK_RC(tsapi_http_header(&resp, "location", location,
                                       sizeof(location)));
            RING("Second use: %s", location);
            if (strstr(location, "auth_error=denied") != NULL)
                TEST_VERDICT("A state was accepted twice");
            if (strstr(location, "auth_error=") == NULL)
                TEST_VERDICT("A replayed callback was not refused");
            break;

        case FLOW_NO_COOKIE:
            configure_google(&admin);

            TEST_STEP("Start a sign-in in one browser");
            start_flow(NULL, location, sizeof(location), &browser);
            if (!url_param(location, "state", state, sizeof(state)))
                TEST_VERDICT("The authorization request carried no state");

            /*
             * Carrying the provider's own refusal rather than a made-up
             * code, because that is what makes the answer tell us *which*
             * check turned it away. A callback the server accepts as this
             * browser's would be passed on as `denied`; one it does not is
             * turned away before the error is so much as looked at. A code
             * would not distinguish them - a made-up one fails at the token
             * endpoint, and the answer is the same `failed` either way.
             */
            TEST_STEP("Deliver its callback to a different one");
            snprintf(path, sizeof(path),
                     "/auth/google/callback?error=access_denied&state=%s",
                     state);
            CHECK_RC(tsapi_http_get(&stranger, path, &resp));
            CHECK_RC(tsapi_http_header(&resp, "location", location,
                                       sizeof(location)));
            RING("Sent to: %s", location);

            TEST_STEP("It is turned away before it is even read");
            if (strstr(location, "auth_error=") == NULL)
                TEST_VERDICT("A callback delivered to another browser was "
                             "not refused");
            if (strstr(location, "auth_error=denied") != NULL)
                TEST_VERDICT("A callback delivered to another browser was "
                             "acted on as if that browser had started the "
                             "sign-in");

            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(&stranger, "/is_logged_in", &resp));
            {
                uint64_t id = 0;

                (void)tsapi_json_u64(&resp, "id", &id);
                if (id != 0)
                    TEST_VERDICT("A callback signed in a browser that did "
                                 "not start the sign-in");
            }
            break;

        case FLOW_DENIED:
            configure_google(&admin);

            TEST_STEP("Start a sign-in, then report that the user said no");
            start_flow("/products", location, sizeof(location), &browser);
            if (!url_param(location, "state", state, sizeof(state)))
                TEST_VERDICT("The authorization request carried no state");

            snprintf(path, sizeof(path),
                     "/auth/google/callback?error=access_denied&state=%s",
                     state);
            CHECK_RC(tsapi_http_get(&browser, path, &resp));
            CHECK_RC(tsapi_http_header(&resp, "location", location,
                                       sizeof(location)));
            RING("Sent to: %s", location);

            TEST_STEP("The browser goes where it was going, told what "
                      "happened");
            if (strstr(location, "/products") == NULL)
                TEST_VERDICT("A declined sign-in lost where it was going");
            if (strstr(location, "auth_error=denied") == NULL)
                TEST_VERDICT("A declined sign-in was not reported as declined");
            break;

        default:
            TEST_FAIL("Unknown scenario value: %d", scenario);
    }

    TEST_SUCCESS;

cleanup:

    forget(&admin, "google");
    tsapi_http_resp_free(&resp);

    TEST_END;
}
