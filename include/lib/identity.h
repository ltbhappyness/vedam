/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VLIB_IDENTITY_H
#define VLIB_IDENTITY_H

#include "api/vi/types.h"

/**
 * @brief Bring up a identity object from an internal attribute list.
 *
 * @param[in]     major Vertical major from the UUID line
 * @param[in]     minor Vertical minor from the UUID line
 * @param[in,out] msg   Call message (key and attributes)
 * @return V_STATUS_SUCCESS.
 */
v_status_t vlib_identity_create(vuint32_t major, vuint32_t minor, vi_msg_t *msg);

/**
 * @brief Fill values for the attribute ids in the message.
 *
 * @param[in]     major Vertical major from the UUID line
 * @param[in]     minor Vertical minor from the UUID line
 * @param[in,out] msg   Call message
 * @return V_STATUS_SUCCESS.
 */
v_status_t vlib_identity_get(vuint32_t major, vuint32_t minor, vi_msg_t *msg);

/**
 * @brief Change attributes that allow set.
 *
 * @param[in]     major Vertical major from the UUID line
 * @param[in]     minor Vertical minor from the UUID line
 * @param[in,out] msg   Call message
 * @return V_STATUS_SUCCESS.
 */
v_status_t vlib_identity_set(vuint32_t major, vuint32_t minor, vi_msg_t *msg);

/**
 * @brief Tear down a identity object.
 *
 * @param[in]     major Vertical major from the UUID line
 * @param[in]     minor Vertical minor from the UUID line
 * @param[in,out] msg   Call message (key only)
 * @return V_STATUS_SUCCESS.
 */
v_status_t vlib_identity_delete(vuint32_t major, vuint32_t minor, vi_msg_t *msg);

/**
 * @brief Watch SUBSCRIBABLE attributes.
 *
 * @param[in]     major Vertical major from the UUID line
 * @param[in]     minor Vertical minor from the UUID line
 * @param[in,out] msg   Call message
 * @return V_STATUS_SUCCESS.
 */
v_status_t vlib_identity_subscribe(vuint32_t major, vuint32_t minor, vi_msg_t *msg);

/**
 * @brief Stop watches for the same attribute id list.
 *
 * @param[in]     major Vertical major from the UUID line
 * @param[in]     minor Vertical minor from the UUID line
 * @param[in,out] msg   Call message
 * @return V_STATUS_SUCCESS.
 */
v_status_t vlib_identity_unsubscribe(vuint32_t major, vuint32_t minor, vi_msg_t *msg);

/**
 * @brief Push changed attributes to current subscribers.
 *
 * @param[in]     major Vertical major from the UUID line
 * @param[in]     minor Vertical minor from the UUID line
 * @param[in,out] msg   Call message
 * @return V_STATUS_SUCCESS.
 */
v_status_t vlib_identity_notify(vuint32_t major, vuint32_t minor, vi_msg_t *msg);

#endif
