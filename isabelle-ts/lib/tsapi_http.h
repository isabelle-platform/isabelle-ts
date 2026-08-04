/** @file
 * @brief TS API - HTTP client
 *
 * Minimal HTTP/1.1 client used to talk to the Isabelle Core REST API.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#ifndef __TSAPI_HTTP_H__
#define __TSAPI_HTTP_H__

#include "te_config.h"
#include "te_defs.h"
#include "te_errno.h"
#include "te_string.h"

struct rcf_rpc_server;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup tsapi_http HTTP client API
 * @ingroup isabelle_ts
 * @{
 *
 * @brief Dependency-free HTTP/1.1 client for the Isabelle Core API.
 *
 * The suite runs against a server that speaks plain HTTP, so the tests need
 * a request/response primitive and nothing else: no agents, no RPC, no
 * external client library. Every request is a fresh connection carrying
 * @c Connection: close, which keeps response framing trivial and makes each
 * test independent of the previous one at the transport level.
 *
 * Session state (the login cookie) lives in ::tsapi_session, so a test can
 * hold several identities at once - an admin and a plain user - and check
 * that the server treats them differently.
 */

/** Maximum length of the cookie jar kept per session. */
#define TSAPI_COOKIE_LEN        2048

/** Maximum length of a single header value returned to a test. */
#define TSAPI_HEADER_LEN        1024

/** Default receive timeout, seconds. */
#define TSAPI_HTTP_TIMEOUT_S    30

/**
 * Client session.
 *
 * Holds the cookies the server has set so far. An all-zero session is a
 * logged-out client; ::tsapi_session_init resets it back to that state.
 */
typedef struct tsapi_session {
    char cookie[TSAPI_COOKIE_LEN];  /**< "name=value; name=value" jar */
} tsapi_session;

/** Response of a single request. */
typedef struct tsapi_http_resp {
    int       status;   /**< HTTP status code */
    te_string headers;  /**< Raw header block, without the status line */
    te_string body;     /**< Response body, de-chunked if needed */
} tsapi_http_resp;

/** On-stack response initializer. */
#define TSAPI_HTTP_RESP_INIT { 0, TE_STRING_INIT, TE_STRING_INIT }

/** Name/value pair - a header, a query argument or a form field. */
typedef struct tsapi_http_field {
    const char *name;   /**< Field name */
    const char *value;  /**< Field value */
} tsapi_http_field;

/**
 * Set how long a request waits for an answer.
 *
 * A sweep that expects some requests to go unanswered cannot afford the
 * default: waiting half a minute per case turns a few hundred cases into an
 * afternoon.
 *
 * @param seconds  Timeout, or zero to restore the default
 */
extern void tsapi_http_timeout_set(unsigned int seconds);

/**
 * Reset a session to the logged-out state.
 *
 * @param[out] sess     Session to reset
 */
extern void tsapi_session_init(tsapi_session *sess);

/**
 * Cookie jar of a session, in the form a @c Cookie header carries.
 *
 * Tests that need to keep a credential around - to replay it later, or to
 * corrupt it and see what the server makes of that - read it here.
 *
 * @param[in] sess  Session
 *
 * @return Jar contents, empty for a logged-out session.
 */
extern const char *tsapi_session_cookie(const tsapi_session *sess);

/**
 * Replace the cookie jar of a session.
 *
 * @param[out] sess    Session
 * @param[in]  cookie  Jar contents, e.g. one captured earlier
 */
extern void tsapi_session_set_cookie(tsapi_session *sess, const char *cookie);

/**
 * Release the memory held by a response.
 *
 * Safe to call on an already released response, so it belongs in the
 * @c cleanup section of every test that issues a request.
 *
 * @param[in,out] resp  Response to release
 */
extern void tsapi_http_resp_free(tsapi_http_resp *resp);

/**
 * Issue an HTTP request and read the whole response.
 *
 * Cookies from @c Set-Cookie are folded back into @p sess, so a login
 * performed through this call authenticates every later call made with the
 * same session.
 *
 * @param[in,out] sess        Session (may be @c NULL for an anonymous call)
 * @param[in]     method      HTTP method, e.g. @c GET or @c POST
 * @param[in]     path        Path with the query string already appended
 * @param[in]     headers     Extra headers (may be @c NULL)
 * @param[in]     headers_num Number of extra headers
 * @param[in]     body_type   Value of @c Content-Type (@c NULL if no body)
 * @param[in]     body        Request body (@c NULL if no body)
 * @param[in]     body_len    Length of @p body
 * @param[out]    resp        Response; released by the caller
 *
 * @return Status code. Transport failures are errors; an HTTP error status
 *         is not - it is reported in @p resp.
 */
