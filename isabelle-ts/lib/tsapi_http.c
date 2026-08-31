/** @file
 * @brief TS API - HTTP client
 *
 * Minimal HTTP/1.1 client used to talk to the Isabelle Core REST API.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "te_config.h"
#include "te_defs.h"
#include "te_errno.h"
#include "te_string.h"
#include "logger_api.h"
#include "tapi_rpc.h"
#include "tapi_rpc_socket.h"
#include "tapi_rpc_unistd.h"
#include "tapi_sockaddr.h"

#include "tsapi_core.h"
#include "tsapi_http.h"

/** Boundary used for every multipart body the suite sends. */
#define TSAPI_BOUNDARY "----isabelletsboundary"

/** Receive timeout in force, seconds. */
static unsigned int tsapi_timeout_s = TSAPI_HTTP_TIMEOUT_S;

void
tsapi_http_timeout_set(unsigned int seconds)
{
    tsapi_timeout_s = (seconds == 0) ? TSAPI_HTTP_TIMEOUT_S : seconds;
}

void
tsapi_session_init(tsapi_session *sess)
{
    if (sess != NULL)
        sess->cookie[0] = '\0';
}

const char *
tsapi_session_cookie(const tsapi_session *sess)
{
    return sess == NULL ? "" : sess->cookie;
}

void
tsapi_session_set_cookie(tsapi_session *sess, const char *cookie)
{
    if (sess == NULL)
        return;

    if (cookie == NULL)
    {
        sess->cookie[0] = '\0';
        return;
    }

    snprintf(sess->cookie, sizeof(sess->cookie), "%s", cookie);
}

void
tsapi_http_resp_free(tsapi_http_resp *resp)
{
    if (resp == NULL)
        return;

    te_string_free(&resp->headers);
    te_string_free(&resp->body);
    resp->status = 0;
}

/**
 * Case-insensitive substring search.
 *
 * @param haystack  String to search in
 * @param needle    String to search for
 *
 * @return Pointer to the first occurrence or @c NULL.
 */
static const char *
tsapi_stristr(const char *haystack, const char *needle)
{
    size_t needle_len = strlen(needle);
    const char *p;

    if (needle_len == 0)
        return haystack;

    for (p = haystack; *p != '\0'; p++)
    {
        if (strncasecmp(p, needle, needle_len) == 0)
            return p;
    }

    return NULL;
}

/**
 * Remember one cookie from a @c Set-Cookie header value.
 *
 * Only the "name=value" part matters to the suite: attributes such as
 * @c Path or @c HttpOnly do not change what has to be sent back. A cookie
 * with a name already in the jar replaces the old one, which is what makes
 * logout - a @c Set-Cookie that empties the session cookie - actually take
 * effect on the next request.
 *
 * @param sess   Session holding the jar
 * @param value  Value of the @c Set-Cookie header
 */
static void
tsapi_cookie_store(tsapi_session *sess, const char *value)
{
    char        name[256];
    const char *eq = strchr(value, '=');
    const char *end;
    size_t      name_len;
    char        pair[TSAPI_COOKIE_LEN];
    char       *old;

    if (sess == NULL || eq == NULL)
        return;

    name_len = (size_t)(eq - value);
    if (name_len == 0 || name_len >= sizeof(name))
        return;

    memcpy(name, value, name_len);
    name[name_len] = '\0';

    end = strchr(value, ';');
    if (end == NULL)
        end = value + strlen(value);

    if ((size_t)(end - value) >= sizeof(pair))
        return;

    memcpy(pair, value, (size_t)(end - value));
    pair[end - value] = '\0';

    /* Drop the previous value of the same cookie, if any. */
    old = strstr(sess->cookie, name);
    while (old != NULL)
    {
        te_bool at_start = (old == sess->cookie);
        te_bool preceded = !at_start && old >= sess->cookie + 2 &&
                           old[-1] == ' ' && old[-2] == ';';

        if ((at_start || preceded) && old[name_len] == '=')
        {
            char       *tail = strstr(old, "; ");
            char       *dst = at_start ? sess->cookie : old - 2;

            if (tail != NULL)
                memmove(dst, tail + (at_start ? 2 : 0),
                        strlen(tail + (at_start ? 2 : 0)) + 1);
            else
                *dst = '\0';
            break;
        }
        old = strstr(old + 1, name);
    }

    if (strlen(sess->cookie) + strlen(pair) + 3 >= sizeof(sess->cookie))
    {
        WARN("Cookie jar overflow, dropping cookie %s", name);
        return;
    }

    if (sess->cookie[0] != '\0')
        strcat(sess->cookie, "; ");
    strcat(sess->cookie, pair);
}

