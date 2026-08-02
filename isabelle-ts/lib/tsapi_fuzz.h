/** @file
 * @brief TS API - Adversarial sweeps
 *
 * Hostile input corpus and the bookkeeping that turns a long sweep into a
 * short verdict list.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#ifndef __TSAPI_FUZZ_H__
#define __TSAPI_FUZZ_H__

#include "te_config.h"
#include "te_defs.h"
#include "te_errno.h"
#include "te_string.h"

#include "tsapi_http.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup tsapi_fuzz Adversarial sweep API
 * @ingroup isabelle_ts
 * @{
 *
 * @brief Throwing a lot of bad input at an endpoint and reporting what broke.
 *
 * A sweep issues hundreds of requests, and a test that stopped at the first
 * one would report a single symptom and hide the rest. So a sweep keeps
 * going and classifies every answer instead: each distinct way the server
 * can misbehave is a class, each class is reported once, with the first case
 * that triggered it, and the test fails at the end if any class fired.
 *
 * The corpus is deterministic by default. The seed comes from
 * @c TE_ISABELLE_FUZZ_SEED and the number of generated cases from
 * @c TE_ISABELLE_FUZZ_CASES, so a run reproduces the previous one exactly
 * and the expected verdict list in the TRC database means something. Change
 * the seed to go hunting; anything new shows up as an unexpected verdict.
 */

/** Ways the server can answer badly. */
typedef enum tsapi_fuzz_class {
    TSAPI_FUZZ_NO_ANSWER,       /**< Connection closed with no response */
    TSAPI_FUZZ_SERVER_ERROR,    /**< Answered 5xx */
    TSAPI_FUZZ_ACCEPTED,        /**< Accepted input it had to refuse */
    TSAPI_FUZZ_STRANGE_STATUS,  /**< Answered something unaccountable */
    TSAPI_FUZZ_DEAD,            /**< Stopped answering altogether */
    TSAPI_FUZZ_CLASS_MAX,       /**< Number of classes */
} tsapi_fuzz_class;

/** Longest case description kept for the report. */
#define TSAPI_FUZZ_CASE_LEN 512

/** What a sweep saw. */
typedef struct tsapi_fuzz_stats {
    unsigned int cases;                             /**< Requests issued */
    unsigned int answered;                          /**< Requests answered */
    unsigned int status[6];                         /**< Answers by 1xx..5xx */
    unsigned int hits[TSAPI_FUZZ_CLASS_MAX];        /**< Hits per class */
    char         first[TSAPI_FUZZ_CLASS_MAX]
                      [TSAPI_FUZZ_CASE_LEN];        /**< First case per class */
} tsapi_fuzz_stats;

/**
 * Start a sweep.
 *
 * Also seeds the generator, so the corpus is the same on every run unless
 * the seed is overridden.
 *
 * @param[out] stats  Bookkeeping to initialize
 */
extern void tsapi_fuzz_begin(tsapi_fuzz_stats *stats);

/**
 * Number of hostile values the corpus holds.
 *
 * @return Number of values.
 */
extern unsigned int tsapi_fuzz_value_count(void);

/**
 * One hostile value of the corpus.
 *
 * The values are the shapes that break parsers: empty and overlong strings,
 * numbers outside every range, broken percent-encoding, quoting and
 * structural characters, and text that means something to a query language.
 *
 * @param index  Position in the corpus, taken modulo its size
 *
 * @return Value, valid until the process exits.
 */
extern const char *tsapi_fuzz_value(unsigned int index);

/**
 * Build a random hostile value.
 *
 * @param[out] out  String the value is appended to
 * @param[in]  len  Length to generate
 *
 * @return Status code.
 */
extern te_errno tsapi_fuzz_random(te_string *out, size_t len);

/**
 * Judge one answer and record what it says about the server.
 *
 * @param[in,out] stats     Bookkeeping
 * @param[in]     rc        Result of the request itself
 * @param[in]     resp      Response, if there was one
 * @param[in]     accepted  Whether a success answer would be a defect
 * @param[in]     desc      Description of the case, for the report
 */
extern void tsapi_fuzz_judge(tsapi_fuzz_stats *stats, te_errno rc,
                             const tsapi_http_resp *resp, te_bool accepted,
                             const char *desc);

/**
 * Check the server still answers, and record it if it does not.
 *
 * @param[in,out] stats  Bookkeeping
 *
 * @return @c TRUE while the server is alive.
 */
extern te_bool tsapi_fuzz_alive(tsapi_fuzz_stats *stats);

/**
 * Report what the sweep found.
 *
 * Emits one verdict per class that fired, logs the counters, and says
 * whether the test should fail.
 *
 * @param[in] stats  Bookkeeping
 *
 * @return @c TRUE when nothing misbehaved.
 */
extern te_bool tsapi_fuzz_report(const tsapi_fuzz_stats *stats);

/** @} */ /* end of tsapi_fuzz */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* !__TSAPI_FUZZ_H__ */
