/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#define _GNU_SOURCE

#include "platform/dl.h"

#include <dlfcn.h>
#include <stdio.h>

/**
 * @brief Load a shared module. A loaded module stays mapped until the process exits.
 *
 * @param[in]  path File name or path
 * @param[out] out  Module handle
 * @return V_STATUS_SUCCESS, V_STATUS_NOT_SUPPORTED when the platform cannot load modules, or
 *         V_STATUS_ITEM_NOT_FOUND when the file or one of its libraries is missing.
 */
v_status_t vplatform_dl_open(const char *path, struct vplatform_dl **out)
{
    void *handle;
    const char *err;

    if (path == NULL || out == NULL) {
        return V_STATUS_ITEM_NOT_FOUND;
    }
    handle = dlopen(path, RTLD_NOW | RTLD_LOCAL | RTLD_NODELETE);
    if (handle == NULL) {
        err = dlerror();
        if (err != NULL) {
            fprintf(stdout, "info %s:%u %s\n", __func__, (unsigned)__LINE__, err);
        }
        return V_STATUS_ITEM_NOT_FOUND;
    }
    *out = (struct vplatform_dl *)handle;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Address of @p name in @p dl, or NULL.
 *
 * @param[in] dl   Module from vplatform_dl_open
 * @param[in] name Symbol name
 * @return The symbol address, or NULL.
 */
void *vplatform_dl_sym(struct vplatform_dl *dl, const char *name)
{
    if (dl == NULL || name == NULL) {
        return NULL;
    }
    return dlsym((void *)dl, name);
}