/**
 * Collect every @c Set-Cookie header of a response into the session.
 *
 * @param sess     Session
 * @param headers  Raw header block
 */
static void
tsapi_cookies_collect(tsapi_session *sess, const char *headers)
{
    const char *p = headers;

    if (sess == NULL)
        return;

    while ((p = tsapi_stristr(p, "set-cookie:")) != NULL)
    {
        char        value[TSAPI_COOKIE_LEN];
        const char *eol;
        size_t      len;

        p += strlen("set-cookie:");
        while (*p == ' ')
            p++;

        eol = strstr(p, "\r\n");
        if (eol == NULL)
            eol = p + strlen(p);

        len = (size_t)(eol - p);
        if (len >= sizeof(value))
            len = sizeof(value) - 1;

        memcpy(value, p, len);
        value[len] = '\0';
        tsapi_cookie_store(sess, value);

        p = eol;
    }
}

/**
 * The RPC server the suite drives its connections through.
 *
 * One per test process, created on first use and left to the agent to clean
 * up. Every request the suite makes is made by the agent: the test process
 * itself never opens a socket, which is the whole point of having an agent
 * in the first place.
 *
 * @return RPC server handle, or @c NULL when the agent is unreachable.
 */
static rcf_rpc_server *
tsapi_pco(void)
{
    static pthread_mutex_t  lock = PTHREAD_MUTEX_INITIALIZER;
    static unsigned int     seq;
    static __thread rcf_rpc_server *pco;

    if (pco == NULL)
    {
        rcf_rpc_server *created = NULL;
        char            name[64];

        /*
         * One server per thread. A test that drives several clients at once
         * drives several of the agent's RPC servers at once, so the requests
         * really do overlap - sharing one would quietly serialize them and
         * every concurrency test would pass for the wrong reason.
         */
        pthread_mutex_lock(&lock);
        snprintf(name, sizeof(name), "pco_ts_client_%u", seq++);
        if (rcf_rpc_server_create(tsapi_core_ta(), name, &created) != 0)
        {
            pthread_mutex_unlock(&lock);
            ERROR("Cannot bring up an RPC server on agent %s",
                  tsapi_core_ta());
            return NULL;
        }
        pthread_mutex_unlock(&lock);

        created->def_timeout = TE_SEC2MS(TSAPI_HTTP_TIMEOUT_S * 4);
        pco = created;
    }

    return pco;
}

/**
 * Open a connection to the server under test, from the agent.
 *
 * @param[out] sock  Connected socket on the agent
 *
 * @return Status code.
 */
static te_errno
tsapi_connect_on(rcf_rpc_server *pco, int *sock)
{
    static struct sockaddr_storage addr;
    static te_bool                 resolved = FALSE;
    tarpc_timeval                  tv;
    int                            s;

    if (pco == NULL)
        return TE_RC(TE_TAPI, TE_EHOSTUNREACH);

    if (!resolved)
    {
        te_errno rc = tsapi_core_sockaddr(&addr);

        if (rc != 0)
            return rc;
        resolved = TRUE;
    }

    RPC_AWAIT_ERROR(pco);
    s = rpc_socket(pco, RPC_PF_INET, RPC_SOCK_STREAM, RPC_PROTO_DEF);
    if (s < 0)
    {
        ERROR("The agent could not open a socket");
        return TE_RC(TE_TAPI, TE_EFAIL);
    }

    RPC_AWAIT_ERROR(pco);
    if (rpc_connect(pco, s, SA(&addr)) < 0)
    {
        RPC_AWAIT_ERROR(pco);
        (void)rpc_close(pco, s);
        return TE_RC(TE_TAPI, TE_ECONNREFUSED);
    }

    /*
     * The timeout lives on the agent's socket rather than in the RPC layer:
     * a request that goes unanswered comes back as an ordinary timed out
     * read, and the RPC server stays alive to answer the next one - an RPC
     * timeout would take the server down with it. It is set after the
     * connection is up, because a send timeout in force during connect turns
     * a connection that is merely slow into one that failed.
     */
    tv.tv_sec = tsapi_timeout_s;
    tv.tv_usec = 0;
    RPC_AWAIT_ERROR(pco);
    (void)rpc_setsockopt(pco, s, RPC_SO_RCVTIMEO, &tv);
    RPC_AWAIT_ERROR(pco);
    (void)rpc_setsockopt(pco, s, RPC_SO_SNDTIMEO, &tv);

    *sock = s;

    return 0;
}

