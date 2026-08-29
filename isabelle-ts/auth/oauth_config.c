/** @file
 * @brief Authentication Group
 *
 * Configuring an identity provider, and what the configuration gives back.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/oauth_config"

#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** A client id nobody could mistake for a real one. */
#define CLIENT_ID    "ts-1234.apps.googleusercontent.com"

/** The one after it, used to prove a save went through. */
#define CLIENT_ID_2  "ts-5678.apps.googleusercontent.com"

/** The value that must never come back out of the server. */
#define SECRET       "ts-GOCSPX-never-readable"

/** What the iteration checks. */
typedef enum cfg_scenario {
    CFG_ANONYMOUS,      /**< No session at all */
    CFG_NON_ADMIN,      /**< A signed-in caller who is not an administrator */
    CFG_EMPTY,          /**< What an unconfigured deployment reports */
    CFG_INCOMPLETE,     /**< A half-filled provider is refused, and says why */
    CFG_ROUND_TRIP,     /**< Store it, read it back, never see the secret */
    CFG_BLANK_KEEPS,    /**< A blank secret box leaves the stored one alone */
    CFG_FORGET,         /**< Removing it is how it is switched off */
    CFG_UNKNOWN,        /**< A provider this core does not have */
} cfg_scenario;

#define CFG_SCENARIO_LIST \
    { "anonymous",   CFG_ANONYMOUS   }, \
    { "non_admin",   CFG_NON_ADMIN   }, \
    { "empty",       CFG_EMPTY       }, \
    { "incomplete",  CFG_INCOMPLETE  }, \
    { "round_trip",  CFG_ROUND_TRIP  }, \
    { "blank_keeps", CFG_BLANK_KEEPS }, \
    { "forget",      CFG_FORGET      }, \
    { "unknown",     CFG_UNKNOWN     }

/** Ask the server to forget a provider, ignoring whether it had one. */
static void
forget(tsapi_session *sess, const char *provider)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    char            body[128];

    snprintf(body, sizeof(body), "{\"provider\":\"%s\"}", provider);
    if (tsapi_http_post_json(sess, "/auth/config/forget", body, &resp) == 0)
        RING("Forgetting %s answered %d", provider, resp.status);
    tsapi_http_resp_free(&resp);
}

