/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VTI_UDS_H
#define VTI_UDS_H

#include "vti/vti.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

extern const vti_ops_t vti_uds_ops;

/**
 * @brief Write this process's unix listen path into @p buf.
 *
 * The path is $XDG_RUNTIME_DIR/vedam/vedamd.sock when that directory variable
 * is set, and /tmp/vedam-<uid>/vedamd.sock otherwise. The node name is the
 * fixed string vedamd.
 *
 * @param[out] buf Buffer for the path
 * @param[in]  cap Size of @p buf, including the NUL
 * @return 0 on success, -1 when @p buf is too small or missing.
 */
int vti_uds_path(char *buf, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* VTI_UDS_H */