extern te_errno tsapi_http_request(tsapi_session *sess, const char *method,
                                   const char *path,
                                   const tsapi_http_field *headers,
                                   size_t headers_num,
                                   const char *body_type,
                                   const void *body, size_t body_len,
                                   tsapi_http_resp *resp);

/**
 * Send bytes to the server verbatim and read whatever comes back.
 *
 * Nothing is added and nothing is checked: the caller writes the request
 * itself, down to the request line and the framing. That is the only way to
 * ask what the server does with a request no well-behaved client would
 * build.
 *
 * @param[in]  request  Bytes to send
 * @param[in]  len      Length of @p request
 * @param[out] resp     Response; the status line may be absent, in which
 *                      case the status is left at zero and the body holds
 *                      whatever arrived
 *
 * @return Status code. A peer that closes without sending anything is
 *         reported as @c TE_EPROTO.
 */
extern te_errno tsapi_http_raw(const void *request, size_t len,
                               tsapi_http_resp *resp);

/**
 * Issue a GET request.
 *
 * @param[in,out] sess  Session (may be @c NULL)
 * @param[in]     path  Path with the query string
 * @param[out]    resp  Response
 *
 * @return Status code.
 */
extern te_errno tsapi_http_get(tsapi_session *sess, const char *path,
                               tsapi_http_resp *resp);

/**
 * Issue a POST request with a @c multipart/form-data body.
 *
 * This is the shape Isabelle Core expects for @c /login, @c /itm/edit and
 * @c /setting/edit.
 *
 * @param[in,out] sess       Session (may be @c NULL)
 * @param[in]     path       Path with the query string
 * @param[in]     fields     Form fields
 * @param[in]     fields_num Number of form fields
 * @param[out]    resp       Response
 *
 * @return Status code.
 */
extern te_errno tsapi_http_post_form(tsapi_session *sess, const char *path,
                                     const tsapi_http_field *fields,
                                     size_t fields_num,
                                     tsapi_http_resp *resp);

/**
 * Issue a POST request that carries a file.
 *
 * Isabelle Core sorts the parts of a multipart body by name: the part called
 * @c item is the JSON body of the request, and every other part is an upload,
 * saved under the file name the part declares. A plugin route that works on
 * uploads - avatars, say - therefore cannot be driven by
 * ::tsapi_http_post_form, whose parts carry no file name.
 *
 * @param[in,out] sess       Session (may be @c NULL)
 * @param[in]     path       Path with the query string
 * @param[in]     item_json  JSON body sent as the @c item part
 *                           (@c NULL to send none)
 * @param[in]     field      Name of the file part
 * @param[in]     filename   File name the part declares; the extension is
 *                           what tells the server's image decoder what it is
 *                           looking at
 * @param[in]     data       File contents
 * @param[in]     len        Length of @p data
 * @param[out]    resp       Response; released by the caller
 *
 * @return Status code.
 */
extern te_errno tsapi_http_post_upload(tsapi_session *sess, const char *path,
                                       const char *item_json,
                                       const char *field,
                                       const char *filename,
                                       const void *data, size_t len,
                                       tsapi_http_resp *resp);

/**
 * Issue a POST request with an @c application/json body.
 *
 * @param[in,out] sess  Session (may be @c NULL)
 * @param[in]     path  Path with the query string
 * @param[in]     json  JSON text (@c NULL means an empty body)
 * @param[out]    resp  Response
 *
 * @return Status code.
 */
extern te_errno tsapi_http_post_json(tsapi_session *sess, const char *path,
                                     const char *json,
                                     tsapi_http_resp *resp);

/**
 * An RPC server of the agent, addressed by index.
 *
 * Tests that need several clients at once take one server per client and
 * drive them itself - firing every request without waiting for the answers,
 * so the requests really do arrive together. That is the only way to ask the
 * server what it does with simultaneous work; a client that waits for each
 * answer before sending the next never asks the question.
 *
 * @param[in]  index  Client number
 * @param[out] pco    RPC server handle
 *
 * @return Status code.
 */
extern te_errno tsapi_http_pco_get(unsigned int index,
                                   struct rcf_rpc_server **pco);

/**
 * Open a connection to the server under test on a given RPC server.
 *
 * @param[in]  pco   RPC server of the agent
 * @param[out] sock  Connected socket on the agent
 *
 * @return Status code.
 */
