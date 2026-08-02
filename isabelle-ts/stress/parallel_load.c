/** @file
 * @brief Stress Group
 *
 * The item endpoints under sustained parallel load.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "stress/parallel_load"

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
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** State of one worker. */
typedef struct load_worker {
    pthread_t     thread;       /**< Thread running the loop */
    unsigned int  index;        /**< Position in the fleet */
    unsigned int  rounds;       /**< Rounds to run */
    tsapi_session sess;         /**< Own copy of the session */

    unsigned int  ops;          /**< Requests issued */
    unsigned int  failures;     /**< Requests that got no answer */
    unsigned int  server_errors;/**< Requests answered 5xx */
    unsigned int  wrong_item;   /**< Reads that returned somebody else's item */
    unsigned int  lost_item;    /**< Reads that returned nothing */
    double        latency_sum;  /**< Total creation latency, seconds */
    double        latency_min;  /**< Fastest creation, seconds */
    double        latency_max;  /**< Slowest creation, seconds */
} load_worker;

/**
 * Seconds between two points in time.
 *
 * @param from  Earlier point
 * @param to    Later point
 *
 * @return Difference in seconds.
 */
static double
load_elapsed(const struct timeval *from, const struct timeval *to)
{
    return (double)(to->tv_sec - from->tv_sec) +
           (double)(to->tv_usec - from->tv_usec) / 1e6;
}

/**
 * Create, read back and remove items in a loop.
 *
 * @param arg  Worker state
 *
 * @return @p arg, unused.
 */
static void *
load_run(void *arg)
{
    load_worker *worker = arg;
    unsigned int round;

    for (round = 0; round < worker->rounds; round++)
    {
        tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
        struct timeval  started;
        struct timeval  finished;
        char            body[160];
        char            name[64];
        uint64_t        id = UINT64_MAX;
        double          latency;

        snprintf(name, sizeof(name), "ts-load-%u-%u", worker->index, round);
        snprintf(body, sizeof(body), "{\"strs\":{\"name\":\"%s\"}}", name);

        gettimeofday(&started, NULL);
        worker->ops++;
        if (tsapi_core_item_add(&worker->sess, tsapi_core_collection(), body,
                                &id) != 0)
        {
            worker->failures++;
            continue;
        }
        gettimeofday(&finished, NULL);

        latency = load_elapsed(&started, &finished);
        worker->latency_sum += latency;
        if (worker->latency_min == 0.0 || latency < worker->latency_min)
            worker->latency_min = latency;
        if (latency > worker->latency_max)
            worker->latency_max = latency;

        /*
         * The identifier that came back is a promise that this worker's item
         * is stored under it. Reading it straight away is what turns that
         * promise into something checkable.
         */
        worker->ops++;
        if (tsapi_core_item_get(&worker->sess, tsapi_core_collection(), id,
                                &resp) != 0)
        {
            worker->failures++;
        }
        else if (resp.status >= 500)
        {
            worker->server_errors++;
        }
        else if (resp.status != 200)
        {
            worker->lost_item++;
        }
        else if (!tsapi_http_body_has(&resp, name))
        {
            worker->wrong_item++;
        }
        tsapi_http_resp_free(&resp);

        worker->ops++;
        if (tsapi_core_item_del(&worker->sess, tsapi_core_collection(),
                                id) != 0)
        {
            worker->failures++;
        }
    }

    return arg;
}