/**
 * Open a connection on the calling thread's own RPC server.
 *
 * @param[out] sock  Connected socket on the agent
 *
 * @return Status code.
 */
static te_errno
tsapi_connect(int *sock)
{
    return tsapi_connect_on(tsapi_pco(), sock);
}

te_errno
tsapi_http_pco_get(unsigned int index, rcf_rpc_server **pco)
{
    char name[64];

    snprintf(name, sizeof(name), "pco_ts_worker_%u", index);

    if (rcf_rpc_server_create(tsapi_core_ta(), name, pco) != 0)
    {
        ERROR("Cannot bring up RPC server %s on agent %s", name,
              tsapi_core_ta());
        return TE_RC(TE_TAPI, TE_EFAIL);
    }

    (*pco)->def_timeout = TE_SEC2MS(TSAPI_HTTP_TIMEOUT_S * 4);

    return 0;
}

te_errno
tsapi_http_open(rcf_rpc_server *pco, int *sock)
{
    return tsapi_connect_on(pco, sock);
}

void
tsapi_http_close(rcf_rpc_server *pco, int sock)
{
    if (pco == NULL || sock < 0)
        return;

    RPC_AWAIT_ERROR(pco);
    (void)rpc_close(pco, sock);
}

/**
 * Write the whole buffer to a socket on the agent.
 *
 * A server that refuses a request before reading all of it - an oversized
 * body is the obvious case - answers and closes while the client is still
 * writing. That is not a failure: the answer is already on its way back, so
 * the caller is told to stop sending and go read it.
 *
 * @param sock  Socket on the agent
 * @param buf   Buffer
 * @param len   Length of @p buf
 *
 * @return Status code, @c TE_EPIPE when the peer closed early.
 */
static te_errno
tsapi_send_all(int sock, const void *buf, size_t len)
{
    rcf_rpc_server *pco = tsapi_pco();
    const char     *p = buf;
    size_t          left = len;

    if (pco == NULL)
        return TE_RC(TE_TAPI, TE_EHOSTUNREACH);

    while (left > 0)
    {
        ssize_t sent;

        RPC_AWAIT_ERROR(pco);
        sent = rpc_send(pco, sock, p, left, RPC_MSG_NOSIGNAL);
        if (sent < 0)
        {
            RING("The peer closed the connection after %zu of %zu bytes",
                 len - left, len);
            return TE_RC(TE_TAPI, TE_EPIPE);
        }
        p += sent;
        left -= (size_t)sent;
    }

    return 0;
}

/**
 * Read everything the server sends until it closes.
 *
 * @param[in]     sock  Socket on the agent
 * @param[in,out] raw   String the bytes are appended to
 *
 * @return Status code.
 */
static te_errno
tsapi_recv_all_on(rcf_rpc_server *pco, int sock, te_string *raw)
{
    char     chunk[8192];
    te_errno rc = 0;

    if (pco == NULL)
        return TE_RC(TE_TAPI, TE_EHOSTUNREACH);

    while (rc == 0)
    {
        ssize_t received;

        RPC_AWAIT_ERROR(pco);
        received = rpc_recv(pco, sock, chunk, sizeof(chunk), 0);
        if (received < 0)
        {
            /* A read that timed out is an answer that never came. */
            break;
        }
        if (received == 0)
            break;

        rc = te_string_append_buf(raw, chunk, (size_t)received);
    }

    return rc;
}

/**
 * Read everything the calling thread's connection has to give.
 *
 * @param[in]     sock  Socket on the agent
 * @param[in,out] raw   String the bytes are appended to
 *
 * @return Status code.
 */
