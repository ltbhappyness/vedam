/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef V_PLATFORM_DL_H
#define V_PLATFORM_DL_H

#include "api/vi/types.h"

struct vplatform_dl;

/**
 * @brief Load a shared module. A loaded module stays mapped until the process exits.
 *
 * @param[in]  path File name or path
 * @param[out] out  Module handle
 * @return V_STATUS_SUCCESS, V_STATUS_NOT_SUPPORTED when the platform cannot load modules, or
 *         V_STATUS_ITEM_NOT_FOUND when the file or one of its libraries is missing.
 */
v_status_t vplatform_dl_open(const char *path, struct vplatform_dl **out);

/** @brief Address of @p name in @p dl, or NULL. */
void *vplatform_dl_sym(struct vplatform_dl *dl, const char *name);

#endif
