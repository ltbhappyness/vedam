/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VIA_ROW_H
#define VIA_ROW_H

#include "lock/lock.h"
#include "vii/class.h"
#include "vii/row.h"

#include <stdatomic.h>

/**
 * One object row.
 * Freed by the last vii_row_release. A lock entry unlocks before it drops
 * the reference it owns, so a lock is not destroyed while it is held.
 */
struct vii_row {
    _Atomic vuint32_t ref;
    /* 1 after a successful create. Written only while every attribute lock is held exclusive. */
    _Atomic vuint32_t live;
    vlock_t **attr_locks;
    /* One flag per attribute slot, guarded by that attribute's lock. */
    vuint8_t *subscribed;
    /* The library's private object. NULL until a body stores one. This layer does not read it and
     * does not free it. */
    void *priv;
    /* The attempt that holds every attribute lock, or NULL. Compared, never searched. */
    void *attempt;
    vuint32_t attr_count;
};

/**
 * @brief Allocate a row and its attribute locks. Nothing is published.
 *
 * The reference count starts at one for the caller. live is 0.
 * priv and attempt start NULL.
 *
 * @param[in]  cls Class
 * @param[out] out Receives the row
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_FAILED_PRECONDITION,
 *         or V_STATUS_NO_MEMORY.
 */
v_status_t vii_row_new(struct vii_class *cls, struct vii_row **out);

/**
 * @brief Find @p key and add one reference for the caller.
 *
 * @param[in]  cls     Class
 * @param[in]  key     Object key, or NULL when @p key_len is 0
 * @param[in]  key_len Key length
 * @param[out] out     Receives the row
 * @return V_STATUS_SUCCESS, V_STATUS_ITEM_NOT_FOUND, V_STATUS_FAILED_PRECONDITION,
 *         or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vii_row_find(struct vii_class *cls, const void *key, vuint32_t key_len,
                        struct vii_row **out);

/**
 * @brief Insert @p row, or hand back the row already stored under @p key.
 *
 * When the key is absent, the table takes one reference and the row becomes visible.
 * When it is present, @p existing receives one new reference and @p row is not inserted.
 *
 * @param[in]  cls      Class
 * @param[in]  key      Object key, or NULL when @p key_len is 0
 * @param[in]  key_len  Key length
 * @param[in]  row      Row to insert
 * @param[out] existing Receives the indexed row when the key is already present
 * @return V_STATUS_SUCCESS, V_STATUS_ITEM_ALREADY_EXISTS, V_STATUS_NO_MEMORY,
 *         V_STATUS_FAILED_PRECONDITION, or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vii_row_insert(struct vii_class *cls, const void *key, vuint32_t key_len,
                          struct vii_row *row, struct vii_row **existing);

/**
 * @brief Remove @p row from the table when the key still maps to it, and drop the table reference.
 *
 * @param[in] cls     Class
 * @param[in] key     Object key, or NULL when @p key_len is 0
 * @param[in] key_len Key length
 * @param[in] row     Indexed row
 */
void vii_row_remove(struct vii_class *cls, const void *key, vuint32_t key_len, struct vii_row *row);

/**
 * @brief Add one reference. The caller already owns another reference.
 *
 * @param[in] row Object row
 */
void vii_row_hold(struct vii_row *row);

/**
 * @brief Drop one reference. The last one destroys the locks and frees the row.
 *
 * The private object is not freed.
 *
 * @param[in] row Object row
 */
void vii_row_release(struct vii_row *row);

/**
 * @brief Return the lock stored at @p slot.
 *
 * @param[in] row  Object row
 * @param[in] slot Attribute slot
 * @return The lock, or NULL when this build has no Wait-Die locks or @p slot is out of range.
 */
vlock_t *vii_row_lock_at(const struct vii_row *row, vuint32_t slot);

/**
 * @brief Map @p id to its attribute slot.
 *
 * @param[in]  cls  Class
 * @param[in]  id   Attribute id
 * @param[out] slot Receives the slot
 * @return V_STATUS_SUCCESS or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vii_row_slot(const struct vii_class *cls, v_attr_id_t id, vuint32_t *slot);

/**
 * @brief Return non-zero when @p row has been published live.
 *
 * @param[in] row Object row
 * @return Non-zero when live is 1.
 */
int vii_row_is_live(const struct vii_row *row);

/**
 * @brief Store @p live. The caller holds every attribute lock exclusive, or the class has none.
 *
 * @param[in,out] row  Object row
 * @param[in]     live Non-zero to publish live
 */
void vii_row_set_live(struct vii_row *row, int live);

/**
 * @brief Record or clear subscriber flags after a successful subscribe or unsubscribe.
 *
 * The caller holds the exclusive lock for every attribute this call changes.
 * Unsubscribe with no attributes clears every flag.
 *
 * @param[in] cls  Class
 * @param[in] row  Object row
 * @param[in] msg  Call message
 * @param[in] verb Subscribe or unsubscribe
 */
void vii_row_set_subscribers(struct vii_class *cls, struct vii_row *row, vi_msg_t *msg,
                             v_verb_t verb);

/**
 * @brief Call vii_row_changed for each named attribute whose subscriber flag is set.
 *
 * The caller holds that attribute's exclusive lock.
 *
 * @param[in] cls Class
 * @param[in] row Object row
 * @param[in] msg Call message
 */
void vii_row_report_set(struct vii_class *cls, struct vii_row *row, vi_msg_t *msg);

/**
 * @brief Allocate the private object index and record @p reg_seq.
 *
 * @param[in,out] cls     Class. store must be NULL.
 * @param[in]     reg_seq Registration sequence, starting at 1
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_FAILED_PRECONDITION,
 *         or V_STATUS_NO_MEMORY.
 */
v_status_t vii_class_store_create(struct vii_class *cls, vuint32_t reg_seq);

/**
 * @brief Return the registration sequence, or 0 when @p cls has no store.
 *
 * @param[in] cls Class
 * @return The sequence written at registration.
 */
vuint32_t vii_class_reg_seq(const struct vii_class *cls);

/**
 * @brief Return non-zero when the object index is open.
 *
 * @param[in] cls Class
 * @return Non-zero when init has opened the index.
 */
int vii_class_is_ready(const struct vii_class *cls);

#endif /* VIA_ROW_H */