static te_errno
tsapi_recv_all(int sock, te_string *raw)
{
    return tsapi_recv_all_on(tsapi_pco(), sock, raw);
}

/**
 * Close a socket on the agent.
 *
 * @param sock  Socket on the agent
 */
static void
tsapi_disconnect(int sock)
{
    rcf_rpc_server *pco = tsapi_pco();

    if (pco == NULL)
        return;

    RPC_AWAIT_ERROR(pco);
    (void)rpc_close(pco, sock);
}

/**
 * Decode a chunked body in place.
 *
 * actix answers small requests with a plain @c Content-Length, but streamed
 * answers arrive chunked; handling both keeps the client honest.
 *
 * @param[in,out] body  Body to decode
 *
 * @return Status code.
 */
static te_errno
tsapi_dechunk(te_string *body)
{
    te_string   out = TE_STRING_INIT;
    const char *p = body->ptr;
    te_errno    rc = 0;

    if (p == NULL)
        return 0;

    while (*p != '\0')
    {
        unsigned long  size;
        char          *end = NULL;

        size = strtoul(p, &end, 16);
        if (end == p)
            break;

        p = strstr(end, "\r\n");
        if (p == NULL)
            break;
        p += 2;

        if (size == 0)
            break;

        if (p + size > body->ptr + body->len)
            size = (unsigned long)(body->ptr + body->len - p);

        rc = te_string_append_buf(&out, p, size);
        if (rc != 0)
            break;

        p += size;
        if (strncmp(p, "\r\n", 2) == 0)
            p += 2;
    }

    if (rc == 0)
    {
        te_string_free(body);
        *body = out;
    }
    else
    {
        te_string_free(&out);
    }

    return rc;
}

te_errno
tsapi_http_request(tsapi_session *sess, const char *method, const char *path,
                   const tsapi_http_field *headers, size_t headers_num,
                   const char *body_type, const void *body, size_t body_len,
                   tsapi_http_resp *resp)
{
    te_string  req = TE_STRING_INIT;
    te_string  raw = TE_STRING_INIT;
    char       value[TSAPI_HEADER_LEN];
    int        sock = -1;
    te_errno   rc;
    size_t     i;
    char      *sep;

    if (resp == NULL)
        return TE_RC(TE_TAPI, TE_EINVAL);

    resp->status = 0;

    rc = tsapi_str_append(&req, "%s %s HTTP/1.1\r\n", method, path);
    if (rc == 0)
        rc = tsapi_str_append(&req, "Host: %s:%u\r\n", tsapi_core_host(),
                              (unsigned int)tsapi_core_port());
    if (rc == 0)
        rc = tsapi_str_append(&req, "Connection: close\r\n");
    if (rc == 0)
        rc = tsapi_str_append(&req, "User-Agent: isabelle-ts\r\n");

    for (i = 0; rc == 0 && i < headers_num; i++)
        rc = tsapi_str_append(&req, "%s: %s\r\n", headers[i].name,
                              headers[i].value);

    if (rc == 0 && sess != NULL && sess->cookie[0] != '\0')
        rc = tsapi_str_append(&req, "Cookie: %s\r\n", sess->cookie);

    if (rc == 0 && body_type != NULL)
        rc = tsapi_str_append(&req, "Content-Type: %s\r\n", body_type);

    if (rc == 0)
        rc = tsapi_str_append(&req, "Content-Length: %zu\r\n\r\n",
                              body == NULL ? 0 : body_len);

    if (rc == 0 && body != NULL && body_len > 0)
        rc = te_string_append_buf(&req, body, body_len);

    if (rc != 0)
    {
        te_string_free(&req);
        return rc;
    }

    rc = tsapi_connect(&sock);
    if (rc != 0)
    {
        te_string_free(&req);
        return rc;
    }

    rc = tsapi_send_all(sock, req.ptr, req.len);
    te_string_free(&req);

    /* An early close is the answer arriving before the request ended. */
    if (TE_RC_GET_ERROR(rc) == TE_EPIPE)
        rc = 0;

    if (rc == 0)
        rc = tsapi_recv_all(sock, &raw);

    tsapi_disconnect(sock);

    if (rc != 0)
    {
        te_string_free(&raw);
        return rc;
    }

    if (raw.ptr == NULL || raw.len == 0)
    {
        te_string_free(&raw);
        ERROR("Empty response from the server");
        return TE_RC(TE_TAPI, TE_EPROTO);
    }

    if (sscanf(raw.ptr, "HTTP/%*d.%*d %d", &resp->status) != 1)
    {
        te_string_free(&raw);
        ERROR("Malformed status line in the response");
        return TE_RC(TE_TAPI, TE_EPROTO);
    }

    sep = strstr(raw.ptr, "\r\n\r\n");
    if (sep == NULL)
    {
        te_string_free(&raw);
        ERROR("No header/body separator in the response");
        return TE_RC(TE_TAPI, TE_EPROTO);
    }

    rc = te_string_append_buf(&resp->headers, raw.ptr,
                              (size_t)(sep - raw.ptr) + 2);
    if (rc == 0)
        rc = te_string_append_buf(&resp->body, sep + 4,
                                  raw.len - (size_t)(sep + 4 - raw.ptr));
    te_string_free(&raw);

    if (rc != 0)
    {
        tsapi_http_resp_free(resp);
        return rc;
    }

    if (tsapi_http_header(resp, "Transfer-Encoding", value,
                          sizeof(value)) == 0 &&
        tsapi_stristr(value, "chunked") != NULL)
    {
        rc = tsapi_dechunk(&resp->body);
        if (rc != 0)
        {
            tsapi_http_resp_free(resp);
            return rc;
        }
    }

    tsapi_cookies_collect(sess, resp->headers.ptr);

    RING("%s %s -> %d", method, path, resp->status);

    return 0;
}