extern te_errno tsapi_http_open(struct rcf_rpc_server *pco, int *sock);

/**
 * Close a connection opened by ::tsapi_http_open.
 *
 * @param pco   RPC server of the agent
 * @param sock  Socket on the agent
 */
extern void tsapi_http_close(struct rcf_rpc_server *pco, int sock);

/**
 * Build the bytes of a multipart request, ready to be written to a socket.
 *
 * @param[out] out        String the request is appended to
 * @param[in]  sess       Session whose cookies the request carries
 *                        (may be @c NULL)
 * @param[in]  path       Path with the query string
 * @param[in]  fields     Form fields
 * @param[in]  fields_num Number of form fields
 *
 * @return Status code.
 */
extern te_errno tsapi_http_build_form(te_string *out, tsapi_session *sess,
                                      const char *path,
                                      const tsapi_http_field *fields,
                                      size_t fields_num);

/**
 * Read and parse one answer from a socket on the agent.
 *
 * @param[in]  pco   RPC server of the agent
 * @param[in]  sock  Socket on the agent
 * @param[out] resp  Response; released by the caller
 *
 * @return Status code.
 */
extern te_errno tsapi_http_read(struct rcf_rpc_server *pco, int sock,
                                tsapi_http_resp *resp);

/**
 * Fetch a response header by name.
 *
 * @param[in]  resp  Response
 * @param[in]  name  Header name, matched case-insensitively
 * @param[out] buf   Buffer for the value
 * @param[in]  len   Size of @p buf
 *
 * @return Status code, @c TE_ENOENT if there is no such header.
 */
extern te_errno tsapi_http_header(const tsapi_http_resp *resp,
                                  const char *name, char *buf, size_t len);

/**
 * Check whether the response body contains a substring.
 *
 * @param[in] resp    Response
 * @param[in] needle  Substring to look for
 *
 * @return @c TRUE if the substring is present.
 */
extern te_bool tsapi_http_body_has(const tsapi_http_resp *resp,
                                   const char *needle);

/**
 * Read a string field out of a JSON response body.
 *
 * The parser is deliberately simple: it finds the first occurrence of
 * @c "key" followed by a colon and reads the string that follows. That is
 * enough for the flat responses this API returns and keeps the suite free of
 * a JSON dependency.
 *
 * @param[in]  resp  Response
 * @param[in]  key   Field name
 * @param[out] buf   Buffer for the value
 * @param[in]  len   Size of @p buf
 *
 * @return Status code, @c TE_ENOENT if the field is absent.
 */
extern te_errno tsapi_json_str(const tsapi_http_resp *resp, const char *key,
                               char *buf, size_t len);

/**
 * Read an unsigned integer field out of a JSON response body.
 *
 * Accepts both @c "key":42 and @c "key":"42" - Isabelle Core returns
 * identifiers as strings inside the @c data map of a process result.
 *
 * @param[in]  resp   Response
 * @param[in]  key    Field name
 * @param[out] value  Parsed value
 *
 * @return Status code, @c TE_ENOENT if the field is absent.
 */
extern te_errno tsapi_json_u64(const tsapi_http_resp *resp, const char *key,
                               uint64_t *value);

/**
 * Read a boolean field out of a JSON response body.
 *
 * @param[in] resp  Response
 * @param[in] key   Field name
 * @param[in] dflt  Value to return if the field is absent
 *
 * @return Parsed value or @p dflt.
 */
extern te_bool tsapi_json_bool(const tsapi_http_resp *resp, const char *key,
                               te_bool dflt);

/**
 * Check whether a JSON array field contains a given string.
 *
 * Looks only inside the array that follows @p key, so a value that also
 * appears elsewhere in the body - a role name that is part of an e-mail
 * address, say - cannot make the check pass by accident.
 *
 * @param[in] resp   Response
 * @param[in] key    Field name holding the array
 * @param[in] value  String to look for
 *
 * @return @c TRUE if the array contains @p value.
 */
extern te_bool tsapi_json_array_has(const tsapi_http_resp *resp,
                                    const char *key, const char *value);

/**
 * Percent-encode a string for use inside a query string.
 *
 * @param[in]     value  Value to encode
 * @param[in,out] out    String to append the encoded value to
 *
 * @return Status code.
 */
extern te_errno tsapi_url_encode(const char *value, te_string *out);

/** @} */ /* end of tsapi_http */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* !__TSAPI_HTTP_H__ */