int
main(int argc, char **argv)
{
    tsapi_session sess;
    load_worker  *workers = NULL;
    unsigned int  count;
    unsigned int  rounds;
    unsigned int  started = 0;
    unsigned int  i;
    unsigned int  ops = 0;
    unsigned int  failures = 0;
    unsigned int  server_errors = 0;
    unsigned int  wrong_item = 0;
    unsigned int  lost_item = 0;
    unsigned int  creations = 0;
    double        latency_sum = 0.0;
    double        latency_min = 0.0;
    double        latency_max = 0.0;
    struct timeval wall_start;
    struct timeval wall_end;
    double        wall;
    size_t        leftover = 0;

    TEST_START;

    count = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_STRESS_WORKERS", "16"), NULL, 10);
    rounds = (unsigned int)strtoul(
        tsapi_core_env("TE_ISABELLE_STRESS_ROUNDS", "20"), NULL, 10);

    tsapi_evo_analysis_hint("Parallel load: many clients doing what one "
                            "client does, at the same time. The interesting "
                            "answer is not how fast it is but whether the "
                            "identifiers it hands out still mean anything "
                            "once they are handed out concurrently.");

    RING("%u workers, %u rounds each, %u requests in total", count, rounds,
         count * rounds * 3);

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&sess);
    CHECK_RC(tsapi_core_login_admin(&sess));

    TEST_STEP("Start the collection from empty");
    CHECK_RC(tsapi_core_collection_wipe(&sess, tsapi_core_collection(),
                                        NULL));

    TEST_STEP("Run the load");
    workers = TE_ALLOC(count * sizeof(*workers));
    gettimeofday(&wall_start, NULL);

    for (i = 0; i < count; i++)
    {
        memset(&workers[i], 0, sizeof(workers[i]));
        workers[i].index = i;
        workers[i].rounds = rounds;
        workers[i].sess = sess;

        if (pthread_create(&workers[i].thread, NULL, load_run,
                           &workers[i]) != 0)
        {
            break;
        }
        started++;
    }

    for (i = 0; i < started; i++)
        (void)pthread_join(workers[i].thread, NULL);

    gettimeofday(&wall_end, NULL);
    wall = load_elapsed(&wall_start, &wall_end);

    if (started != count)
        TEST_FAIL("Only %u of %u workers could be started", started, count);

    TEST_STEP("Collect what the workers saw");
    for (i = 0; i < count; i++)
    {
        ops += workers[i].ops;
        failures += workers[i].failures;
        server_errors += workers[i].server_errors;
        wrong_item += workers[i].wrong_item;
        lost_item += workers[i].lost_item;
        latency_sum += workers[i].latency_sum;
        creations += rounds - workers[i].failures;

        if (workers[i].latency_min > 0.0 &&
            (latency_min == 0.0 || workers[i].latency_min < latency_min))
        {
            latency_min = workers[i].latency_min;
        }
        if (workers[i].latency_max > latency_max)
            latency_max = workers[i].latency_max;
    }

    RING("%u requests in %.2f s: %u without an answer, %u server errors, "
         "%u reads of the wrong item, %u reads of nothing", ops, wall,
         failures, server_errors, wrong_item, lost_item);

    TEST_STEP("Record the measurements");
    CHECK_RC(te_mi_log_meas(
        "isabelle-ts",
        TE_MI_MEAS_V(
            TE_MI_MEAS(THROUGHPUT, "requests", SINGLE,
                       wall > 0.0 ? (double)ops / wall : 0.0, PLAIN),
            TE_MI_MEAS(LATENCY, "create", MIN, latency_min, PLAIN),
            TE_MI_MEAS(LATENCY, "create", MEAN,
                       creations > 0 ? latency_sum / creations : 0.0, PLAIN),
            TE_MI_MEAS(LATENCY, "create", MAX, latency_max, PLAIN)),
        TE_MI_MEAS_KEYS({"workers", "parallel"}),
        TE_MI_COMMENTS({"tool", "isabelle-ts stress/parallel_load"})));

    TEST_STEP("Check every request was answered");
    if (failures > 0)
    {
        ERROR("%u requests got no answer", failures);
        ERROR_VERDICT("Requests went unanswered under parallel load");
    }
    if (server_errors > 0)
    {
        ERROR("%u requests were answered 5xx", server_errors);
        ERROR_VERDICT("Requests were answered with a server error under "
                      "parallel load");
    }

    TEST_STEP("Check every identifier meant what it said");
    /*
     * Known issue. Identifiers are allocated from a counter read outside the
     * lock that guards the write, so under load the same one is handed to
     * several writers. A client that creates an item and reads it back at
     * once then finds somebody else's data - or nothing at all, because the
     * item it was promised was overwritten before it could look.
     */
    if (wrong_item > 0)
    {
        ERROR("%u reads returned an item written by another worker",
              wrong_item);
        ERROR_VERDICT("An item read back straight after creation held "
                      "somebody else's data");
    }
    if (lost_item > 0)
    {
        ERROR("%u reads found nothing under an identifier the server had "
              "just returned", lost_item);
        ERROR_VERDICT("An item was gone from the store straight after its "
                      "creation was confirmed");
    }

    TEST_STEP("Check the collection is empty again");
    CHECK_RC(tsapi_core_collection_wipe(&sess, tsapi_core_collection(),
                                        &leftover));
    if (leftover > 0)
    {
        ERROR("%zu items survived the deletions that were meant to remove "
              "them", leftover);
        ERROR_VERDICT("Items survived the removals that confirmed them");
    }

    if (failures > 0 || server_errors > 0 || wrong_item > 0 ||
        lost_item > 0 || leftover > 0)
    {
        TEST_STOP;
    }

    TEST_SUCCESS;

cleanup:

    free(workers);
    (void)tsapi_core_collection_wipe(&sess, tsapi_core_collection(), NULL);

    TEST_END;
}