te_errno
tsapi_http_raw(const void *request, size_t len, tsapi_http_resp *resp)
{
    te_string raw = TE_STRING_INIT;
    int       sock = -1;
    te_errno  rc;
    char     *sep;

    if (resp == NULL)
        return TE_RC(TE_TAPI, TE_EINVAL);

    resp->status = 0;

    rc = tsapi_connect(&sock);
    if (rc != 0)
        return rc;

    rc = tsapi_send_all(sock, request, len);
    if (TE_RC_GET_ERROR(rc) == TE_EPIPE)
        rc = 0;

    if (rc == 0)
        rc = tsapi_recv_all(sock, &raw);

    tsapi_disconnect(sock);

    if (rc != 0)
    {
        te_string_free(&raw);
        return rc;
    }

    if (raw.ptr == NULL || raw.len == 0)
    {
        te_string_free(&raw);
        return TE_RC(TE_TAPI, TE_EPROTO);
    }

    (void)sscanf(raw.ptr, "HTTP/%*d.%*d %d", &resp->status);

    sep = strstr(raw.ptr, "\r\n\r\n");
    if (sep == NULL)
    {
        rc = te_string_append_buf(&resp->body, raw.ptr, raw.len);
    }
    else
    {
        rc = te_string_append_buf(&resp->headers, raw.ptr,
                                  (size_t)(sep - raw.ptr) + 2);
        if (rc == 0)
            rc = te_string_append_buf(&resp->body, sep + 4,
                                      raw.len - (size_t)(sep + 4 - raw.ptr));
    }

    te_string_free(&raw);

    if (rc != 0)
        tsapi_http_resp_free(resp);

    return rc;
}

