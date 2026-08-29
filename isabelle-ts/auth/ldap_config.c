/** @file
 * @brief Authentication Group
 *
 * Configuring a directory to sign people in against.
 *
 * No directory is contacted: what is checked here is what the server agrees
 * to store, which is the point at which a configuration that could never work
 * — or could work insecurely — is supposed to be refused.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "auth/ldap_config"

#include <stdio.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** A password for the service account; must never come back. */
#define BIND_PASSWORD "ts-service-account-password"

/** What the iteration checks. */
typedef enum ldap_scenario {
    LDAP_PLAINTEXT_REFUSED,   /**< ldap:// without saying so is refused */
    LDAP_PLAINTEXT_ALLOWED,   /**< …and accepted once it is said */
    LDAP_FILTER_WITHOUT_USER, /**< A filter that ignores what was typed */
    LDAP_NO_WAY_TO_FIND,      /**< Neither shape filled in */
    LDAP_ROUND_TRIP,          /**< Stored, read back, password not returned */
    LDAP_BLANK_KEEPS,         /**< A blank password box keeps the stored one */
    LDAP_NOT_A_PROVIDER,      /**< The directory is not offered as a button */
    LDAP_FORGET,              /**< Removing it switches it off */
} ldap_scenario;

#define LDAP_SCENARIO_LIST \
    { "plaintext_refused",   LDAP_PLAINTEXT_REFUSED   }, \
    { "plaintext_allowed",   LDAP_PLAINTEXT_ALLOWED   }, \
    { "filter_without_user", LDAP_FILTER_WITHOUT_USER }, \
    { "no_way_to_find",      LDAP_NO_WAY_TO_FIND      }, \
    { "round_trip",          LDAP_ROUND_TRIP          }, \
    { "blank_keeps",         LDAP_BLANK_KEEPS         }, \
    { "not_a_provider",      LDAP_NOT_A_PROVIDER      }, \
    { "forget",              LDAP_FORGET              }

/** A complete, secure configuration. */
#define GOOD_CONFIG \
    "{\"provider\":\"ldap\"," \
    "\"url\":\"ldaps://directory.ts.invalid\"," \
    "\"base_dn\":\"ou=people,dc=ts,dc=invalid\"," \
    "\"user_filter\":\"(uid=%u)\"," \
    "\"bind_dn\":\"cn=service,dc=ts,dc=invalid\"," \
    "\"bind_password\":\"" BIND_PASSWORD "\"}"

static void
forget_directory(tsapi_session *sess)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;

    (void)tsapi_http_post_json(sess, "/auth/config/forget",
                               "{\"provider\":\"ldap\"}", &resp);
    tsapi_http_resp_free(&resp);
}

/** Send a configuration and say whether the server took it. */
static te_bool
store(tsapi_session *sess, const char *json, tsapi_http_resp *resp)
{
    tsapi_http_resp_free(resp);
    CHECK_RC(tsapi_http_post_json(sess, "/auth/config", json, resp));
    return tsapi_json_bool(resp, "succeeded", FALSE);
}

