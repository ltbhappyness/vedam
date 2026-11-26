/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "vti/link.h"

#include "core/node.h"
#include "platform/memory.h"
#include "util/log.h"
#include "util/trace.h"

#include <stdint.h>

/**
 * @brief Report whether a new carrier fits without growing the table.
 *
 * @param[in] link Link. The caller holds its exclusion.
 * @return 1 when a hole or a spare slot exists.
 */
static int link_has_room(const struct vti_link *link)
{
    vuint32_t i;

    if (link->count < link->room) {
        return 1;
    }
    for (i = 0; i < link->count; i++) {
        if (link->carrier[i] == NULL) {
            return 1;
        }
    }
    return 0;
}

/**
 * @brief Next table size, or 0 when the size cannot grow.
 *
 * @param[in] room Current capacity.
 * @return The grown capacity, or 0.
 */
static vuint32_t link_need(vuint32_t room)
{
    if (room == 0) {
        return 1;
    }
    if (room > UINT32_MAX / 2u) {
        return 0;
    }
    return room * 2u;
}

/**
 * @brief Store @p slot in a hole or at the end. The caller holds the exclusion.
 *
 * @param[in,out] link Link.
 * @param[in]     slot Carrier.
 */
static void link_place(struct vti_link *link, struct vti_carrier *slot)
{
    vuint32_t i;

    for (i = 0; i < link->count; i++) {
        if (link->carrier[i] == NULL) {
            link->carrier[i] = slot;
            return;
        }
    }
    link->carrier[link->count] = slot;
    link->count += 1u;
}

/**
 * @brief Publish @p slot. The grown table is allocated before the exclusion is taken.
 *
 * @param[in,out] link Link.
 * @param[in]     slot Carrier already filled in.
 * @return V_STATUS_SUCCESS or V_STATUS_NO_MEMORY.
 */
static v_status_t link_commit(struct vti_link *link, struct vti_carrier *slot)
{
    struct vti_carrier **neu;
    struct vti_carrier **old;
    vuint32_t neu_room;
    vuint32_t need;
    vuint32_t i;

    neu = NULL;
    neu_room = 0;
    for (;;) {
        if (vplatform_mutex_lock(&link->mu) != 0) {
            vplatform_free(neu);
            return V_STATUS_FAILURE;
        }
        if (link_has_room(link)) {
            link_place(link, slot);
            (void)vplatform_mutex_unlock(&link->mu);
            vplatform_free(neu);
            return V_STATUS_SUCCESS;
        }
        need = link_need(link->room);
        if (need == 0) {
            (void)vplatform_mutex_unlock(&link->mu);
            vplatform_free(neu);
            vlog_error("carrier table full");
            return V_STATUS_NO_MEMORY;
        }
        if (neu != NULL && neu_room >= need) {
            for (i = 0; i < link->count; i++) {
                neu[i] = link->carrier[i];
            }
            old = link->carrier;
            link->carrier = neu;
            link->room = neu_room;
            link_place(link, slot);
            (void)vplatform_mutex_unlock(&link->mu);
            vplatform_free(old);
            return V_STATUS_SUCCESS;
        }
        (void)vplatform_mutex_unlock(&link->mu);
        vplatform_free(neu);
        if ((size_t)need > SIZE_MAX / sizeof(*neu)) {
            vlog_error("carrier table size");
            return V_STATUS_NO_MEMORY;
        }
        neu = vplatform_calloc(need, sizeof(*neu));
        if (neu == NULL) {
            vlog_error("carrier table alloc");
            return V_STATUS_NO_MEMORY;
        }
        neu_room = need;
    }
}

/**
 * @brief Free carriers and the pointer table.
 *
 * @param[in,out] link Link, or NULL.
 */
void vti_link_free(struct vti_link *link)
{
    vuint32_t i;

    if (link == NULL) {
        return;
    }
    for (i = 0; i < link->count; i++) {
        vplatform_free(link->carrier[i]);
    }
    vplatform_free(link->carrier);
    link->carrier = NULL;
    link->count = 0;
    link->room = 0;
    (void)vplatform_mutex_destroy(&link->mu);
}

