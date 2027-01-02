/** @file
 * @brief TS API - the store behind the server under test
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author midair <midair@localhost>
 */

#include <ctype.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "te_config.h"
#include "te_defs.h"
#include "te_errno.h"
#include "te_str.h"
#include "te_string.h"
#include "logger_api.h"
#include "rcf_api.h"
#include "rcf_rpc.h"
#include "tapi_file.h"
#include "tapi_job.h"
#include "tapi_job_factory_rpc.h"

#include "tsapi_core.h"
#include "tsapi_http.h"
#include "tsapi_store.h"

/** How long the database query may take, milliseconds. */
#define TSAPI_STORE_QUERY_MS 20000

/** Words that mark a field as carrying a credential. */
static const char *const tsapi_credential_words[] = {
    "password", "passwd", "secret", "token", "salt", "otp", "api_key",
    "apikey", "credential",
};

uint64_t
tsapi_now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);

    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

te_bool
tsapi_http_credential_key(const tsapi_http_resp *resp, char *key, size_t len)
{
    const char *p;

    if (resp == NULL || resp->body.ptr == NULL)
        return FALSE;

    for (p = resp->body.ptr; (p = strchr(p, '"')) != NULL; )
    {
        const char *end = strchr(p + 1, '"');
        char        name[128];
        size_t      n;
        size_t      i;

        if (end == NULL)
            break;

        n = (size_t)(end - p - 1);
        p = end + 1;

        /* Only a string followed by a colon is a key. */
        if (*p != ':' || n == 0 || n >= sizeof(name))
            continue;

        for (i = 0; i < n; i++)
            name[i] = (char)tolower((unsigned char)end[-(long)n + (long)i]);
        name[n] = '\0';

        for (i = 0; i < TE_ARRAY_LEN(tsapi_credential_words); i++)
        {
            if (strstr(name, tsapi_credential_words[i]) != NULL)
            {
                if (key != NULL && len > 0)
                    te_strlcpy(key, name, len);
                return TRUE;
            }
        }
    }

    return FALSE;
}

/**
 * Pick the code out of a file-store record.
 *
 * @param[in]  text  Content of the record file
 * @param[out] code  Buffer for the code
 * @param[in]  len   Size of @p code
 */
static void
tsapi_store_file_otp(const char *text, char *code, size_t len,
                     uint64_t *attempts)
{
    tsapi_http_resp fake = TSAPI_HTTP_RESP_INIT;

    code[0] = '\0';
    if (te_string_append(&fake.body, "%s", text) == 0)
        (void)tsapi_json_str(&fake, "otp", code, len);
    if (attempts != NULL && tsapi_json_u64(&fake, "otp_attempts", attempts) != 0)
        *attempts = 0;
    tsapi_http_resp_free(&fake);
}

/**
 * Ask the Mongo database for the code.
 *
 * @param[in]  id    Account identifier
 * @param[out] code  Buffer for the code
 * @param[in]  len   Size of @p code
 *
 * @return Status code.
 */
static te_errno
tsapi_store_mongo_otp(uint64_t id, char *code, size_t len,
                      uint64_t *attempts)
{
    rcf_rpc_server     *pco = NULL;
    tapi_job_factory_t *factory = NULL;
    tapi_job_t         *job = NULL;
    tapi_job_channel_t *out = NULL;
    tapi_job_channel_t *filter = NULL;
    tapi_job_status_t   status;
    tapi_job_buffer_t   buffer = TAPI_JOB_BUFFER_INIT;
    te_string           target = TE_STRING_INIT;
    te_string           script = TE_STRING_INIT;
    te_errno            rc;

    memset(&status, 0, sizeof(status));
    code[0] = '\0';

    rc = te_string_append(&target, "%s/%s",
                          tsapi_core_env("TE_ISABELLE_DB_URL",
                                         "mongodb://127.0.0.1:27017"),
                          tsapi_core_env("TE_ISABELLE_DB", "isabelle_ts"));
    if (rc == 0)
        rc = te_string_append(&script,
                              "var d = db.user.findOne({id: %" PRIu64 "});"
                              "print('OTP=[' + ((d && d.strs && d.strs.otp)"
                              " ? d.strs.otp : '') + ';' + "
                              "((d && d.u64s && d.u64s.otp_attempts)"
                              " ? d.u64s.otp_attempts : 0) + ']');", id);
    if (rc == 0)
        rc = rcf_rpc_server_create(tsapi_core_ta(), "pco_ts_store", &pco);
    if (rc == 0)
        rc = tapi_job_factory_rpc_create(pco, &factory);
    if (rc == 0)
    {
        tapi_job_simple_desc_t desc = {
            .program = "mongosh",
            .argv = (const char *[]){ "mongosh", "--quiet", target.ptr,
                                      "--eval", script.ptr, NULL },
            .job_loc = &job,
            .stdout_loc = &out,
            .filters = TAPI_JOB_SIMPLE_FILTERS(
                {
                    .use_stdout = true,
                    .readable = true,
                    .re = "OTP=\\[([^\\]]*)\\]",
                    .extract = 1,
                    .filter_var = &filter,
                }
            ),
        };

        rc = tapi_job_simple_create(factory, &desc);
    }
    if (rc == 0)
        rc = tapi_job_start(job);
    if (rc == 0)
        rc = tapi_job_wait(job, TSAPI_STORE_QUERY_MS, &status);
    if (rc == 0 &&
        (status.type != TAPI_JOB_STATUS_EXITED || status.value != 0))
        rc = TE_RC(TE_TAPI, TE_ENOENT);
    if (rc == 0)
        rc = tapi_job_receive(TAPI_JOB_CHANNEL_SET(filter),
                              TSAPI_STORE_QUERY_MS, &buffer);
    if (rc == 0 && buffer.data.ptr != NULL)
    {
        char *sep = strchr(buffer.data.ptr, ';');

        if (sep != NULL)
        {
            *sep = '\0';
            if (attempts != NULL)
                *attempts = strtoull(sep + 1, NULL, 10);
        }
        te_strlcpy(code, buffer.data.ptr, len);
    }

    te_string_free(&buffer.data);
    te_string_free(&target);
    te_string_free(&script);
    if (job != NULL)
        (void)tapi_job_destroy(job, -1);
    if (factory != NULL)
        tapi_job_factory_destroy(factory);

    return rc;
}

te_errno
tsapi_store_user_otp(uint64_t id, char *code, size_t len, uint64_t *attempts)
{
    const char *datadir = tsapi_core_env("TE_ISABELLE_DATADIR", "");
    te_errno    rc;

    if (code == NULL || len == 0)
        return TE_RC(TE_TAPI, TE_EINVAL);
    code[0] = '\0';
    if (attempts != NULL)
        *attempts = 0;

    /* A file store keeps one file per record. */
    if (*datadir != '\0')
    {
        char  path[512];
        char *text = NULL;

        snprintf(path, sizeof(path), "%s/collection/user/%" PRIu64, datadir,
                 id);
        if (tapi_file_read_ta(tsapi_core_ta(), path, &text) == 0 &&
            text != NULL)
        {
            tsapi_store_file_otp(text, code, len, attempts);
            free(text);
            RING("Read the code from the file store");
            return 0;
        }
        free(text);
    }

    rc = tsapi_store_mongo_otp(id, code, len, attempts);
    if (rc != 0)
    {
        RING("No store could be read for the code, rc %r", rc);
        return TE_RC(TE_TAPI, TE_ENOENT);
    }
    RING("Read the code from the Mongo store");

    return 0;
}
