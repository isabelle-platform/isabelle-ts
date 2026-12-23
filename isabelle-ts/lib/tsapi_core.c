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

#include <inttypes.h>
#include <netdb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "te_config.h"
#include "te_defs.h"
#include "te_errno.h"
#include "te_sleep.h"
#include "te_string.h"
#include "logger_api.h"

#include "tsapi_core.h"
#include "tsapi_http.h"

/** Parsed base URL, filled in on the first access. */
static char     tsapi_host[256];
/** Parsed port, filled in together with ::tsapi_host. */
static uint16_t tsapi_port;
/** Whether the base URL has already been parsed. */
static te_bool  tsapi_url_parsed = FALSE;

const char *
tsapi_core_env(const char *name, const char *dflt)
{
    const char *value = getenv(name);

    if (value == NULL || *value == '\0')
        return dflt;

    return value;
}

const char *
tsapi_core_url(void)
{
    return tsapi_core_env("TE_ISABELLE_URL", "http://127.0.0.1:8099");
}

/**
 * Split the base URL into a host and a port.
 *
 * Only the http scheme is handled: the suite drives a locally started server
 * over plain HTTP, and adding TLS here would mean a TLS library the suite
 * otherwise does not need.
 */
static void
tsapi_url_parse(void)
{
    const char *url = tsapi_core_url();
    const char *host;
    const char *colon;
    const char *slash;
    size_t      host_len;

    if (tsapi_url_parsed)
        return;

    host = strstr(url, "://");
    host = (host == NULL) ? url : host + 3;

    slash = strchr(host, '/');
    colon = strchr(host, ':');
    if (slash != NULL && colon != NULL && colon > slash)
        colon = NULL;

    host_len = (colon != NULL) ? (size_t)(colon - host) :
               (slash != NULL) ? (size_t)(slash - host) : strlen(host);

    if (host_len >= sizeof(tsapi_host))
        host_len = sizeof(tsapi_host) - 1;

    memcpy(tsapi_host, host, host_len);
    tsapi_host[host_len] = '\0';

    tsapi_port = (colon != NULL) ? (uint16_t)atoi(colon + 1) : 80;
    tsapi_url_parsed = TRUE;
}

const char *
tsapi_core_host(void)
{
    tsapi_url_parse();
    return tsapi_host;
}

uint16_t
tsapi_core_port(void)
{
    tsapi_url_parse();
    return tsapi_port;
}

const char *
tsapi_core_admin_login(void)
{
    return tsapi_core_env("TE_ISABELLE_ADMIN_LOGIN", "tsadmin");
}

const char *
tsapi_core_admin_email(void)
{
    return tsapi_core_env("TE_ISABELLE_ADMIN_EMAIL", "tsadmin@isabelle.test");
}

const char *
tsapi_core_admin_password(void)
{
    return tsapi_core_env("TE_ISABELLE_ADMIN_PASSWORD", "adminpass123");
}

const char *
tsapi_core_user_login(void)
{
    return tsapi_core_env("TE_ISABELLE_USER_LOGIN", "tsuser");
}

const char *
tsapi_core_user_email(void)
{
    return tsapi_core_env("TE_ISABELLE_USER_EMAIL", "tsuser@isabelle.test");
}

const char *
tsapi_core_user_password(void)
{
    return tsapi_core_env("TE_ISABELLE_USER_PASSWORD", "userpass123");
}

const char *
tsapi_core_inactive_login(void)
{
    return tsapi_core_env("TE_ISABELLE_INACTIVE_LOGIN", "tsinactive");
}

const char *
tsapi_core_collection(void)
{
    return tsapi_core_env("TE_ISABELLE_COLLECTION", "note");
}

te_errno
tsapi_core_wait_ready(unsigned int timeout_s)
{
    unsigned int elapsed;

    for (elapsed = 0; elapsed < timeout_s; elapsed++)
    {
        tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
        te_errno        rc;

        rc = tsapi_http_get(NULL, "/is_logged_in", &resp);
        if (rc == 0 && resp.status == 200)
        {
            tsapi_http_resp_free(&resp);
            return 0;
        }
        tsapi_http_resp_free(&resp);

        te_motivated_sleep(1, "waiting for Isabelle Core to answer");
    }

    ERROR("Isabelle Core at %s did not answer in %u seconds",
          tsapi_core_url(), timeout_s);

    return TE_RC(TE_TAPI, TE_ETIMEDOUT);
}

