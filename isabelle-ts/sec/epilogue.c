/** @file
 * @brief Security Plugin Group
 *
 * Security group epilogue.
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "sec/epilogue"

#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>

#include "te_config.h"
#include "tapi_test.h"
#include "tsapi_core.h"
#include "tsapi_evo.h"
#include "tsapi_http.h"

#include "sec_common.h"

int
main(int argc, char **argv)
{
    tsapi_session       admin;
    const char * const *logins;
    size_t              num = 0;
    size_t              i;

    TEST_START;

    tsapi_evo_analysis_hint("Security group epilogue. Removing the accounts "
                            "the group provisions, in case a test died "
                            "before its own cleanup ran.");

    TEST_STEP("Log in as the administrator");
    tsapi_session_init(&admin);
    if (tsapi_core_login_admin(&admin) != 0)
        TEST_VERDICT("Seeded administrator cannot log in");

    TEST_STEP("Remove whatever the group left behind");
    /*
     * An account that outlives its test holds a login and an e-mail, and the
     * uniqueness rule makes the next run refuse to provision them again -
     * turning one failed iteration into a group that never passes until
     * somebody drops the database by hand.
     */
    logins = sec_accounts(&num);
    for (i = 0; i < num; i++)
        sec_account_drop(&admin, logins[i]);

    TEST_SUCCESS;

cleanup:

    TEST_END;
}
