/** @file
 * @brief TS API - the store behind the server under test
 *
 * What the server keeps, read the way an operator would read it: from the
 * files of a file store, or from the database of a Mongo store, on the test
 * agent - not through the server's own endpoints.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author midair <midair@localhost>
 */

#ifndef __TSAPI_STORE_H__
#define __TSAPI_STORE_H__

#include <stdint.h>
#include <stddef.h>

#include "te_defs.h"
#include "te_errno.h"
#include "tsapi_http.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Read the one-time code stored for an account from the store.
 *
 * A file store is read with a file read on the agent; a Mongo store is
 * queried with @c mongosh run as a job on the agent.
 *
 * @param[in]  id        Account identifier
 * @param[out] code      Buffer for the code (empty when none is stored)
 * @param[in]  len       Size of @p code
 * @param[out] attempts  Failed attempts counted so far (may be @c NULL)
 *
 * @return Status code, @c TE_ENOENT when no store can be reached.
 */
extern te_errno tsapi_store_user_otp(uint64_t id, char *code, size_t len,
                                     uint64_t *attempts);

/**
 * Milliseconds on a monotonic clock, for measuring gaps inside a test.
 *
 * @return Milliseconds.
 */
extern uint64_t tsapi_now_ms(void);

/**
 * Find a field whose name contains a credential word.
 *
 * Looks through every key in a JSON body for one that contains
 * @c password, @c passwd, @c secret, @c token, @c salt, @c otp,
 * @c api_key, @c apikey or @c credential, case-insensitively.
 *
 * @param[in]  resp  Response
 * @param[out] key   Buffer for the first such key (may be @c NULL)
 * @param[in]  len   Size of @p key
 *
 * @return @c TRUE when such a key is present.
 */
extern te_bool tsapi_http_credential_key(const tsapi_http_resp *resp,
                                         char *key, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* __TSAPI_STORE_H__ */
