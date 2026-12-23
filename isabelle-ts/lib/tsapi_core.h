/** @file
 * @brief TS API - Isabelle Core helpers
 *
 * Access to the server under test: where it lives, which accounts it was
 * seeded with, and the request patterns its API expects.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#ifndef __TSAPI_CORE_H__
#define __TSAPI_CORE_H__

#include <sys/socket.h>

#include "te_config.h"
#include "te_defs.h"
#include "te_errno.h"

#include "tsapi_http.h"
#include "tsapi_compat.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup tsapi_core Isabelle Core API
 * @ingroup isabelle_ts
 * @{
 *
 * @brief Where the server under test is and how to drive it.
 *
 * The server is started outside the Tester - see @c scripts/sut.sh - and the
 * tests are told about it through the environment:
 *
 * | Variable                     | Meaning                              |
 * |------------------------------|--------------------------------------|
 * | @c TE_ISABELLE_URL           | Base URL, e.g. http://127.0.0.1:8099 |
 * | @c TE_ISABELLE_ADMIN_LOGIN   | Login of the seeded admin account     |
 * | @c TE_ISABELLE_ADMIN_EMAIL   | E-mail of the seeded admin account    |
 * | @c TE_ISABELLE_ADMIN_PASSWORD| Password of the seeded admin account  |
 * | @c TE_ISABELLE_USER_LOGIN    | Login of the seeded non-admin account |
 * | @c TE_ISABELLE_USER_EMAIL    | E-mail of the seeded non-admin account|
 * | @c TE_ISABELLE_USER_PASSWORD | Password of the seeded non-admin      |
 * | @c TE_ISABELLE_INACTIVE_LOGIN| Login of the seeded inactive account  |
 * | @c TE_ISABELLE_COLLECTION    | Collection the item tests write to    |
 * | @c TE_ISABELLE_ALLOWED_ORIGIN| Origin derived from @c --pub-url      |
 * | @c TE_ISABELLE_EXTRA_ORIGIN  | Origin passed via @c --cors-origin    |
 * | @c TE_ISABELLE_DENIED_ORIGIN | Origin that must not be allowed       |
 *
 * Every variable has a default matching what @c scripts/sut.sh seeds, so a
 * test run against a locally started server needs no configuration at all.
 */

/** Value of a JSON field that is long enough for any answer we inspect. */
#define TSAPI_VALUE_LEN 512

/**
 * Base URL of the server under test.
 *
 * @return URL string, valid until the process exits.
 */
extern const char *tsapi_core_url(void);

/**
 * Host name of the server under test.
 *
 * @return Host string, valid until the process exits.
 */
extern const char *tsapi_core_host(void);

/**
 * TCP port of the server under test.
 *
 * @return Port number.
 */
extern uint16_t tsapi_core_port(void);

/**
 * Value of a suite configuration variable.
 *
 * @param name  Environment variable name
 * @param dflt  Value to return when the variable is unset or empty
 *
 * @return Configured value.
 */
extern const char *tsapi_core_env(const char *name, const char *dflt);

/** @return Login of the seeded administrator. */
extern const char *tsapi_core_admin_login(void);
/** @return E-mail of the seeded administrator. */
extern const char *tsapi_core_admin_email(void);
/** @return Password of the seeded administrator. */
extern const char *tsapi_core_admin_password(void);
/** @return Login of the seeded regular user. */
extern const char *tsapi_core_user_login(void);
/** @return E-mail of the seeded regular user. */
extern const char *tsapi_core_user_email(void);
/** @return Password of the seeded regular user. */
extern const char *tsapi_core_user_password(void);
/** @return Login of the seeded inactive account. */
extern const char *tsapi_core_inactive_login(void);
/** @return Collection the item tests create their items in. */
extern const char *tsapi_core_collection(void);

/**
 * Wait until the server answers requests.
 *
 * @param timeout_s  How long to wait, seconds
 *
 * @return Status code, @c TE_ETIMEDOUT if the server stayed silent.
 */
extern te_errno tsapi_core_wait_ready(unsigned int timeout_s);

/**
 * Log in.
 *
 * A rejected login is not an error: the caller gets @p succeeded set to
 * @c FALSE and the server's message in @p error, which is exactly what the
 * negative authentication iterations check.
 *
 * @param[in,out] sess       Session that receives the cookie
 * @param[in]     user       Login or e-mail
 * @param[in]     password   Password or one-time code
 * @param[out]    succeeded  Whether the server accepted the credentials
 *                           (may be @c NULL)
 * @param[out]    error      Buffer for the server's error text
 *                           (may be @c NULL)
 * @param[in]     error_len  Size of @p error
 *
 * @return Status code.
 */
extern te_errno tsapi_core_login(tsapi_session *sess, const char *user,
                                 const char *password, te_bool *succeeded,
                                 char *error, size_t error_len);

