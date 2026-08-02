/** @file
 * @brief Stress Group
 *
 * Logins in bulk, against an account that keeps changing underneath them.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "stress/session_churn"

#include <inttypes.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_mi_log.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Login of the account the workers hammer. */
#define CHURN_LOGIN "tschurn"

/** E-mail of that account. */
#define CHURN_EMAIL CHURN_LOGIN "@isabelle.test"

/** State of one worker. */
typedef struct churn_worker {
    pthread_t     thread;       /**< Thread running the loop */
    unsigned int  rounds;       /**< Rounds to run */
    unsigned int  logins;       /**< Successful logins */
    unsigned int  refusals;     /**< Logins the server refused */
    unsigned int  failures;     /**< Requests that got no answer */
    unsigned int  wrong_identity; /**< Sessions naming another account */
    unsigned int  stale_role;   /**< Sessions carrying a revoked role */
} churn_worker;

/**
 * Log in, look at the session, log out, over and over.
 *
 * @param arg  Worker state
 *
 * @return @p arg, unused.
 */
static void *
churn_run(void *arg)
{
    churn_worker *worker = arg;
    unsigned int  round;

    for (round = 0; round < worker->rounds; round++)
    {
        tsapi_session   sess;
        tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
        char            value[TSAPI_VALUE_LEN];
        te_bool         succeeded = FALSE;

        tsapi_session_init(&sess);

        if (tsapi_core_login(&sess, CHURN_LOGIN, tsapi_core_user_password(),
                             &succeeded, NULL, 0) != 0)
        {
            worker->failures++;
            continue;
        }

        if (!succeeded)
        {
            worker->refusals++;
            continue;
        }
        worker->logins++;

        if (tsapi_http_get(&sess, "/is_logged_in", &resp) != 0)
        {
            worker->failures++;
            tsapi_http_resp_free(&resp);
            continue;
        }

        /*
         * Whatever the account's roles are at this instant, the session must
         * name the account that authenticated - a login under load must not
         * come back as somebody else.
         */
        if (tsapi_json_str(&resp, "username", value, sizeof(value)) != 0 ||
            strcmp(value, CHURN_EMAIL) != 0)
        {
            worker->wrong_identity++;
        }

        tsapi_http_resp_free(&resp);

        if (tsapi_core_logout(&sess) != 0)
            worker->failures++;
    }

    return arg;
}

