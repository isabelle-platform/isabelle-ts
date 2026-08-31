/** @file
 * @brief TS API - compatibility with the Test Environment in use
 *
 * Copyright (C) 2026 Interpretica Unipessoal Lda
 *
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#ifndef __TSAPI_COMPAT_H__
#define __TSAPI_COMPAT_H__

#include <stdarg.h>

#include "te_config.h"
#include "te_defs.h"
#include "te_errno.h"
#include "te_string.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @defgroup tsapi_compat TE compatibility
 * @ingroup isabelle_ts
 * @{
 *
 * @brief One shim, for one thing that moved.
 *
 * `te_string_append` used to return a status and now returns nothing: the
 * only failure it ever reported was an allocation failure, which TE now
 * treats as fatal. The suite is written around a status - `rc = append(...)`,
 * then a chain of `if (rc == 0)` - and that shape is worth keeping, because
 * the alternative is a hundred bare calls whose failure nobody would notice
 * if the API moved back.
 *
 * So: one wrapper that always succeeds, used everywhere the suite builds a
 * string. If a future TE reports a failure again, this is the one place that
 * has to learn about it.
 */

/** Append to a string, reporting the success TE no longer reports. */
static inline te_errno
tsapi_str_append(te_string *str, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    te_string_append_va(str, fmt, ap);
    va_end(ap);

    return 0;
}

/**@} <!-- END tsapi_compat --> */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* __TSAPI_COMPAT_H__ */
