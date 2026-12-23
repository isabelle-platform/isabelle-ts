/** @file
 * @brief Security Plugin Group
 *
 * What a client may learn about accounts that are not its own.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "sec/user_hiding"

#include <inttypes.h>
#include <stdint.h>
#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

/** Which account makes the calls. */
typedef enum sec_role {
    SEC_ROLE_ADMIN,     /**< The seeded administrator */
    SEC_ROLE_USER,      /**< The seeded ordinary account */
} sec_role;

#define SEC_ROLE_LIST \
    { "admin", SEC_ROLE_ADMIN }, \
    { "user",  SEC_ROLE_USER  }

/** Identifier no account has. */
#define SEC_NO_SUCH_ID 999999

/**
 * Fail the test if a listing answer carries a credential.
 *
 * @param resp  Listing response
 * @param what  What was asked for, for the verdict
 */
static void
check_no_credentials(const tsapi_http_resp *resp, const char *what)
{
    if (tsapi_http_body_has(resp, "\"password\""))
    {
        RING("Response body: %s", resp->body.ptr);
        ERROR("%s carried a password hash", what);
        TEST_VERDICT("An account listing carried a stored password hash");
    }

    if (tsapi_http_body_has(resp, "\"salt\""))
    {
        RING("Response body: %s", resp->body.ptr);
        ERROR("%s carried a salt", what);
        TEST_VERDICT("An account listing carried a password salt");
    }
}

int
main(int argc, char **argv)
{
    sec_role        role;
    const char     *own_login;
    const char     *other_login;
    tsapi_session   sess;
    tsapi_http_resp resp = TSAPI_HTTP_RESP_INIT;
    uint64_t        own_id = UINT64_MAX;
    uint64_t        other_id = UINT64_MAX;
    uint64_t        ids[16];
    size_t          num = 0;

    TEST_START;

    TEST_STEP("Parse test parameters");
    TEST_GET_ENUM_PARAM(role, SEC_ROLE_LIST);

    tsapi_evo_analysis_hint("The account collection is served by the same "
                            "listing endpoint as everything else, so what a "
                            "client may read of it is decided by a filter "
                            "hook rather than by the endpoint. The question "
                            "is what that hook leaves in the answer.");

    if (role == SEC_ROLE_ADMIN)
    {
        own_login = tsapi_core_admin_login();
        other_login = tsapi_core_user_login();
    }
    else
    {
        own_login = tsapi_core_user_login();
        other_login = tsapi_core_admin_login();
    }

    TEST_STEP("Log in");
    tsapi_session_init(&sess);
    if (role == SEC_ROLE_ADMIN)
        CHECK_RC(tsapi_core_login_admin(&sess));
    else
        CHECK_RC(tsapi_core_login_user(&sess));

    TEST_STEP("Find the accounts this iteration is about");
    CHECK_RC(tsapi_core_user_find(&sess, own_login, &own_id));
    CHECK_RC(tsapi_core_user_find(&sess, other_login, &other_id));
    RING("Own account is id %" PRIu64 ", the other one is id %" PRIu64,
         own_id, other_id);

    TEST_STEP("Read the other account by identifier");
    CHECK_RC(tsapi_core_item_get(&sess, "user", other_id, &resp));

    if (role == SEC_ROLE_ADMIN)
    {
        if (resp.status != 200)
            TEST_VERDICT("Reading an account by identifier failed");

        CHECK_RC(tsapi_core_list_ids(&resp, ids, TE_ARRAY_LEN(ids), &num));
        if (num != 1 || ids[0] != other_id)
            TEST_VERDICT("An administrator cannot read another account");

        /*
         * The interesting half: an administrator is handed the record, and
         * still not the credential in it. Plain core exempts admins from
         * redaction, so this is the plugin's doing.
         */
        check_no_credentials(&resp, "an administrator's read of another "
                                    "account");
    }
    else
    {
        int hidden = resp.status;

        /* What is withheld must look like what is not there. */
        tsapi_http_resp_free(&resp);
        CHECK_RC(tsapi_core_item_get(&sess, "user", SEC_NO_SUCH_ID, &resp));
        RING("Another account answered %d, a missing one %d", hidden,
             resp.status);
        if (hidden == 200)
            TEST_VERDICT("An ordinary account can read another account");
        if (hidden != resp.status)
            TEST_VERDICT("A withheld account can be told from a missing one");
    }

    TEST_STEP("Read the caller's own account");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_core_item_get(&sess, "user", own_id, &resp));
    if (resp.status != 200)
        TEST_VERDICT("An account cannot read itself back");

    CHECK_RC(tsapi_core_list_ids(&resp, ids, TE_ARRAY_LEN(ids), &num));
    if (num != 1 || ids[0] != own_id)
        TEST_VERDICT("An account is missing from its own read");

    check_no_credentials(&resp, "an account's read of itself");

    TEST_STEP("List the whole collection");
    tsapi_http_resp_free(&resp);
    CHECK_RC(tsapi_core_item_list(&sess, "user", "sort_key=id", &resp));
    if (resp.status != 200)
        TEST_VERDICT("Listing the account collection failed");

    CHECK_RC(tsapi_core_list_ids(&resp, ids, TE_ARRAY_LEN(ids), &num));
    RING("Listing holds %zu account(s)", num);
    if (num == 0)
        TEST_VERDICT("Listing the account collection returned nothing");

    check_no_credentials(&resp, "a listing of the account collection");

    /*
     * A listing is a name-picker: it is what a screen showing "assigned to"
     * reads. Names are the whole of what it needs, and an e-mail is a login,
     * so handing one out turns any account into an enumeration of the
     * credentials of every other. An administrator is the exception: that
     * listing is how they tell the accounts apart.
     */
    if (role != SEC_ROLE_ADMIN && tsapi_http_body_has(&resp, "\"email\""))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("A listing of the account collection carried an e-mail "
                     "address");
    }

    if (role != SEC_ROLE_ADMIN && tsapi_http_body_has(&resp, "\"login\""))
    {
        RING("Response body: %s", resp.body.ptr);
        TEST_VERDICT("A listing of the account collection carried a login");
    }

    TEST_SUCCESS;

cleanup:

    tsapi_http_resp_free(&resp);

    TEST_END;
}