te_errno
tsapi_http_build_form(te_string *out, tsapi_session *sess, const char *path,
                      const tsapi_http_field *fields, size_t fields_num)
{
    te_string body = TE_STRING_INIT;
    te_errno  rc = 0;
    size_t    i;

    for (i = 0; rc == 0 && i < fields_num; i++)
    {
        rc = tsapi_str_append(&body,
                              "--" TSAPI_BOUNDARY "\r\n"
                              "Content-Disposition: form-data; name=\"%s\"\r\n"
                              "\r\n%s\r\n",
                              fields[i].name, fields[i].value);
    }
    if (rc == 0)
        rc = tsapi_str_append(&body, "--" TSAPI_BOUNDARY "--\r\n");

    if (rc == 0)
        rc = tsapi_str_append(out, "POST %s HTTP/1.1\r\n", path);
    if (rc == 0)
        rc = tsapi_str_append(out, "Host: %s:%u\r\n", tsapi_core_host(),
                              (unsigned int)tsapi_core_port());
    if (rc == 0)
        rc = tsapi_str_append(out, "Connection: close\r\n");
    if (rc == 0 && sess != NULL && sess->cookie[0] != '\0')
        rc = tsapi_str_append(out, "Cookie: %s\r\n", sess->cookie);
    if (rc == 0)
        rc = tsapi_str_append(out,
                              "Content-Type: multipart/form-data; "
                              "boundary=" TSAPI_BOUNDARY "\r\n");
    if (rc == 0)
        rc = tsapi_str_append(out, "Content-Length: %zu\r\n\r\n", body.len);
    if (rc == 0)
        rc = te_string_append_buf(out, body.ptr, body.len);

    te_string_free(&body);

    return rc;
}

te_errno
tsapi_http_read(rcf_rpc_server *pco, int sock, tsapi_http_resp *resp)
{
    te_string raw = TE_STRING_INIT;
    te_errno  rc;
    char     *sep;

    if (resp == NULL)
        return TE_RC(TE_TAPI, TE_EINVAL);

    resp->status = 0;

    rc = tsapi_recv_all_on(pco, sock, &raw);
    if (rc != 0)
    {
        te_string_free(&raw);
        return rc;
    }

    if (raw.ptr == NULL || raw.len == 0)
    {
        te_string_free(&raw);
        return TE_RC(TE_TAPI, TE_EPROTO);
    }

    if (sscanf(raw.ptr, "HTTP/%*d.%*d %d", &resp->status) != 1)
    {
        te_string_free(&raw);
        return TE_RC(TE_TAPI, TE_EPROTO);
    }

    sep = strstr(raw.ptr, "\r\n\r\n");
    if (sep == NULL)
    {
        rc = te_string_append_buf(&resp->body, raw.ptr, raw.len);
    }
    else
    {
        rc = te_string_append_buf(&resp->headers, raw.ptr,
                                  (size_t)(sep - raw.ptr) + 2);
        if (rc == 0)
            rc = te_string_append_buf(&resp->body, sep + 4,
                                      raw.len - (size_t)(sep + 4 - raw.ptr));
    }

    te_string_free(&raw);

    return rc;
}

te_errno
tsapi_http_get(tsapi_session *sess, const char *path, tsapi_http_resp *resp)
{
    return tsapi_http_request(sess, "GET", path, NULL, 0, NULL, NULL, 0,
                              resp);
}

te_errno
tsapi_http_post_form(tsapi_session *sess, const char *path,
                     const tsapi_http_field *fields, size_t fields_num,
                     tsapi_http_resp *resp)
{
    te_string body = TE_STRING_INIT;
    te_errno  rc = 0;
    size_t    i;

    for (i = 0; rc == 0 && i < fields_num; i++)
    {
        rc = tsapi_str_append(&body,
                              "--" TSAPI_BOUNDARY "\r\n"
                              "Content-Disposition: form-data; name=\"%s\"\r\n"
                              "\r\n%s\r\n",
                              fields[i].name, fields[i].value);
    }

    if (rc == 0)
        rc = tsapi_str_append(&body, "--" TSAPI_BOUNDARY "--\r\n");

    if (rc == 0)
    {
        rc = tsapi_http_request(sess, "POST", path, NULL, 0,
                                "multipart/form-data; boundary="
                                TSAPI_BOUNDARY,
                                body.ptr, body.len, resp);
    }

    te_string_free(&body);

    return rc;
}