int
main(int argc, char **argv)
{
    tsapi_session   admin;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    churn_worker   *workers = NULL;
    unsigned int    count;
    unsigned int    rounds;
    unsigned int    started = 0;
    unsigned int    i;
    unsigned int    logins = 0;
    unsigned int    refusals = 0;
    unsigned int    failures = 0;
    unsigned int    wrong_identity = 0;
    unsigned int    flips = 0;
    unsigned int    stale_role = 0;
    uint64_t        id = UINT64_MAX;
    te_bool         created = FALSE;
    struct timeval  started_at;
    struct timeval  finished_at;
    double          wall;

    TEST_START;

    count = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_STRESS_WORKERS", "16"), NULL, 10);
    rounds = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_STRESS_ROUNDS", "20"), NULL, 10);

    tsapi_evo_analysis_hint("Session churn: accounts are read through a "
                            "short-lived cache that a write to the account "
                            "collection is supposed to clear. Granting and "
                            "revoking a role while logins are in flight is "
                            "the way to find out whether it really does.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&admin);
    CHECK_RC(tsapi_core_login_admin(&admin));

    TEST_STEP("Provision the account the workers will hammer");
    CHECK_RC(tsapi_core_user_add(&admin, CHURN_LOGIN, CHURN_EMAIL,
                                 "{\"role_is_active\":true}", &id));
    created = TRUE;

    TEST_STEP("Run the logins while the account changes underneath them");
    workers = TE_ALLOC(count * sizeof(*workers));
    gettimeofday(&started_at, NULL);

    for (i = 0; i < count; i++)
    {
        memset(&workers[i], 0, sizeof(workers[i]));
        workers[i].rounds = rounds;

        if (pthread_create(&workers[i].thread, NULL, churn_run,
                           &workers[i]) != 0)
        {
            break;
        }
        started++;
    }

    /*
     * Grant and revoke the administrator role while the logins run. After a
     * revocation the next session must not carry the role: the cache the
     * lookup goes through is cleared by the write that revoked it.
     */
    for (i = 0; i < rounds; i++)
    {
        tsapi_session probe;
        char          body[128];

        snprintf(body, sizeof(body), "{\"bools\":{\"role_is_admin\":%s}}",
                 (i % 2 == 0) ? "true" : "false");
        if (tsapi_core_item_edit(&admin, "user", id, body, TRUE) != 0)
        {
            ERROR("Could not change the role of the account");
            break;
        }
        flips++;

        tsapi_session_init(&probe);
        if (tsapi_core_login(&probe, CHURN_LOGIN, tsapi_core_user_password(),
                             NULL, NULL, 0) != 0)
        {
            continue;
        }

        tsapi_http_resp_free(&resp);
        if (tsapi_http_get(&probe, "/is_logged_in", &resp) != 0)
            continue;

        if (tsapi_json_array_has(&resp, "role", "admin") != (i % 2 == 0))
        {
            RING("Round %u: the session shows the role as %s", i,
                 (i % 2 == 0) ? "revoked" : "granted");
            stale_role++;
        }
    }

    for (i = 0; i < started; i++)
        (void)pthread_join(workers[i].thread, NULL);

    gettimeofday(&finished_at, NULL);
    wall = (double)(finished_at.tv_sec - started_at.tv_sec) +
           (double)(finished_at.tv_usec - started_at.tv_usec) / 1e6;

    if (started != count)
        TEST_FAIL("Only %u of %u workers could be started", started, count);

    TEST_STEP("Collect what the workers saw");
    for (i = 0; i < count; i++)
    {
        logins += workers[i].logins;
        refusals += workers[i].refusals;
        failures += workers[i].failures;
        wrong_identity += workers[i].wrong_identity;
    }

    RING("%u logins in %.2f s: %u refused, %u unanswered, %u sessions naming "
         "another account; %u role changes, %u of them seen stale", logins,
         wall, refusals, failures, wrong_identity, flips, stale_role);

    TEST_STEP("Record the measurements");
    CHECK_RC(te_mi_log_meas(
        "isabelle-ts",
        TE_MI_MEAS_V(
            TE_MI_MEAS(THROUGHPUT, "logins", SINGLE,
                       wall > 0.0 ? (double)logins / wall : 0.0, PLAIN),
            TE_MI_MEAS(TIME, "duration", SINGLE, wall, PLAIN)),
        TE_MI_MEAS_KEYS({"workers", "churn"}),
        TE_MI_COMMENTS({"tool", "isabelle-ts stress/session_churn"})));

    TEST_STEP("Check the logins held up");
    if (failures > 0)
        ERROR_VERDICT("Logins went unanswered under load");
    if (refusals > 0)
    {
        ERROR("%u logins with correct credentials were refused", refusals);
        ERROR_VERDICT("Correct credentials were refused under load");
    }
    if (wrong_identity > 0)
        ERROR_VERDICT("A session named an account other than the one that "
                      "authenticated");

    TEST_STEP("Check a role change is visible to the next login");
    if (stale_role > 0)
    {
        ERROR("%u of %u role changes were not visible to the session that "
              "followed them", stale_role, flips);
        ERROR_VERDICT("A role change was not visible to the session that "
                      "followed it");
    }

    if (failures > 0 || refusals > 0 || wrong_identity > 0 || stale_role > 0)
        TEST_STOP;

    TEST_SUCCESS;

cleanup:

    free(workers);
    tsapi_http_resp_free(&resp);

    if (created)
        (void)tsapi_core_user_del(&admin, id);

    TEST_END;
}
