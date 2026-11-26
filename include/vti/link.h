/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VTI_LINK_H
#define VTI_LINK_H

#include "platform/thread.h"
#include "vti/vti.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief One carrier or one connection on a link.
 *
 * @p rx is the listen descriptor the node owns. @p conn is a connection
 * pointer appended by accept or connect. @p own_conn is set when the node
 * closes @p conn.
 */
struct vti_carrier {
    const vti_ops_t *ops;
    vti_desc_t *rx;
    vti_desc_t *conn;
    vti_carrier_kind_t carrier_kind;
    vuint8_t opened;
    vuint8_t own_conn;
};

/**
 * @brief Pointer array of carriers. The table grows when a carrier is added.
 */
struct vti_link {
    struct vti_carrier **carrier;
    vuint32_t count;
    vuint32_t room;
    vplatform_mutex_t mu;
};

/**
 * @brief Free carriers and the pointer table.
 *
 * Does not close descriptors. The caller closes those first.
 *
 * @param[in,out] link Link, or NULL.
 */
void vti_link_free(struct vti_link *link);

/**
 * @brief Free any carriers, then prepare the link exclusion.
 *
 * @param[in,out] link Link, or NULL.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vti_link_reset(struct vti_link *link);

/**
 * @brief Append one carrier.
 *
 * The pointer table grows by allocating a larger table. A call that already
 * holds a descriptor does not use this.
 *
 * @param[in,out] link Link.
 * @param[in]     kind Carrier kind.
 * @param[in]     ops  Operations table.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vti_link_add(struct vti_link *link, vti_carrier_kind_t kind, const vti_ops_t *ops);

/**
 * @brief Append a connection pointer.
 *
 * @param[in,out] link Link.
 * @param[in]     conn Connection descriptor.
 * @param[in]     own  Non-zero when the node closes @p conn.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vti_link_add_conn(struct vti_link *link, vti_desc_t *conn, vuint8_t own);

/**
 * @brief Return the index of the first carrier of @p kind that is not a connection.
 *
 * @param[in,out] link Link, or NULL.
 * @param[in]     kind Carrier kind.
 * @return Slot index, or -1 when that kind is absent.
 */
vint32_t vti_link_find(struct vti_link *link, vti_carrier_kind_t kind);

/**
 * @brief Copy the operations pointer of the first non-connection carrier of @p kind.
 *
 * @param[in,out] link Link, or NULL.
 * @param[in]     kind Carrier kind.
 * @return Operations pointer, or NULL when that kind is absent.
 */
const vti_ops_t *vti_link_kind_ops(struct vti_link *link, vti_carrier_kind_t kind);

/**
 * @brief Copy the listen descriptor of the first non-connection carrier of @p kind.
 *
 * @param[in,out] link Link, or NULL.
 * @param[in]     kind Carrier kind.
 * @return Listen descriptor, or NULL when that kind is absent.
 */
vti_desc_t *vti_link_kind_rx(struct vti_link *link, vti_carrier_kind_t kind);

/**
 * @brief Store @p rx on one carrier slot.
 *
 * @param[in,out] link Link.
 * @param[in]     slot Carrier index.
 * @param[in]     rx   Listen descriptor.
 */
void vti_link_set_rx(struct vti_link *link, vuint32_t slot, vti_desc_t *rx);

/**
 * @brief Clear the slot whose connection is @p conn, before the caller frees @p conn.
 *
 * @param[in,out] link Link.
 * @param[in]     conn Connection descriptor.
 */
void vti_link_clear_conn(struct vti_link *link, vti_desc_t *conn);

#ifdef __cplusplus
}
#endif

#endif /* VTI_LINK_H */