te_errno
tsapi_core_login(tsapi_session *sess, const char *user, const char *password,
                 te_bool *succeeded, char *error, size_t error_len)
{
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field fields[2];
    te_errno         rc;

    fields[0].name = "username";
    fields[0].value = user;
    fields[1].name = "password";
    fields[1].value = password;

    rc = tsapi_http_post_form(sess, "/login", fields, TE_ARRAY_LEN(fields),
                              &resp);
    if (rc != 0)
    {
        tsapi_http_resp_free(&resp);
        return rc;
    }

    if (resp.status != 200)
    {
        ERROR("/login answered %d", resp.status);
        tsapi_http_resp_free(&resp);
        return TE_RC(TE_TAPI, TE_EPROTO);
    }

    if (succeeded != NULL)
        *succeeded = tsapi_json_bool(&resp, "succeeded", FALSE);

    if (error != NULL && error_len > 0)
    {
        if (tsapi_json_str(&resp, "error", error, error_len) != 0)
            error[0] = '\0';
    }

    tsapi_http_resp_free(&resp);

    return 0;
}

/**
 * Log in with credentials that are expected to work.
 *
 * @param sess      Session
 * @param user      Login
 * @param password  Password
 *
 * @return Status code.
 */
static te_errno
tsapi_core_login_expect_ok(tsapi_session *sess, const char *user,
                           const char *password)
{
    te_bool  succeeded = FALSE;
    char     error[TSAPI_VALUE_LEN];
    te_errno rc;

    rc = tsapi_core_login(sess, user, password, &succeeded, error,
                          sizeof(error));
    if (rc != 0)
        return rc;

    if (!succeeded)
    {
        ERROR("Login as %s was rejected: %s", user, error);
        return TE_RC(TE_TAPI, TE_EACCES);
    }

    return 0;
}

te_errno
tsapi_core_login_admin(tsapi_session *sess)
{
    return tsapi_core_login_expect_ok(sess, tsapi_core_admin_login(),
                                      tsapi_core_admin_password());
}

te_errno
tsapi_core_login_user(tsapi_session *sess)
{
    return tsapi_core_login_expect_ok(sess, tsapi_core_user_login(),
                                      tsapi_core_user_password());
}

te_errno
tsapi_core_logout(tsapi_session *sess)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    te_errno        rc;

    rc = tsapi_http_post_form(sess, "/logout", NULL, 0, &resp);
    if (rc == 0 && resp.status != 200)
    {
        ERROR("/logout answered %d", resp.status);
        rc = TE_RC(TE_TAPI, TE_EPROTO);
    }

    tsapi_http_resp_free(&resp);

    return rc;
}

/**
 * Build the query string shared by the item endpoints.
 *
 * The item endpoints take the collection and the merge flag from the query
 * string, and the identifier too - the item body in the multipart part never
 * carries it. A request without @c id therefore asks for a new item.
 *
 * @param[out] query       Query string being built
 * @param[in]  collection  Collection name
 * @param[in]  id          Item identifier, ignored if @c UINT64_MAX
 * @param[in]  merge       Value of the merge flag
 *
 * @return Status code.
 */
static te_errno
tsapi_item_query(te_string *query, const char *collection, uint64_t id,
                 te_bool merge)
{
    te_errno rc;

    rc = tsapi_str_append(query, "collection=");
    if (rc == 0)
        rc = tsapi_url_encode(collection, query);
    if (rc == 0)
        rc = tsapi_str_append(query, "&merge=%s", merge ? "true" : "false");
    if (rc == 0 && id != UINT64_MAX)
        rc = tsapi_str_append(query, "&id=%" PRIu64, id);

    return rc;
}

te_errno
tsapi_core_item_add(tsapi_session *sess, const char *collection,
                    const char *item_json, uint64_t *id)
{
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field field;
    te_string        path = TE_STRING_INIT;
    te_errno         rc;

    rc = tsapi_str_append(&path, "/itm/edit?");
    if (rc == 0)
        rc = tsapi_item_query(&path, collection, UINT64_MAX, FALSE);

    field.name = "item";
    field.value = item_json;

    if (rc == 0)
        rc = tsapi_http_post_form(sess, path.ptr, &field, 1, &resp);

    te_string_free(&path);

    if (rc == 0 && resp.status != 200)
    {
        ERROR("/itm/edit answered %d", resp.status);
        rc = TE_RC(TE_TAPI, TE_EPROTO);
    }

    if (rc == 0 && !tsapi_json_bool(&resp, "succeeded", FALSE))
    {
        char error[TSAPI_VALUE_LEN];

        if (tsapi_json_str(&resp, "error", error, sizeof(error)) != 0)
            error[0] = '\0';
        ERROR("Item creation failed: %s", error);
        rc = TE_RC(TE_TAPI, TE_EFAIL);
    }

    if (rc == 0 && id != NULL)
        rc = tsapi_json_u64(&resp, "id", id);

    tsapi_http_resp_free(&resp);

    return rc;
}

