/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VTI_CONNECT_H
#define VTI_CONNECT_H

#include "vti/vti.h"

extern const vti_ops_t vti_connect_ops;

/** @brief Operations for Connect on HTTP/3. */
extern const vti_ops_t vti_h3_ops;

/**
 * @brief Bound address of a Connect listen descriptor.
 *
 * @param[in] desc Listen descriptor
 * @return Host and port, or NULL when @p desc is not listening.
 */
const char *vti_connect_bound(vti_desc_t *desc);

/**
 * @brief Bound address of an HTTP/3 listen descriptor.
 *
 * @param[in] desc Listen descriptor
 * @return Host and port, or NULL when @p desc is not listening.
 */
const char *vti_h3_bound(vti_desc_t *desc);

#endif /* VTI_CONNECT_H */