te_errno
tsapi_http_post_upload(tsapi_session *sess, const char *path,
                       const char *item_json, const char *field,
                       const char *filename, const void *data, size_t len,
                       tsapi_http_resp *resp)
{
    te_string body = TE_STRING_INIT;
    te_errno  rc = 0;

    if (field == NULL || filename == NULL || (data == NULL && len != 0))
        return TE_RC(TE_TAPI, TE_EINVAL);

    if (item_json != NULL)
    {
        rc = tsapi_str_append(&body,
                              "--" TSAPI_BOUNDARY "\r\n"
                              "Content-Disposition: form-data; "
                              "name=\"item\"\r\n"
                              "\r\n%s\r\n",
                              item_json);
    }

    /*
     * The filename matters. The server saves an upload under the name the
     * part carries, and the security plugin picks the image decoder by that
     * name's extension; a part without one is stored under a generated name
     * with no extension at all, which no decoder claims.
     */
    if (rc == 0)
    {
        rc = tsapi_str_append(&body,
                              "--" TSAPI_BOUNDARY "\r\n"
                              "Content-Disposition: form-data; name=\"%s\"; "
                              "filename=\"%s\"\r\n"
                              "Content-Type: application/octet-stream\r\n"
                              "\r\n",
                              field, filename);
    }
    if (rc == 0 && len != 0)
        rc = te_string_append_buf(&body, data, len);
    if (rc == 0)
        rc = tsapi_str_append(&body, "\r\n--" TSAPI_BOUNDARY "--\r\n");

    if (rc == 0)
    {
        rc = tsapi_http_request(sess, "POST", path, NULL, 0,
                                "multipart/form-data; boundary="
                                TSAPI_BOUNDARY,
                                body.ptr, body.len, resp);
    }

    te_string_free(&body);

    return rc;
}

te_errno
tsapi_http_post_json(tsapi_session *sess, const char *path, const char *json,
                     tsapi_http_resp *resp)
{
    return tsapi_http_request(sess, "POST", path, NULL, 0,
                              json == NULL ? NULL : "application/json",
                              json, json == NULL ? 0 : strlen(json), resp);
}

te_errno
tsapi_http_header(const tsapi_http_resp *resp, const char *name, char *buf,
                  size_t len)
{
    const char *p;
    const char *eol;
    size_t      value_len;
    char        pattern[128];

    if (resp == NULL || resp->headers.ptr == NULL || buf == NULL)
        return TE_RC(TE_TAPI, TE_EINVAL);

    snprintf(pattern, sizeof(pattern), "\r\n%s:", name);

    p = tsapi_stristr(resp->headers.ptr, pattern);
    if (p == NULL)
        return TE_RC(TE_TAPI, TE_ENOENT);

    p += strlen(pattern);
    while (*p == ' ')
        p++;

    eol = strstr(p, "\r\n");
    if (eol == NULL)
        eol = p + strlen(p);

    value_len = (size_t)(eol - p);
    if (value_len >= len)
        value_len = len - 1;

    memcpy(buf, p, value_len);
    buf[value_len] = '\0';

    return 0;
}

te_bool
tsapi_http_body_has(const tsapi_http_resp *resp, const char *needle)
{
    if (resp == NULL || resp->body.ptr == NULL)
        return FALSE;

    return strstr(resp->body.ptr, needle) != NULL;
}

/**
 * Find the value of a JSON field in a body.
 *
 * @param resp  Response
 * @param key   Field name
 *
 * @return Pointer to the first character of the value or @c NULL.
 */
static const char *
tsapi_json_value(const tsapi_http_resp *resp, const char *key)
{
    char        pattern[256];
    const char *p;

    if (resp == NULL || resp->body.ptr == NULL)
        return NULL;

    snprintf(pattern, sizeof(pattern), "\"%s\"", key);

    p = strstr(resp->body.ptr, pattern);
    if (p == NULL)
        return NULL;

    p += strlen(pattern);
    while (*p == ' ')
        p++;
    if (*p != ':')
        return NULL;
    p++;
    while (*p == ' ')
        p++;

    return p;
}

/**
 * Append one code point to a buffer as UTF-8.
 *
 * @param[out]    buf   Buffer
 * @param[in]     len   Size of @p buf
 * @param[in,out] out   Current length of the string in @p buf
 * @param[in]     code  Code point
 */
static void
tsapi_utf8_append(char *buf, size_t len, size_t *out, unsigned int code)
{
    char     encoded[4];
    unsigned n = 0;
    unsigned i;

    if (code < 0x80)
    {
        encoded[n++] = (char)code;
    }
    else if (code < 0x800)
    {
        encoded[n++] = (char)(0xC0 | (code >> 6));
        encoded[n++] = (char)(0x80 | (code & 0x3F));
    }
    else
    {
        encoded[n++] = (char)(0xE0 | (code >> 12));
        encoded[n++] = (char)(0x80 | ((code >> 6) & 0x3F));
        encoded[n++] = (char)(0x80 | (code & 0x3F));
    }

    for (i = 0; i < n && *out + 1 < len; i++)
        buf[(*out)++] = encoded[i];
}