te_errno
tsapi_core_item_edit_result(tsapi_session *sess, const char *collection,
                            uint64_t id, const char *item_json,
                            te_bool merge, te_bool *succeeded, char *error,
                            size_t error_len)
{
    tsapi_http_resp  resp = TSAPI_HTTP_RESP_INIT;
    tsapi_http_field field;
    te_string        path = TE_STRING_INIT;
    te_errno         rc;

    rc = tsapi_str_append(&path, "/itm/edit?");
    if (rc == 0)
        rc = tsapi_item_query(&path, collection, id, merge);

    field.name = "item";
    field.value = item_json;

    if (rc == 0)
        rc = tsapi_http_post_form(sess, path.ptr, &field, 1, &resp);

    te_string_free(&path);

    if (rc == 0 && resp.status != 200)
    {
        ERROR("/itm/edit answered %d", resp.status);
        rc = TE_RC(TE_TAPI, TE_EPROTO);
    }

    if (rc == 0 && succeeded != NULL)
        *succeeded = tsapi_json_bool(&resp, "succeeded", FALSE);

    if (rc == 0 && error != NULL && error_len > 0)
    {
        if (tsapi_json_str(&resp, "error", error, error_len) != 0)
            error[0] = '\0';
    }

    tsapi_http_resp_free(&resp);

    return rc;
}

te_errno
tsapi_core_item_edit(tsapi_session *sess, const char *collection,
                     uint64_t id, const char *item_json, te_bool merge)
{
    return tsapi_core_item_edit_result(sess, collection, id, item_json, merge,
                                       NULL, NULL, 0);
}

te_errno
tsapi_core_item_del(tsapi_session *sess, const char *collection, uint64_t id)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    te_string       path = TE_STRING_INIT;
    te_errno        rc;

    rc = tsapi_str_append(&path, "/itm/del?");
    if (rc == 0)
        rc = tsapi_item_query(&path, collection, id, FALSE);

    if (rc == 0)
        rc = tsapi_http_post_form(sess, path.ptr, NULL, 0, &resp);

    te_string_free(&path);

    if (rc == 0 && resp.status != 200)
    {
        ERROR("/itm/del answered %d", resp.status);
        rc = TE_RC(TE_TAPI, TE_EPROTO);
    }

    tsapi_http_resp_free(&resp);

    return rc;
}

te_errno
tsapi_core_item_list(tsapi_session *sess, const char *collection,
                     const char *query, tsapi_http_resp *resp)
{
    te_string path = TE_STRING_INIT;
    te_errno  rc;

    rc = tsapi_str_append(&path, "/itm/list?collection=");
    if (rc == 0)
        rc = tsapi_url_encode(collection, &path);
    if (rc == 0 && query != NULL && *query != '\0')
        rc = tsapi_str_append(&path, "&%s", query);

    if (rc == 0)
        rc = tsapi_http_get(sess, path.ptr, resp);

    te_string_free(&path);

    return rc;
}

const char *
tsapi_core_ta(void)
{
    return tsapi_core_env("TE_ISABELLE_TA", "Agt_A");
}

te_errno
tsapi_core_sockaddr(struct sockaddr_storage *addr)
{
    struct addrinfo  hints;
    struct addrinfo *result = NULL;
    char             port[16];
    int              rc;

    /*
     * The one lookup the test process still does for itself. Everything that
     * reaches the server goes through the agent; this only turns a name into
     * an address, and the agent resolves the same name to the same address -
     * they share a container. Doing it over RPC would mean walking a
     * marshalled address list, which buys nothing and can be got wrong.
     */
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    snprintf(port, sizeof(port), "%u", (unsigned int)tsapi_core_port());

    rc = getaddrinfo(tsapi_core_host(), port, &hints, &result);
    if (rc != 0 || result == NULL)
    {
        ERROR("Cannot resolve %s:%s: %s", tsapi_core_host(), port,
              gai_strerror(rc));
        return TE_RC(TE_TAPI, TE_EHOSTUNREACH);
    }

    memcpy(addr, result->ai_addr, result->ai_addrlen);
    freeaddrinfo(result);

    return 0;
}

