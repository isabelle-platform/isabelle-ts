/** @file
 * @brief Security Plugin Group
 *
 * The avatar routes: who may write one, and what comes back.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "sec/avatar"

#include <inttypes.h>
#include <stdint.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_string.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

#include "sec_common.h"

/** Name the upload declares. The extension is what picks the decoder. */
#define SEC_UPLOAD_NAME "avatar.png"

/** Form field the upload travels in - anything but @c item is a file. */
#define SEC_UPLOAD_FIELD "file"

/** Bytes that are not a picture, whatever the upload calls itself. */
#define SEC_NOT_AN_IMAGE "definitely not a picture"

/** What the iteration asks for. */
typedef enum sec_scenario {
    SEC_AVATAR_ANONYMOUS,       /**< Fetch one without logging in */
    SEC_AVATAR_OWN,             /**< Write and read back one's own */
    SEC_AVATAR_OTHER_AS_USER,   /**< Write somebody else's, as a plain user */
    SEC_AVATAR_OTHER_AS_ADMIN,  /**< Write somebody else's, as an admin */
    SEC_AVATAR_NOT_AN_IMAGE,    /**< Write something that is not a picture */
} sec_scenario;

#define SEC_SCENARIO_LIST \
    { "anonymous",      SEC_AVATAR_ANONYMOUS      }, \
    { "own",            SEC_AVATAR_OWN            }, \
    { "other_as_user",  SEC_AVATAR_OTHER_AS_USER  }, \
    { "other_as_admin", SEC_AVATAR_OTHER_AS_ADMIN }, \
    { "not_an_image",   SEC_AVATAR_NOT_AN_IMAGE   }

/**
 * Whether a response body is a PNG.
 *
 * @param resp  Response
 *
 * @return @c TRUE if the body starts with the PNG signature.
 */
static te_bool
body_is_png(const tsapi_http_resp *resp)
{
    static const char signature[] = "\x89PNG\r\n\x1a\n";

    if (resp->body.ptr == NULL || resp->body.len < sizeof(signature) - 1)
        return FALSE;

    return memcmp(resp->body.ptr, signature, sizeof(signature) - 1) == 0;
}

/**
 * Fetch an avatar.
 *
 * @param[in,out] sess    Session (may be @c NULL)
 * @param[in]     id      Identifier to ask for, as it goes in the query
 * @param[out]    resp    Response; released by the caller
 *
 * @return Status code.
 */
static te_errno
avatar_get(tsapi_session *sess, const char *id, tsapi_http_resp *resp)
{
    te_string path = TE_STRING_INIT;
    te_errno  rc;

    rc = te_string_append(&path, "/avatar?id=%s", id);
    if (rc == 0)
        rc = tsapi_http_get(sess, path.ptr, resp);

    te_string_free(&path);

    return rc;
}

/**
 * Upload an avatar.
 *
 * @param[in,out] sess  Session (may be @c NULL)
 * @param[in]     id    Identifier to write, as it goes in the query
 * @param[in]     data  Bytes to send
 * @param[in]     len   Number of bytes
 * @param[out]    resp  Response; released by the caller
 *
 * @return Status code.
 */
static te_errno
avatar_put(tsapi_session *sess, const char *id, const void *data, size_t len,
           tsapi_http_resp *resp)
{
    te_string path = TE_STRING_INIT;
    te_errno  rc;

    rc = te_string_append(&path, "/avatar/upload?id=%s", id);
    if (rc == 0)
    {
        rc = tsapi_http_post_upload(sess, path.ptr, NULL, SEC_UPLOAD_FIELD,
                                    SEC_UPLOAD_NAME, data, len, resp);
    }

    te_string_free(&path);

    return rc;
}