int
main(int argc, char **argv)
{
    cfg_scenario    scenario;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    te_bool         configured = FALSE;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(scenario, CFG_SCENARIO_LIST);

    tsapi_evo_analysis_hint("Identity provider configuration. The rule that "
                            "matters is that a screen which is never shown a "
                            "client secret cannot erase one by being saved.");

    tsapi_session_init(&sess);

    TEST_STEP("Establish the caller for this iteration");
    switch (scenario)
    {
        case CFG_ANONYMOUS:
            break;

        case CFG_NON_ADMIN:
            CHECK_RC(tsapi_core_login_user(&sess));
            break;

        default:
            CHECK_RC(tsapi_core_login_admin(&sess));
            break;
    }

    if (scenario == CFG_ANONYMOUS || scenario == CFG_NON_ADMIN)
    {
        int expect = (scenario == CFG_ANONYMOUS) ? 401 : 403;

        TEST_STEP("Read the configuration without the right to");
        CHECK_RC(tsapi_http_get(&sess, "/auth/config", &resp));
        RING("/auth/config answered %d", resp.status);
        if (resp.status != expect)
            TEST_VERDICT("Configuration was readable by the wrong caller");

        TEST_STEP("Write it without the right to");
        tsapi_http_resp_free(&resp);
        CHECK_RC(tsapi_http_post_json(&sess, "/auth/config",
                                      "{\"provider\":\"google\","
                                      "\"client_id\":\"" CLIENT_ID "\","
                                      "\"client_secret\":\"" SECRET "\"}",
                                      &resp));
        RING("Writing it answered %d", resp.status);
        if (resp.status != expect)
            TEST_VERDICT("Configuration was writable by the wrong caller");

        TEST_STEP("…and that the write did not happen anyway");
        tsapi_http_resp_free(&resp);
        CHECK_RC(tsapi_http_get(NULL, "/auth/providers", &resp));
        if (tsapi_http_body_has(&resp, "google"))
            TEST_VERDICT("A refused write configured a provider");

        TEST_SUCCESS;
    }

    /* Everything below acts as an administrator, and starts from nothing. */
    forget(&sess, "google");

    switch (scenario)
    {
        case CFG_EMPTY:
            TEST_STEP("Read the configuration of a deployment with none");
            CHECK_RC(tsapi_http_get(&sess, "/auth/config", &resp));
            if (resp.status != 200)
                TEST_VERDICT("Administrator could not read the configuration");

            TEST_STEP("Both providers are described, neither is configured");
            if (!tsapi_http_body_has(&resp, "\"google\"") || !tsapi_http_body_has(&resp, "\"apple\""))
                TEST_VERDICT("A provider this core supports was not listed");
            if (tsapi_http_body_has(&resp, "\"configured\":true"))
                TEST_VERDICT("A provider reported itself configured with "
                             "nothing stored");
            if (tsapi_http_body_has(&resp, "\"has_secret\":true"))
                TEST_VERDICT("A secret was reported where none was stored");

            TEST_STEP("The address to register with the provider is offered");
            if (!tsapi_http_body_has(&resp, "effective_redirect_uri"))
                TEST_VERDICT("Configuration did not say where the provider "
                             "should return the browser");
            break;

        case CFG_INCOMPLETE:
            TEST_STEP("Store a provider with no secret");
            CHECK_RC(tsapi_http_post_json(&sess, "/auth/config",
                                          "{\"provider\":\"google\","
                                          "\"client_id\":\"" CLIENT_ID "\"}",
                                          &resp));
            if (tsapi_json_bool(&resp, "succeeded", FALSE))
                TEST_VERDICT("A provider missing its secret was stored");

            TEST_STEP("The refusal names what is missing");
            if (!tsapi_http_body_has(&resp, "client_secret"))
            {
                ERROR("Answer: %s", resp.body.ptr);
                TEST_VERDICT("Refusal did not say which field was missing");
            }

            TEST_STEP("…and nothing was stored");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(NULL, "/auth/providers", &resp));
            if (tsapi_http_body_has(&resp, "google"))
                TEST_VERDICT("A refused configuration was offered anyway");
            break;

        case CFG_ROUND_TRIP:
            TEST_STEP("Store a complete provider");
            CHECK_RC(tsapi_http_post_json(&sess, "/auth/config",
                                          "{\"provider\":\"google\","
                                          "\"client_id\":\"" CLIENT_ID "\","
                                          "\"client_secret\":\"" SECRET "\"}",
                                          &resp));
            if (!tsapi_json_bool(&resp, "succeeded", FALSE))
            {
                ERROR("Answer: %s", resp.body.ptr);
                TEST_VERDICT("A complete configuration was refused");
            }

            TEST_STEP("Read it back");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(&sess, "/auth/config", &resp));

            TEST_STEP("The client id comes back — it is public by nature");
            if (!tsapi_http_body_has(&resp, CLIENT_ID))
                TEST_VERDICT("Stored client id did not come back");

            TEST_STEP("The secret never does, and is only acknowledged");
            if (tsapi_http_body_has(&resp, SECRET))
                TEST_VERDICT("The client secret was returned to a caller");
            if (!tsapi_http_body_has(&resp, "\"has_secret\":true"))
                TEST_VERDICT("A stored secret was not acknowledged");
            if (!tsapi_http_body_has(&resp, "\"configured\":true"))
                TEST_VERDICT("A complete provider did not report itself "
                             "configured");
            break;

        case CFG_BLANK_KEEPS:
            TEST_STEP("Store a complete provider");
            CHECK_RC(tsapi_http_post_json(&sess, "/auth/config",
                                          "{\"provider\":\"google\","
                                          "\"client_id\":\"" CLIENT_ID "\","
                                          "\"client_secret\":\"" SECRET "\"}",
                                          &resp));
            if (!tsapi_json_bool(&resp, "succeeded", FALSE))
                TEST_VERDICT("A complete configuration was refused");

            TEST_STEP("Save it again with the secret box left empty");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_post_json(&sess, "/auth/config",
                                          "{\"provider\":\"google\","
                                          "\"client_id\":\"" CLIENT_ID_2 "\","
                                          "\"client_secret\":\"\"}",
                                          &resp));
            if (!tsapi_json_bool(&resp, "succeeded", FALSE))
            {
                ERROR("Answer: %s", resp.body.ptr);
                TEST_VERDICT("Saving a form with an empty secret box was "
                             "refused");
            }

            TEST_STEP("The visible field changed");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(&sess, "/auth/config", &resp));
            if (!tsapi_http_body_has(&resp, CLIENT_ID_2))
                TEST_VERDICT("The saved client id did not take effect");

            TEST_STEP("…and the secret it was never shown survived");
            if (!tsapi_http_body_has(&resp, "\"has_secret\":true"))
                TEST_VERDICT("An empty secret box erased the stored secret");
            if (!tsapi_http_body_has(&resp, "\"configured\":true"))
                TEST_VERDICT("The provider stopped being usable after a save "
                             "that changed nothing about its secret");
            break;

        case CFG_FORGET:
            TEST_STEP("Store a complete provider");
            CHECK_RC(tsapi_http_post_json(&sess, "/auth/config",
                                          "{\"provider\":\"google\","
                                          "\"client_id\":\"" CLIENT_ID "\","
                                          "\"client_secret\":\"" SECRET "\"}",
                                          &resp));
            if (!tsapi_json_bool(&resp, "succeeded", FALSE))
                TEST_VERDICT("A complete configuration was refused");

            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(NULL, "/auth/providers", &resp));
            configured = tsapi_http_body_has(&resp, "google");
            if (!configured)
                TEST_VERDICT("A configured provider was not offered");

            TEST_STEP("Forget it");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_post_json(&sess, "/auth/config/forget",
                                          "{\"provider\":\"google\"}", &resp));
            if (!tsapi_json_bool(&resp, "succeeded", FALSE))
                TEST_VERDICT("Removing a provider failed");

            TEST_STEP("It is gone, and no longer offered");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(NULL, "/auth/providers", &resp));
            if (tsapi_http_body_has(&resp, "google"))
                TEST_VERDICT("A removed provider was still offered");

            TEST_STEP("Forgetting it again is not an error");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_post_json(&sess, "/auth/config/forget",
                                          "{\"provider\":\"google\"}", &resp));
            if (!tsapi_json_bool(&resp, "succeeded", FALSE))
                TEST_VERDICT("Removing a provider that was already gone was "
                             "reported as a failure");
            break;

        case CFG_UNKNOWN:
            TEST_STEP("Configure a provider this core does not have");
            CHECK_RC(tsapi_http_post_json(&sess, "/auth/config",
                                          "{\"provider\":\"facebook\","
                                          "\"client_id\":\"x\","
                                          "\"client_secret\":\"y\"}", &resp));
            if (tsapi_json_bool(&resp, "succeeded", FALSE))
                TEST_VERDICT("An unknown provider was accepted");

            TEST_STEP("Start a flow with it");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(NULL, "/auth/facebook/start", &resp));
            if (resp.status != 404)
            {
                ERROR("Status: %d", resp.status);
                TEST_VERDICT("An unknown provider was not reported missing");
            }
            break;

        default:
            TEST_FAIL("Unknown scenario value: %d", scenario);
    }

    TEST_SUCCESS;

cleanup:

    /*
     * Left configured, a provider would change what every later test sees
     * from /auth/providers.
     */
    forget(&sess, "google");

    tsapi_http_resp_free(&resp);

    TEST_END;
}