/**
 * @brief Free any carriers, then prepare the link exclusion.
 *
 * @param[in,out] link Link, or NULL.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vti_link_reset(struct vti_link *link)
{
    if (link == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    vti_link_free(link);
    if (vplatform_mutex_init(&link->mu) != 0) {
        return V_STATUS_NO_MEMORY;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Append one carrier.
 *
 * @param[in,out] link Link.
 * @param[in]     kind Carrier kind.
 * @param[in]     ops  Operations table.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vti_link_add(struct vti_link *link, vti_carrier_kind_t kind, const vti_ops_t *ops)
{
    struct vti_carrier *slot;
    v_status_t st;

    vtrace_enter();
    if (link == NULL || ops == NULL || (unsigned)kind >= VTI_CARRIER_KIND_COUNT) {
        vlog_error("link add arguments");
        vtrace_exit();
        return V_STATUS_INVALID_PARAMETER;
    }
    slot = vplatform_calloc(1, sizeof(*slot));
    if (slot == NULL) {
        vlog_error("carrier alloc");
        vtrace_exit();
        return V_STATUS_NO_MEMORY;
    }
    slot->ops = ops;
    slot->carrier_kind = kind;
    st = link_commit(link, slot);
    if (st != V_STATUS_SUCCESS) {
        vplatform_free(slot);
    }
    vtrace_exit();
    return st;
}

/**
 * @brief Append a connection pointer.
 *
 * @param[in,out] link Link.
 * @param[in]     conn Connection descriptor.
 * @param[in]     own  Non-zero when the node closes @p conn.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vti_link_add_conn(struct vti_link *link, vti_desc_t *conn, vuint8_t own)
{
    struct vti_carrier *slot;
    v_status_t st;

    vtrace_enter();
    if (link == NULL || conn == NULL || conn->ops == NULL) {
        vlog_error("link conn arguments");
        vtrace_exit();
        return V_STATUS_INVALID_PARAMETER;
    }
    slot = vplatform_calloc(1, sizeof(*slot));
    if (slot == NULL) {
        vlog_error("carrier alloc");
        vtrace_exit();
        return V_STATUS_NO_MEMORY;
    }
    slot->ops = conn->ops;
    slot->carrier_kind = conn->kind;
    slot->conn = conn;
    slot->own_conn = own;
    st = link_commit(link, slot);
    if (st != V_STATUS_SUCCESS) {
        vplatform_free(slot);
    }
    vtrace_exit();
    return st;
}

/**
 * @brief Return the index of the first carrier of @p kind that is not a connection.
 *
 * @param[in,out] link Link, or NULL.
 * @param[in]     kind Carrier kind.
 * @return Slot index, or -1 when that kind is absent.
 */
vint32_t vti_link_find(struct vti_link *link, vti_carrier_kind_t kind)
{
    vuint32_t i;
    vint32_t slot;

    if (link == NULL) {
        return -1;
    }
    slot = -1;
    if (vplatform_mutex_lock(&link->mu) != 0) {
        return -1;
    }
    for (i = 0; i < link->count; i++) {
        if (link->carrier[i] == NULL || link->carrier[i]->conn != NULL) {
            continue;
        }
        if (link->carrier[i]->carrier_kind == kind) {
            slot = (vint32_t)i;
            break;
        }
    }
    (void)vplatform_mutex_unlock(&link->mu);
    return slot;
}

/**
 * @brief Copy the operations pointer of the first non-connection carrier of @p kind.
 *
 * @param[in,out] link Link, or NULL.
 * @param[in]     kind Carrier kind.
 * @return Operations pointer, or NULL when that kind is absent.
 */
const vti_ops_t *vti_link_kind_ops(struct vti_link *link, vti_carrier_kind_t kind)
{
    const vti_ops_t *ops;
    vuint32_t i;

    if (link == NULL) {
        return NULL;
    }
    ops = NULL;
    if (vplatform_mutex_lock(&link->mu) != 0) {
        return NULL;
    }
    for (i = 0; i < link->count; i++) {
        if (link->carrier[i] == NULL || link->carrier[i]->conn != NULL) {
            continue;
        }
        if (link->carrier[i]->carrier_kind == kind) {
            ops = link->carrier[i]->ops;
            break;
        }
    }
    (void)vplatform_mutex_unlock(&link->mu);
    return ops;
}

/**
 * @brief Copy the listen descriptor of the first non-connection carrier of @p kind.
 *
 * @param[in,out] link Link, or NULL.
 * @param[in]     kind Carrier kind.
 * @return Listen descriptor, or NULL when that kind is absent.
 */
vti_desc_t *vti_link_kind_rx(struct vti_link *link, vti_carrier_kind_t kind)
{
    vti_desc_t *rx;
    vuint32_t i;

    if (link == NULL) {
        return NULL;
    }
    rx = NULL;
    if (vplatform_mutex_lock(&link->mu) != 0) {
        return NULL;
    }
    for (i = 0; i < link->count; i++) {
        if (link->carrier[i] == NULL || link->carrier[i]->conn != NULL) {
            continue;
        }
        if (link->carrier[i]->carrier_kind == kind) {
            rx = link->carrier[i]->rx;
            break;
        }
    }
    (void)vplatform_mutex_unlock(&link->mu);
    return rx;
}

/**
 * @brief Store @p rx on one carrier slot.
 *
 * @param[in,out] link Link.
 * @param[in]     slot Carrier index.
 * @param[in]     rx   Listen descriptor.
 */
void vti_link_set_rx(struct vti_link *link, vuint32_t slot, vti_desc_t *rx)
{
    if (link == NULL) {
        return;
    }
    if (vplatform_mutex_lock(&link->mu) != 0) {
        return;
    }
    if (slot < link->count && link->carrier[slot] != NULL) {
        link->carrier[slot]->rx = rx;
        link->carrier[slot]->opened = 1;
    }
    (void)vplatform_mutex_unlock(&link->mu);
}

/**
 * @brief Clear the slot whose connection is @p conn, before the caller frees @p conn.
 *
 * @param[in,out] link Link.
 * @param[in]     conn Connection descriptor.
 */
void vti_link_clear_conn(struct vti_link *link, vti_desc_t *conn)
{
    vuint32_t i;

    if (link == NULL || conn == NULL) {
        return;
    }
    if (vplatform_mutex_lock(&link->mu) != 0) {
        return;
    }
    for (i = 0; i < link->count; i++) {
        if (link->carrier[i] == NULL || link->carrier[i]->conn != conn) {
            continue;
        }
        vplatform_free(link->carrier[i]);
        link->carrier[i] = NULL;
        break;
    }
    (void)vplatform_mutex_unlock(&link->mu);
}
