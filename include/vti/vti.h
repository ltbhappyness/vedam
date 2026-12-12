/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VTI_VTI_H
#define VTI_VTI_H

#include "vii/types.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { VTI_LINK_LOCAL = 0, VTI_LINK_IPC = 1, VTI_LINK_REMOTE = 2, VTI_LINK_COUNT = 3 };

typedef enum vti_carrier_kind {
    VTI_CARRIER_KIND_DIRECT = 0,
    VTI_CARRIER_KIND_UDS = 1,
    VTI_CARRIER_KIND_H2 = 2,
    VTI_CARRIER_KIND_H3 = 3,
    VTI_CARRIER_KIND_COAP = 4,
    VTI_CARRIER_KIND_HOST = 5,
    VTI_CARRIER_KIND_CONNECT = 6,
    VTI_CARRIER_KIND_GRPC_UDS = 7,
    VTI_CARRIER_KIND_COUNT
} vti_carrier_kind_t;

typedef struct vti_desc vti_desc_t;

/**
 * @brief Hooks for one concrete transport. Private state is vti_desc_t.ctx.
 */
typedef struct vti_ops {
    v_status_t (*close)(vti_desc_t *desc);
    v_status_t (*listen)(vti_desc_t *desc, const char *address);
    v_status_t (*accept)(vti_desc_t *desc, vti_desc_t **client);
    v_status_t (*connect)(vti_desc_t *desc, const char *address);
    v_status_t (*call)(vti_desc_t *desc, vii_msg_t *msg);
} vti_ops_t;

extern const vti_ops_t vti_absent_ops;

/**
 * @brief Socket-like transport endpoint.
 *
 * The caller that opened the descriptor closes it. Subscribe does not store
 * it on the node.
 */
struct vti_desc {
    const vti_ops_t *ops;
    void *ctx;
    int link;
    vti_carrier_kind_t kind;
};

/**
 * @brief Empty descriptor for one carrier kind on @p link.
 *
 * The address is applied later by vti_listen or vti_connect. This is the only
 * open. A call on a descriptor that already exists does not allocate.
 *
 * @param[in] link         VTI_LINK_LOCAL, VTI_LINK_IPC, or VTI_LINK_REMOTE.
 * @param[in] carrier_kind Kind to open.
 * @return A new descriptor, or NULL when the node, the link, or the kind is absent.
 */
vti_desc_t *vti_open(int link, vti_carrier_kind_t carrier_kind);

/** @brief Close @p desc. The caller that opened it closes it. */
void vti_close(vti_desc_t *desc);

/** @brief Bind @p desc and wait for callers. */
v_status_t vti_listen(vti_desc_t *desc, const char *address);

/** @brief Accept one caller. The listen thread owns this for byte transports. */
v_status_t vti_accept(vti_desc_t *desc, vti_desc_t **client);

/** @brief Dial @p address. The result is a sender descriptor. */
v_status_t vti_connect(vti_desc_t *desc, const char *address);

/**
 * @brief One verb on @p desc.
 *
 * Runs the verb and writes values and per-attribute status codes into
 * @p msg->msg. Does not close @p desc; the caller that opened it closes it.
 */
v_status_t vti_call(vti_desc_t *desc, vii_msg_t *msg);

#ifdef __cplusplus
}
#endif

#endif /* VTI_VTI_H */
