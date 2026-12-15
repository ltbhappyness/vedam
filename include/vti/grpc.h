/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VTI_GRPC_H
#define VTI_GRPC_H

#include "vti/vti.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Operations for gRPC on TCP. */
extern const vti_ops_t vti_grpc_tcp_ops;

/** @brief Operations for gRPC on a Unix socket. */
extern const vti_ops_t vti_grpc_uds_ops;

/**
 * @brief Bound address of a gRPC listen descriptor.
 *
 * @param[in] desc Listen descriptor
 * @return Bound string, or NULL.
 */
const char *vti_grpc_bound(vti_desc_t *desc);

/**
 * @brief Copy the peer of the last gRPC call on @p desc.
 *
 * @param[in]  desc Listen descriptor
 * @param[out] buf  Destination
 * @param[in]  cap  Size of @p buf
 * @return V_STATUS_SUCCESS, or V_STATUS_NOT_SUPPORTED when @p desc is not listening.
 */
v_status_t vti_grpc_last_peer(vti_desc_t *desc, char *buf, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* VTI_GRPC_H */