int
main(int argc, char **argv)
{
    sec_scenario    scenario;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    const uint8_t  *png;
    size_t          png_len = 0;
    uint64_t        other_id = UINT64_MAX;
    char            target[32];

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(scenario, SEC_SCENARIO_LIST);

    tsapi_evo_analysis_hint("The avatar routes are the plugin's own, and the "
                            "only place it serves a file. An upload is not "
                            "stored as it arrived: it is decoded, resized "
                            "and re-encoded, which is also what keeps a file "
                            "that only claims to be a picture out of the "
                            "store.");

    png = sec_png(&png_len);
    tsapi_session_init(&sess);

    switch (scenario)
    {
        case SEC_AVATAR_ANONYMOUS:
            TEST_STEP("Ask for an avatar without logging in");
            CHECK_RC(avatar_get(NULL, "me", &resp));
            RING("Anonymous fetch answered %d", resp.status);

            if (resp.status == 200)
                TEST_VERDICT("An avatar is served to a client that never "
                             "logged in");

            if (resp.status != 401 && resp.status != 403)
            {
                ERROR("Anonymous fetch answered %d, expected 401 or 403",
                      resp.status);
                TEST_VERDICT("An unauthenticated avatar request is refused "
                             "with an unexpected status");
            }
            break;

        case SEC_AVATAR_OWN:
            TEST_STEP("Log in as the seeded regular user");
            CHECK_RC(tsapi_core_login_user(&sess));

            TEST_STEP("Upload an avatar for the caller's own account");
            CHECK_RC(avatar_put(&sess, "me", png, png_len, &resp));
            if (resp.status != 200)
            {
                ERROR("Upload answered %d", resp.status);
                TEST_VERDICT("An account cannot set its own avatar");
            }

            TEST_STEP("Read it back");
            tsapi_http_resp_free(&resp);
            CHECK_RC(avatar_get(&sess, "me", &resp));
            if (resp.status != 200)
            {
                ERROR("Fetch answered %d", resp.status);
                TEST_VERDICT("An uploaded avatar cannot be read back");
            }

            RING("Avatar is %zu byte(s)", resp.body.len);
            if (!body_is_png(&resp))
                TEST_VERDICT("What comes back from the avatar route is not a "
                             "PNG");
            break;

        case SEC_AVATAR_OTHER_AS_USER:
            TEST_STEP("Log in as the seeded regular user");
            CHECK_RC(tsapi_core_login_user(&sess));

            TEST_STEP("Find the administrator's account");
            CHECK_RC(tsapi_core_user_find(&sess, tsapi_core_admin_login(),
                                          &other_id));
            TE_SPRINTF(target, "%" PRIu64, other_id);

            TEST_STEP("Upload an avatar for it");
            CHECK_RC(avatar_put(&sess, target, png, png_len, &resp));
            RING("Upload for a foreign account answered %d", resp.status);

            if (resp.status == 200)
                TEST_VERDICT("An ordinary account can replace another "
                             "account's avatar");

            if (resp.status != 401 && resp.status != 403)
            {
                ERROR("Upload answered %d, expected 401 or 403", resp.status);
                TEST_VERDICT("An avatar upload for a foreign account is "
                             "refused with an unexpected status");
            }
            break;

        case SEC_AVATAR_OTHER_AS_ADMIN:
            TEST_STEP("Log in as the administrator");
            CHECK_RC(tsapi_core_login_admin(&sess));

            TEST_STEP("Find the regular account");
            CHECK_RC(tsapi_core_user_find(&sess, tsapi_core_user_login(),
                                          &other_id));
            TE_SPRINTF(target, "%" PRIu64, other_id);

            TEST_STEP("Upload an avatar for it");
            CHECK_RC(avatar_put(&sess, target, png, png_len, &resp));
            if (resp.status != 200)
            {
                ERROR("Upload answered %d", resp.status);
                TEST_VERDICT("An administrator cannot set another account's "
                             "avatar");
            }

            TEST_STEP("Read it back");
            tsapi_http_resp_free(&resp);
            CHECK_RC(avatar_get(&sess, target, &resp));
            if (resp.status != 200 || !body_is_png(&resp))
            {
                ERROR("Fetch answered %d, %zu byte(s)", resp.status,
                      resp.body.len);
                TEST_VERDICT("An avatar an administrator uploaded cannot be "
                             "read back");
            }
            break;

        case SEC_AVATAR_NOT_AN_IMAGE:
            TEST_STEP("Log in as the seeded regular user");
            CHECK_RC(tsapi_core_login_user(&sess));

            TEST_STEP("Upload something that only claims to be a picture");
            /*
             * The name says PNG and the bytes do not. Storing it would put a
             * file of the client's choosing where every other client fetches
             * pictures from.
             */
            CHECK_RC(avatar_put(&sess, "me", SEC_NOT_AN_IMAGE,
                                strlen(SEC_NOT_AN_IMAGE), &resp));
            RING("Upload of a non-image answered %d", resp.status);

            if (resp.status == 200)
                TEST_VERDICT("A file that is not an image was accepted as an "
                             "avatar");

            if (resp.status != 400)
            {
                ERROR("Upload answered %d, expected 400", resp.status);
                TEST_VERDICT("A rejected avatar upload is refused with an "
                             "unexpected status");
            }
            break;

        default:
            TEST_FAIL("Unknown scenario value: %d", scenario);
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