const char *
tsapi_core_user_password_hash(void)
{
    return tsapi_core_env(
        "TE_ISABELLE_USER_PASSWORD_HASH",
        "$argon2id$v=19$m=19456,t=2,p=1$jV8LZZZZZ8ApSqpyWt83nw$"
        "sUkMEgcm/PLveA8CfxWGN9J0tAvwlFxANep89dbwD1g");
}

te_bool
tsapi_core_has_security(void)
{
    return strcmp(tsapi_core_env("TE_ISABELLE_FLAVOUR", ""),
                  "security") == 0;
}

te_errno
tsapi_core_user_add(tsapi_session *sess, const char *login, const char *email,
                    const char *bools, uint64_t *id)
{
    te_string item = TE_STRING_INIT;
    te_errno  rc;

    /*
     * Plain core stores the record as it comes, so the password has to come
     * hashed. The security plugin hashes what it is given.
     */
    rc = tsapi_str_append(&item,
                          "{\"strs\":{\"name\":\"%s\",\"login\":\"%s\","
                          "\"email\":\"%s\",\"password\":\"%s\"},"
                          "\"bools\":%s}",
                          login, login, email,
                          tsapi_core_has_security() ?
                              tsapi_core_user_password() :
                              tsapi_core_user_password_hash(), bools);

    if (rc == 0)
        rc = tsapi_core_item_add(sess, "user", item.ptr, id);

    te_string_free(&item);

    if (rc == 0)
        RING("Provisioned user %s <%s> as id %" PRIu64, login, email, *id);

    return rc;
}

te_errno
tsapi_core_user_del(tsapi_session *sess, uint64_t id)
{
    return tsapi_core_item_del(sess, "user", id);
}

te_errno
tsapi_core_user_find(tsapi_session *sess, const char *login, uint64_t *id)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    te_string       query = TE_STRING_INIT;
    te_string       filter = TE_STRING_INIT;
    uint64_t        ids[16];
    size_t          num = 0;
    te_errno        rc;

    rc = tsapi_str_append(&filter, "{\"strs.login\":{\"$eq\":\"%s\"}}",
                          login);
    if (rc == 0)
        rc = tsapi_str_append(&query, "filter=");
    if (rc == 0)
        rc = tsapi_url_encode(filter.ptr, &query);

    if (rc == 0)
        rc = tsapi_core_item_list(sess, "user", query.ptr, &resp);

    te_string_free(&filter);
    te_string_free(&query);

    if (rc == 0 && resp.status != 200)
    {
        ERROR("/itm/list on the user collection answered %d", resp.status);
        rc = TE_RC(TE_TAPI, TE_EPROTO);
    }

    if (rc == 0)
        rc = tsapi_core_list_ids(&resp, ids, TE_ARRAY_LEN(ids), &num);

    tsapi_http_resp_free(&resp);

    if (rc != 0)
        return rc;

    if (num == 0)
        return TE_RC(TE_TAPI, TE_ENOENT);

    if (num > 1)
        WARN("%zu accounts share the login %s", num, login);

    if (id != NULL)
        *id = ids[0];

    return 0;
}

te_errno
tsapi_core_list_ids(const tsapi_http_resp *resp, uint64_t *ids, size_t max,
                    size_t *num)
{
    const char *p;
    size_t      found = 0;

    if (resp == NULL || ids == NULL || num == NULL)
        return TE_RC(TE_TAPI, TE_EINVAL);

    *num = 0;

    if (resp->body.ptr == NULL)
        return 0;

    p = strstr(resp->body.ptr, "\"map\"");
    if (p == NULL)
        return 0;

    for (; *p != '\0'; p++)
    {
        const char *digit;
        const char *end;

        if (*p != '"')
            continue;

        digit = p + 1;
        end = digit;
        while (*end >= '0' && *end <= '9')
            end++;

        if (end == digit || end[0] != '"' || end[1] != ':' || end[2] != '{')
            continue;

        if (found >= max)
        {
            ERROR("More than %zu items in the listing", max);
            return TE_RC(TE_TAPI, TE_ESMALLBUF);
        }

        ids[found++] = strtoull(digit, NULL, 10);
        p = end;
    }

    *num = found;

    return 0;
}