/**
 * Log in as the seeded administrator and fail the test if that does not work.
 *
 * @param[in,out] sess  Session that receives the cookie
 *
 * @return Status code.
 */
extern te_errno tsapi_core_login_admin(tsapi_session *sess);

/**
 * Log in as the seeded regular user and fail the test if that does not work.
 *
 * @param[in,out] sess  Session that receives the cookie
 *
 * @return Status code.
 */
extern te_errno tsapi_core_login_user(tsapi_session *sess);

/**
 * Log out.
 *
 * @param[in,out] sess  Session to invalidate
 *
 * @return Status code.
 */
extern te_errno tsapi_core_logout(tsapi_session *sess);

/**
 * Create an item in a collection.
 *
 * @param[in,out] sess        Session of an authenticated client
 * @param[in]     collection  Collection name
 * @param[in]     item_json   Item body, e.g. @c {"strs":{"name":"x"}}
 * @param[out]    id          Identifier assigned by the server
 *
 * @return Status code.
 */
extern te_errno tsapi_core_item_add(tsapi_session *sess,
                                    const char *collection,
                                    const char *item_json, uint64_t *id);

/**
 * Edit an existing item.
 *
 * @param[in,out] sess        Session of an authenticated client
 * @param[in]     collection  Collection name
 * @param[in]     id          Item identifier
 * @param[in]     item_json   Item body to apply
 * @param[in]     merge       Whether to merge into the stored item instead
 *                            of replacing it
 *
 * @return Status code.
 */
extern te_errno tsapi_core_item_edit(tsapi_session *sess,
                                     const char *collection, uint64_t id,
                                     const char *item_json, te_bool merge);

/**
 * Edit an existing item and report what the server made of it.
 *
 * ::tsapi_core_item_edit answers only whether the request went through, which
 * is all a test needs when the edit is expected to work. A test that asks the
 * server to refuse - a password written where a plugin forbids it, a login
 * somebody else already holds - needs the refusal itself, and that arrives in
 * the body of a perfectly ordinary 200.
 *
 * @param[in,out] sess        Session of an authenticated client
 * @param[in]     collection  Collection name
 * @param[in]     id          Item identifier, or @c UINT64_MAX to create
 * @param[in]     item_json   Item body to apply
 * @param[in]     merge       Whether to merge into the stored item instead
 *                            of replacing it
 * @param[out]    succeeded   Whether the server applied the edit
 *                            (may be @c NULL)
 * @param[out]    error       Buffer for the server's error text
 *                            (may be @c NULL)
 * @param[in]     error_len   Size of @p error
 *
 * @return Status code.
 */
extern te_errno tsapi_core_item_edit_result(tsapi_session *sess,
                                            const char *collection,
                                            uint64_t id,
                                            const char *item_json,
                                            te_bool merge,
                                            te_bool *succeeded, char *error,
                                            size_t error_len);

/**
 * Delete an item.
 *
 * @param[in,out] sess        Session of an authenticated client
 * @param[in]     collection  Collection name
 * @param[in]     id          Item identifier
 *
 * @return Status code.
 */
extern te_errno tsapi_core_item_del(tsapi_session *sess,
                                    const char *collection, uint64_t id);

/**
 * Read a single item.
 *
 * @param[in,out] sess        Session of an authenticated client
 * @param[in]     collection  Collection name
 * @param[in]     id          Item identifier
 * @param[out]    resp        Response; released by the caller
 *
 * @return Status code.
 */
extern te_errno tsapi_core_item_get(tsapi_session *sess,
                                    const char *collection, uint64_t id,
                                    tsapi_http_resp *resp);

/**
 * List items of a collection.
 *
 * @param[in,out] sess        Session of an authenticated client
 * @param[in]     collection  Collection name
 * @param[in]     query       Extra query arguments already URL-encoded,
 *                            e.g. @c "skip=1&limit=2" (may be @c NULL).
 *                            Note that a query carrying none of id, id range,
 *                            sort key or filter selects nothing: pass at
 *                            least @c "sort_key=id" to ask for everything
 * @param[out]    resp        Response; released by the caller
 *
 * @return Status code.
 */
extern te_errno tsapi_core_item_list(tsapi_session *sess,
                                     const char *collection,
                                     const char *query,
                                     tsapi_http_resp *resp);

/**
 * Argon2 hash of the shared test password.
 *
 * Accounts the suite provisions at run time are written straight into the
 * @c user collection, so they have to carry a password in the stored form -
 * the hashing normally done by a pre-edit hook belongs to a plugin this
 * configuration does not load.
 *
 * @return Hash of ::tsapi_core_user_password.
 */
extern const char *tsapi_core_user_password_hash(void);