te_errno
tsapi_json_str(const tsapi_http_resp *resp, const char *key, char *buf,
               size_t len)
{
    const char *p = tsapi_json_value(resp, key);
    size_t      out = 0;

    if (buf == NULL || len == 0)
        return TE_RC(TE_TAPI, TE_EINVAL);

    if (p == NULL || *p != '"')
        return TE_RC(TE_TAPI, TE_ENOENT);

    p++;
    while (*p != '\0' && *p != '"' && out + 1 < len)
    {
        if (*p != '\\' || p[1] == '\0')
        {
            buf[out++] = *p++;
            continue;
        }

        /*
         * Decode the escape rather than dropping the backslash: a value that
         * was written with a newline in it comes back as the two characters
         * that spell one, and a comparison against the original has to see
         * the newline again.
         */
        p++;
        switch (*p)
        {
            case 'n': buf[out++] = '\n'; p++; break;
            case 't': buf[out++] = '\t'; p++; break;
            case 'r': buf[out++] = '\r'; p++; break;
            case 'b': buf[out++] = '\b'; p++; break;
            case 'f': buf[out++] = '\f'; p++; break;

            case 'u':
            {
                unsigned int code = 0;
                unsigned     i;

                p++;
                for (i = 0; i < 4 && isxdigit((unsigned char)*p); i++, p++)
                {
                    char digit = (char)tolower((unsigned char)*p);

                    code = code * 16 +
                           (unsigned int)(digit <= '9' ? digit - '0'
                                                       : digit - 'a' + 10);
                }
                tsapi_utf8_append(buf, len, &out, code);
                break;
            }

            /* Quote, backslash, slash and anything else stand for
             * themselves. */
            default:
                buf[out++] = *p++;
                break;
        }
    }
    buf[out] = '\0';

    return 0;
}

te_errno
tsapi_json_u64(const tsapi_http_resp *resp, const char *key, uint64_t *value)
{
    const char *p = tsapi_json_value(resp, key);

    if (value == NULL)
        return TE_RC(TE_TAPI, TE_EINVAL);

    if (p == NULL)
        return TE_RC(TE_TAPI, TE_ENOENT);

    if (*p == '"')
        p++;

    if (!isdigit((unsigned char)*p))
        return TE_RC(TE_TAPI, TE_EINVAL);

    *value = strtoull(p, NULL, 10);

    return 0;
}

te_bool
tsapi_json_bool(const tsapi_http_resp *resp, const char *key, te_bool dflt)
{
    const char *p = tsapi_json_value(resp, key);

    if (p == NULL)
        return dflt;

    if (strncmp(p, "true", 4) == 0)
        return TRUE;
    if (strncmp(p, "false", 5) == 0)
        return FALSE;

    return dflt;
}

te_bool
tsapi_json_array_has(const tsapi_http_resp *resp, const char *key,
                     const char *value)
{
    const char *p = tsapi_json_value(resp, key);
    const char *end;
    char        quoted[TSAPI_VALUE_LEN];
    const char *found;

    if (p == NULL || *p != '[')
        return FALSE;

    end = strchr(p, ']');
    if (end == NULL)
        return FALSE;

    snprintf(quoted, sizeof(quoted), "\"%s\"", value);

    found = strstr(p, quoted);

    return found != NULL && found < end;
}

te_errno
tsapi_url_encode(const char *value, te_string *out)
{
    static const char *unreserved = "-_.~";
    const char        *p;
    te_errno           rc = 0;

    if (value == NULL || out == NULL)
        return TE_RC(TE_TAPI, TE_EINVAL);

    for (p = value; rc == 0 && *p != '\0'; p++)
    {
        if (isalnum((unsigned char)*p) || strchr(unreserved, *p) != NULL)
            rc = te_string_append_buf(out, p, 1);
        else
            rc = tsapi_str_append(out, "%%%02X", (unsigned char)*p);
    }

    return rc;
}
