/** @file
 * @brief Security Plugin Group
 *
 * What the tests of the group share: the accounts they provision, and a
 * picture small enough to paste into a source file.
 *
 * Everything here is a function rather than a file-scope object, so that a
 * test which needs only one of them still compiles under @c werror.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#ifndef __SEC_COMMON_H__
#define __SEC_COMMON_H__

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>

#include "te_config.h"
#include "te_defs.h"
#include "tapi_test.h"
#include "tsapi_core.h"

/** E-mail of a provisioned account, derived from its login. */
#define SEC_EMAIL(login) login "@isabelle.test"

/** Role flags a provisioned account gets: usable, not privileged. */
#define SEC_PLAIN_ROLE "{\"role_is_active\":true}"

/**
 * Accounts the group provisions.
 *
 * Every test removes what it created, so this list is what the epilogue
 * sweeps up after a test that died before it got that far. Kept in one place
 * because an account left behind holding a login or an e-mail makes the next
 * run of @c unique_identity fail for the wrong reason.
 *
 * @param[out] num  Number of logins
 *
 * @return Array of logins.
 */
static inline const char * const *
sec_accounts(size_t *num)
{
    static const char * const logins[] = {
        "tssec_pw_ok",
        "tssec_pw_wrong_old",
        "tssec_pw_mismatch",
        "tssec_pw_direct",
        "tssec_pw_foreign",
        "tssec_pw_victim",
        "tssec_uniq_base",
        "tssec_uniq_fresh",
        "tssec_uniq_dup_login",
        "tssec_uniq_dup_email",
        "tssec_uniq_empty_email",
    };

    *num = TE_ARRAY_LEN(logins);

    return logins;
}

/**
 * A 1x1 RGBA PNG.
 *
 * The avatar route decodes what it is given and re-encodes it at up to
 * 256x256, so a test only needs an image the decoder accepts; being the
 * smallest one there is keeps it in the source rather than in a data file.
 *
 * @param[out] len  Size of the image, bytes
 *
 * @return Image bytes.
 */
static inline const uint8_t *
sec_png(size_t *len)
{
    static const uint8_t png[] = {
        0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00,
        0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00,
        0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1f, 0x15, 0xc4, 0x89,
        0x00, 0x00, 0x00, 0x0d, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63,
        0xf8, 0xcf, 0xc0, 0xf0, 0x1f, 0x00, 0x05, 0x00, 0x01, 0xff, 0x56,
        0xc7, 0x2f, 0x0d, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44,
        0xae, 0x42, 0x60, 0x82,
    };

    *len = sizeof(png);

    return png;
}

/**
 * Remove an account if it is there, saying nothing if it is not.
 *
 * @param admin  Session of an administrator
 * @param login  Login of the account
 */
static inline void
sec_account_drop(tsapi_session *admin, const char *login)
{
    uint64_t id;

    if (tsapi_core_user_find(admin, login, &id) == 0)
    {
        RING("Removing account %s (id %" PRIu64 ")", login, id);
        (void)tsapi_core_user_del(admin, id);
    }
}

#endif /* !__SEC_COMMON_H__ */