te_errno
tsapi_core_collection_wipe(tsapi_session *sess, const char *collection,
                           size_t *removed)
{
    size_t   total = 0;
    unsigned pass;
    te_errno rc = 0;

    /*
     * Deletion addresses one item by identifier, and identifiers are not
     * guaranteed to be unique - concurrent creation can hand the same one to
     * several items (see itm/concurrency). One pass would then leave the
     * duplicates behind, so keep listing and deleting until the collection
     * comes back empty.
     */
    for (pass = 0; pass < 16; pass++)
    {
        tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
        uint64_t        ids[1024];
        size_t          num = 0;
        size_t          i;

        /*
         * A listing needs at least one of id / id range / sort key / filter:
         * with none of them the handler takes the "unknown filter" branch
         * and answers with an empty map. Sorting by id is the cheapest way
         * to ask for everything.
         */
        rc = tsapi_core_item_list(sess, collection, "sort_key=id", &resp);
        if (rc == 0 && resp.status != 200)
        {
            ERROR("/itm/list answered %d", resp.status);
            rc = TE_RC(TE_TAPI, TE_EPROTO);
        }

        if (rc == 0)
            rc = tsapi_core_list_ids(&resp, ids, TE_ARRAY_LEN(ids), &num);

        tsapi_http_resp_free(&resp);

        if (rc != 0)
            return rc;

        if (num == 0)
            break;

        for (i = 0; rc == 0 && i < num; i++)
            rc = tsapi_core_item_del(sess, collection, ids[i]);

        if (rc != 0)
            return rc;

        total += num;
    }

    RING("Removed %zu leftover items from collection %s in %u passes", total,
         collection, pass + 1);

    if (removed != NULL)
        *removed = total;

    return 0;
}

te_errno
tsapi_core_item_get(tsapi_session *sess, const char *collection, uint64_t id,
                    tsapi_http_resp *resp)
{
    char query[64];

    snprintf(query, sizeof(query), "id=%" PRIu64, id);

    return tsapi_core_item_list(sess, collection, query, resp);
}

te_errno
tsapi_core_token_issue(tsapi_session *sess, const char *name,
                       const char *scopes, char *token, size_t len)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    te_string       body = TE_STRING_INIT;
    te_errno        rc;

    if (len > 0)
        token[0] = '\0';

    rc = tsapi_str_append(&body,
                          "{\"name\":\"%s\",\"scopes\":%s,\"expires_days\":0}",
                          name, scopes);
    if (rc == 0)
        rc = tsapi_http_post_json(sess, "/api_token/issue", body.ptr, &resp);

    if (rc == 0)
    {
        if (resp.status == 403)
            rc = TE_RC(TE_TAPI, TE_EACCES);
        else if (resp.status != 200)
            rc = TE_RC(TE_TAPI, TE_EFAIL);
    }

    if (rc == 0)
        rc = tsapi_json_str(&resp, "token", token, len);

    tsapi_http_resp_free(&resp);
    te_string_free(&body);

    return rc;
}

te_errno
tsapi_core_token_call(tsapi_session *sess, const char *token,
                      const char *method, const char *path,
                      tsapi_http_resp *resp)
{
    tsapi_http_field header;
    te_string        value = TE_STRING_INIT;
    te_errno         rc;

    rc = tsapi_str_append(&value, "Bearer %s", token);
    if (rc != 0)
        return rc;

    header.name = "Authorization";
    header.value = value.ptr;

    rc = tsapi_http_request(sess, method, path, &header, 1, NULL, NULL, 0,
                            resp);

    te_string_free(&value);

    return rc;
}

te_errno
tsapi_core_token_revoke(tsapi_session *sess, uint64_t id)
{
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    te_string       body = TE_STRING_INIT;
    te_errno        rc;

    rc = tsapi_str_append(&body, "{\"id\":%" PRIu64 "}", id);
    if (rc == 0)
        rc = tsapi_http_post_json(sess, "/api_token/revoke", body.ptr, &resp);

    if (rc == 0 && resp.status != 200)
        rc = TE_RC(TE_TAPI, TE_EFAIL);

    tsapi_http_resp_free(&resp);
    te_string_free(&body);

    return rc;
}

uint64_t
tsapi_core_token_id(const char *token)
{
    const char *digits = strchr(token, '_');

    return digits == NULL ? 0 : strtoull(digits + 1, NULL, 10);
}
