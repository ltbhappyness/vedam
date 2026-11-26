/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VTI_HOST_H
#define VTI_HOST_H

#include "vii/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef v_status_t (*vti_host_send_fn)(const vuint8_t *frame, vuint32_t len, void *user);
typedef v_status_t (*vti_host_recv_fn)(vuint8_t *frame, vuint32_t cap, vuint32_t *len, void *user);

/**
 * @brief Store @p send and @p recv on the next free remote HOST carrier.
 *
 * The pointers stay on that carrier. vedam_init does not listen on it. The
 * frame those functions see is the 4-byte length plus the codec message.
 *
 * @param[in] send Function that copies one frame out. Not NULL.
 * @param[in] recv Function that copies one frame in. Not NULL.
 * @param[in] user Pointer passed back to @p send and @p recv
 * @return V_STATUS_SUCCESS, V_STATUS_UNINITIALIZED, V_STATUS_INVALID_PARAMETER,
 *         V_STATUS_ITEM_ALREADY_EXISTS, or V_STATUS_NO_MEMORY.
 */
v_status_t vti_host_bind(vti_host_send_fn send, vti_host_recv_fn recv, void *user);

#ifdef __cplusplus
}
#endif

#endif /* VTI_HOST_H */
