/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VBUS_BUS_H
#define VBUS_BUS_H

#include "api/vi/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum vbus_qos { VBUS_QOS_RETURN = 0, VBUS_QOS_DROP_OLDEST = 1 } vbus_qos_t;

/**
 * @brief Sequence and credit carried on the same packet.
 *
 * Push reads @p sequence. Pop writes @p sequence and sets @p credits to the
 * number of credits freed on that ring, including this pop. The sideband is
 * the control signal. The bus does not enqueue a second packet for it.
 */
typedef struct vbus_sideband {
    vuint32_t sequence;
    vuint32_t credits;
} vbus_sideband_t;

/**
 * @brief Runtime settings for one ring.
 *
 * @p credit_limit is how many slots may be in flight. @p ordered selects
 * ordered release for that ring. @p window is how many out-of-order packets
 * that ring may hold. @p enabled is zero when the ring refuses pushes.
 */
typedef struct vbus_ring_cfg {
    vbus_qos_t qos;
    vuint32_t credit_limit;
    vbool_t ordered;
    vuint32_t window;
    vbool_t enabled;
} vbus_ring_cfg_t;

/**
 * @brief Settings for one bus.
 *
 * @p ring_count rings are allocated at open. @p priority_count sizes the
 * priority map. Zero means one priority per ring. @p slots and @p slot_size
 * size each ring. @p slot_size is the packet payload. One credit is one slot.
 * The remaining fields fill the default table: every ring is enabled, and
 * priority 0 .. ring_count-1 selects that ring.
 */
typedef struct vbus_cfg {
    vuint32_t ring_count;
    vuint32_t priority_count;
    vuint32_t slots;
    vuint32_t slot_size;
    vuint32_t credit_limit;
    vbus_qos_t qos;
    vbool_t ordered;
    vuint32_t window;
} vbus_cfg_t;

typedef struct vbus vbus_t;

/**
 * @brief Allocate the rings, the credit counters, and the priority map.
 *
 * The default table maps priority 0 .. ring_count-1 onto those rings and
 * enables every ring. Push and pop do not allocate.
 *
 * @param[in]  cfg Settings.
 * @param[out] out Receives the bus. NULL on failure.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vbus_open(const vbus_cfg_t *cfg, vbus_t **out);

/**
 * @brief Copy a runtime table over the one created by vbus_open.
 *
 * @p ring has one entry per ring. @p priority has one entry per priority and
 * names the ring that priority selects. A value greater than or equal to the
 * ring count leaves that priority unmapped.
 *
 * @param[in,out] bus      Bus.
 * @param[in]     ring     Per-ring settings. ring_count entries.
 * @param[in]     priority Per-priority ring index. priority_count entries.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vbus_configure(vbus_t *bus, const vbus_ring_cfg_t *ring, const vuint32_t *priority);

/**
 * @brief Free a bus from vbus_open.
 *
 * @param[in] bus Bus, or NULL.
 */
void vbus_close(vbus_t *bus);

/**
 * @brief Enqueue one packet on the ring selected by @p priority.
 *
 * @p priority is not a ring index. It selects a ring through the configure
 * table. A larger priority is served first on an unordered pop. An unmapped
 * or disabled priority returns V_STATUS_INVALID_PARAMETER. A push with no
 * credit left returns V_STATUS_TRY_AGAIN and does not enqueue. The ring
 * returns V_STATUS_BUFFER_FULL and does not drop. VBUS_QOS_RETURN passes
 * that status up. VBUS_QOS_DROP_OLDEST removes the oldest record on that
 * ring and stores the new packet. A successful push consumes one credit and
 * stores @p sideband->sequence with the packet.
 *
 * @param[in,out] bus      Bus.
 * @param[in]     priority Priority key.
 * @param[in]     pkt      Payload, or NULL when @p len is 0.
 * @param[in]     len      Payload bytes. Not greater than slot_size.
 * @param[in]     sideband Sequence to store. Credits are ignored on push.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_BUFFER_FULL,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vbus_push(vbus_t *bus, vuint32_t priority, const void *pkt, vuint32_t len,
                     const vbus_sideband_t *sideband);

/**
 * @brief Remove one packet.
 *
 * Ordered mode returns the next sequence, holding other packets up to the
 * window. Unordered mode returns the oldest packet on the highest priority
 * ring that has one. Pop writes the freed credit total into
 * @p sideband->credits.
 *
 * @param[in,out] bus      Bus.
 * @param[out]    priority Receives the priority key.
 * @param[out]    pkt      Receives the payload. Must hold slot_size bytes.
 * @param[out]    len      Receives the payload length.
 * @param[out]    sideband Receives the sequence and the freed-credit total.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_ITEM_NOT_FOUND,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vbus_pop(vbus_t *bus, vuint32_t *priority, void *pkt, vuint32_t *len,
                    vbus_sideband_t *sideband);

/**
 * @brief Return how many records are waiting on one ring.
 *
 * @param[in] bus  Bus, or NULL.
 * @param[in] ring Ring index.
 * @return The fill, or 0 when the arguments are unusable.
 */
vuint32_t vbus_count(const vbus_t *bus, vuint32_t ring);

/**
 * @brief Report an error from this library.
 *
 * A strong definition may override this function. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vbus_err(const char *func, unsigned line, const char *fmt, ...);

/**
 * @brief Report a warning from this library.
 *
 * A strong definition may override this function. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vbus_warn(const char *func, unsigned line, const char *fmt, ...);

/**
 * @brief Report an informational record from this library.
 *
 * A strong definition may override this function. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vbus_info(const char *func, unsigned line, const char *fmt, ...);

/**
 * @brief Report a debug record from this library.
 *
 * A strong definition may override this function. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vbus_debug(const char *func, unsigned line, const char *fmt, ...);

#ifdef __cplusplus
}
#endif

#endif /* VBUS_BUS_H */