int
main(int argc, char **argv)
{
    ldap_scenario   scenario;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(scenario, LDAP_SCENARIO_LIST);

    tsapi_evo_analysis_hint("Directory configuration. A configuration that "
                            "could never match anybody, or that would send "
                            "passwords in clear without anyone having said "
                            "so, is refused when it is saved rather than "
                            "when somebody first tries to sign in.");

    TEST_STEP("Log in as an administrator and start from nothing");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));
    forget_directory(&sess);

    switch (scenario)
    {
        case LDAP_PLAINTEXT_REFUSED:
            TEST_STEP("Store a directory reached over a plain connection");
            if (store(&sess,
                      "{\"provider\":\"ldap\","
                      "\"url\":\"ldap://directory.ts.invalid\","
                      "\"base_dn\":\"dc=ts,dc=invalid\","
                      "\"user_filter\":\"(uid=%u)\"}", &resp))
                TEST_VERDICT("A directory that sends passwords in clear was "
                             "accepted without anybody saying so");

            TEST_STEP("The refusal says what the objection is");
            if (!tsapi_http_body_has(&resp, "clear"))
            {
                ERROR("Answer: %s", resp.body.ptr);
                TEST_VERDICT("The refusal did not say why a plain connection "
                             "is a problem");
            }
            break;

        case LDAP_PLAINTEXT_ALLOWED:
            TEST_STEP("Store the same thing, with the network declared "
                      "trusted");
            if (!store(&sess,
                       "{\"provider\":\"ldap\","
                       "\"url\":\"ldap://directory.ts.invalid\","
                       "\"base_dn\":\"dc=ts,dc=invalid\","
                       "\"user_filter\":\"(uid=%u)\","
                       "\"allow_plaintext\":true}", &resp))
            {
                ERROR("Answer: %s", resp.body.ptr);
                TEST_VERDICT("A plain connection was refused even once it "
                             "had been asked for");
            }

            TEST_STEP("The decision is visible afterwards, not silent");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(&sess, "/auth/config", &resp));
            if (!tsapi_http_body_has(&resp, "\"allow_plaintext\":true"))
                TEST_VERDICT("The permission to use a plain connection was "
                             "not reported back");
            break;

        case LDAP_FILTER_WITHOUT_USER:
            TEST_STEP("Store a filter that ignores what was typed");
            if (store(&sess,
                      "{\"provider\":\"ldap\","
                      "\"url\":\"ldaps://directory.ts.invalid\","
                      "\"base_dn\":\"dc=ts,dc=invalid\","
                      "\"user_filter\":\"(objectClass=person)\"}", &resp))
                TEST_VERDICT("A filter that matches the same entry whatever "
                             "is typed was accepted");
            if (!tsapi_http_body_has(&resp, "%u"))
            {
                ERROR("Answer: %s", resp.body.ptr);
                TEST_VERDICT("The refusal did not say what the filter was "
                             "missing");
            }
            break;

        case LDAP_NO_WAY_TO_FIND:
            TEST_STEP("Store a directory with no way to find anybody in it");
            if (store(&sess,
                      "{\"provider\":\"ldap\","
                      "\"url\":\"ldaps://directory.ts.invalid\"}", &resp))
                TEST_VERDICT("A directory with neither a search nor a "
                             "template was accepted");
            break;

        case LDAP_ROUND_TRIP:
            TEST_STEP("Store a complete directory");
            if (!store(&sess, GOOD_CONFIG, &resp))
            {
                ERROR("Answer: %s", resp.body.ptr);
                TEST_VERDICT("A complete directory configuration was refused");
            }

            TEST_STEP("Read it back");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(&sess, "/auth/config", &resp));

            TEST_STEP("What is not a secret comes back");
            if (!tsapi_http_body_has(&resp, "ldaps://directory.ts.invalid") ||
                !tsapi_http_body_has(&resp, "ou=people,dc=ts,dc=invalid") ||
                !tsapi_http_body_has(&resp, "cn=service,dc=ts,dc=invalid"))
                TEST_VERDICT("A stored directory setting did not come back");

            TEST_STEP("The service account's password does not");
            if (tsapi_http_body_has(&resp, BIND_PASSWORD))
                TEST_VERDICT("The service account password was returned to a "
                             "caller");
            if (!tsapi_http_body_has(&resp, "\"has_secret\":true"))
                TEST_VERDICT("A stored service password was not acknowledged");
            if (!tsapi_http_body_has(&resp, "\"configured\":true"))
                TEST_VERDICT("A complete directory did not report itself "
                             "configured");
            break;

        case LDAP_BLANK_KEEPS:
            TEST_STEP("Store a complete directory");
            if (!store(&sess, GOOD_CONFIG, &resp))
                TEST_VERDICT("A complete directory configuration was refused");

            TEST_STEP("Save it again with the password box left empty");
            if (!store(&sess,
                       "{\"provider\":\"ldap\","
                       "\"url\":\"ldaps://directory.ts.invalid\","
                       "\"base_dn\":\"ou=other,dc=ts,dc=invalid\","
                       "\"user_filter\":\"(uid=%u)\","
                       "\"bind_dn\":\"cn=service,dc=ts,dc=invalid\","
                       "\"bind_password\":\"\"}", &resp))
            {
                ERROR("Answer: %s", resp.body.ptr);
                TEST_VERDICT("Saving with an empty password box was refused");
            }

            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(&sess, "/auth/config", &resp));

            TEST_STEP("The visible field changed");
            if (!tsapi_http_body_has(&resp, "ou=other,dc=ts,dc=invalid"))
                TEST_VERDICT("The saved base DN did not take effect");

            TEST_STEP("…and the password it was never shown survived");
            if (!tsapi_http_body_has(&resp, "\"has_secret\":true"))
                TEST_VERDICT("An empty password box erased the stored service "
                             "account password");
            break;

        case LDAP_NOT_A_PROVIDER:
            TEST_STEP("Store a complete directory");
            if (!store(&sess, GOOD_CONFIG, &resp))
                TEST_VERDICT("A complete directory configuration was refused");

            TEST_STEP("A login screen is not offered a button for it");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(NULL, "/auth/providers", &resp));
            RING("Providers: %s",
                 resp.body.ptr == NULL ? "(none)" : resp.body.ptr);
            if (tsapi_http_body_has(&resp, "ldap"))
                TEST_VERDICT("The directory was offered as something to be "
                             "redirected to");

            TEST_STEP("…and there is no flow to start with it");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(NULL, "/auth/ldap/start", &resp));
            if (resp.status != 404)
            {
                ERROR("Status: %d", resp.status);
                TEST_VERDICT("A directory could be used as a redirect "
                             "provider");
            }
            break;

        case LDAP_FORGET:
            TEST_STEP("Store a complete directory");
            if (!store(&sess, GOOD_CONFIG, &resp))
                TEST_VERDICT("A complete directory configuration was refused");

            TEST_STEP("Forget it");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_post_json(&sess, "/auth/config/forget",
                                          "{\"provider\":\"ldap\"}", &resp));
            if (!tsapi_json_bool(&resp, "succeeded", FALSE))
                TEST_VERDICT("Removing the directory failed");

            TEST_STEP("Nothing of it is left");
            tsapi_http_resp_free(&resp);
            CHECK_RC(tsapi_http_get(&sess, "/auth/config", &resp));
            if (tsapi_http_body_has(&resp, "directory.ts.invalid"))
                TEST_VERDICT("A removed directory was still configured");
            if (tsapi_http_body_has(&resp, "\"has_secret\":true"))
                TEST_VERDICT("A removed directory left its password behind");
            break;

        default:
            TEST_FAIL("Unknown scenario value: %d", scenario);
    }

    TEST_SUCCESS;

cleanup:

    /*
     * Left configured, a directory would be consulted by every later login
     * that the local check turns down - and this one points nowhere, so
     * each of them would wait for a connection that never arrives.
     */
    forget_directory(&sess);

    tsapi_http_resp_free(&resp);

    TEST_END;
}
