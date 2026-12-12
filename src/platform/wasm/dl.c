/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "platform/dl.h"

/**
 * @brief Refuse to load a module.
 *
 * @param[in]  path Unused
 * @param[out] out  Set to NULL when not NULL
 * @return V_STATUS_NOT_SUPPORTED.
 */
v_status_t vplatform_dl_open(const char *path, struct vplatform_dl **out)
{
    (void)path;
    if (out != NULL) {
        *out = NULL;
    }
    return V_STATUS_NOT_SUPPORTED;
}

/**
 * @brief Refuse to look up a symbol.
 *
 * @param[in] dl   Unused
 * @param[in] name Unused
 * @return NULL.
 */
void *vplatform_dl_sym(struct vplatform_dl *dl, const char *name)
{
    (void)dl;
    (void)name;
    return NULL;
}