/**
 * Whether the server was built with the security plugin.
 *
 * @return @c TRUE when it was
 */
extern te_bool tsapi_core_has_security(void);

/**
 * Provision a user account.
 *
 * The account gets the shared test password, so it can log in immediately.
 *
 * @param[in,out] sess   Session of an administrator
 * @param[in]     login  Login of the new account
 * @param[in]     email  E-mail of the new account
 * @param[in]     bools  JSON object with the role flags, e.g.
 *                       @c {"role_is_active":true}
 * @param[out]    id     Identifier assigned by the server
 *
 * @return Status code.
 */
extern te_errno tsapi_core_user_add(tsapi_session *sess, const char *login,
                                    const char *email, const char *bools,
                                    uint64_t *id);

/**
 * Remove a user account.
 *
 * @param[in,out] sess  Session of an administrator
 * @param[in]     id    Identifier of the account
 *
 * @return Status code.
 */
extern te_errno tsapi_core_user_del(tsapi_session *sess, uint64_t id);

/**
 * Find an account by login.
 *
 * @param[in,out] sess   Session of an administrator
 * @param[in]     login  Login to look for
 * @param[out]    id     Identifier of the account
 *
 * @return Status code, @c TE_ENOENT when there is no such account.
 */
extern te_errno tsapi_core_user_find(tsapi_session *sess, const char *login,
                                     uint64_t *id);

/**
 * Name of the Test Agent the transport-level tests drive.
 *
 * @return Agent name, from @c TE_ISABELLE_TA or the default.
 */
extern const char *tsapi_core_ta(void);

/**
 * Address of the server under test, ready for a socket call.
 *
 * @param[out] addr  Address to fill in
 *
 * @return Status code.
 */
extern te_errno tsapi_core_sockaddr(struct sockaddr_storage *addr);

/**
 * Collect the identifiers of the items a listing answer carries.
 *
 * The answer maps identifiers to items, so the keys of that map are the
 * identifiers. The scan looks for all-digit keys, which the items the suite
 * creates never contain in their own bodies.
 *
 * @param[in]  resp  Listing response
 * @param[out] ids   Array to fill in
 * @param[in]  max   Capacity of @p ids
 * @param[out] num   Number of identifiers written
 *
 * @return Status code.
 */
extern te_errno tsapi_core_list_ids(const tsapi_http_resp *resp,
                                    uint64_t *ids, size_t max, size_t *num);

/**
 * Delete every item of a collection.
 *
 * Used by the group prologue so that a test which counts items is not
 * confused by what an earlier run left behind.
 *
 * @param[in,out] sess        Session of an authenticated client
 * @param[in]     collection  Collection name
 * @param[out]    removed     Number of items removed (may be @c NULL)
 *
 * @return Status code.
 */
extern te_errno tsapi_core_collection_wipe(tsapi_session *sess,
                                           const char *collection,
                                           size_t *removed);

/**
 * Ask the server for an API token belonging to the session's account.
 *
 * @param[in,out] sess    Session of the account the token will belong to
 * @param[in]     name    What it is for
 * @param[in]     scopes  JSON array of scope names, e.g. @c "[\"read\"]"
 * @param[out]    token   Buffer for the token, shown this once and no other
 * @param[in]     len     Size of @p token
 *
 * @return Status code; @c TE_EACCES when the server refused to issue one.
 */
extern te_errno tsapi_core_token_issue(tsapi_session *sess, const char *name,
                                       const char *scopes, char *token,
                                       size_t len);

/**
 * Call a route presenting a token, and optionally a session as well.
 *
 * @param[in,out] sess    Session to send alongside the token, or @c NULL for
 *                        the case the whole mechanism exists for: a caller
 *                        with no browser and no cookie
 * @param[in]     token   Token as issued
 * @param[in]     method  @c GET or @c POST
 * @param[in]     path    Path with its query string
 * @param[out]    resp    Response; released by the caller
 *
 * @return Status code.
 */
extern te_errno tsapi_core_token_call(tsapi_session *sess, const char *token,
                                      const char *method, const char *path,
                                      tsapi_http_resp *resp);

/**
 * Stop a token working.
 *
 * @param[in,out] sess  Session allowed to revoke it
 * @param[in]     id    Token identifier
 *
 * @return Status code.
 */
extern te_errno tsapi_core_token_revoke(tsapi_session *sess, uint64_t id);

/**
 * The identifier carried in a token.
 *
 * It is the middle of @c mid_<id>_<secret>, which is what lets the server
 * find the record with one lookup instead of comparing against every token
 * it holds.
 *
 * @param[in] token  Token as issued
 *
 * @return Identifier, or 0 when the token is not shaped like one.
 */
extern uint64_t tsapi_core_token_id(const char *token);

/** @} */ /* end of tsapi_core */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* !__TSAPI_CORE_H__ */
