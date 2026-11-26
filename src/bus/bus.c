/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "bus/bus.h"

#include "ds/ring.h"
#include "platform/memory.h"

#include <stdatomic.h>
#include <stdint.h>

enum { VBUS_HDR = 8 };

/**
 * @brief Write nothing unless a strong definition overrides this function.
 *
 * @param[in] func Unused.
 * @param[in] line Unused.
 * @param[in] fmt  Unused.
 */
__attribute__((weak)) void vbus_err(const char *func, unsigned line, const char *fmt, ...)
{
    (void)func;
    (void)line;
    (void)fmt;
}

/**
 * @brief Write nothing unless a strong definition overrides this function.
 *
 * @param[in] func Unused.
 * @param[in] line Unused.
 * @param[in] fmt  Unused.
 */
__attribute__((weak)) void vbus_warn(const char *func, unsigned line, const char *fmt, ...)
{
    (void)func;
    (void)line;
    (void)fmt;
}

/**
 * @brief Write nothing unless a strong definition overrides this function.
 *
 * @param[in] func Unused.
 * @param[in] line Unused.
 * @param[in] fmt  Unused.
 */
__attribute__((weak)) void vbus_info(const char *func, unsigned line, const char *fmt, ...)
{
    (void)func;
    (void)line;
    (void)fmt;
}

/**
 * @brief Write nothing unless a strong definition overrides this function.
 *
 * @param[in] func Unused.
 * @param[in] line Unused.
 * @param[in] fmt  Unused.
 */
__attribute__((weak)) void vbus_debug(const char *func, unsigned line, const char *fmt, ...)
{
    (void)func;
    (void)line;
    (void)fmt;
}

enum { VBUS_HOLD_FREE = 0, VBUS_HOLD_WRITING = 1, VBUS_HOLD_READY = 2, VBUS_HOLD_TAKING = 3 };

struct vbus_held {
    vuint32_t sequence;
    vuint32_t len;
    vuint32_t ring;
    _Atomic vuint32_t used;
    uint8_t *data;
};

struct vbus_lane {
    vds_ring_t *ring;
    _Atomic vuint32_t available;
    _Atomic vuint32_t next;
    vbus_qos_t qos;
    vuint32_t credit_limit;
    vbool_t ordered;
    vuint32_t window;
    vbool_t enabled;
};

struct vbus {
    vbus_cfg_t cfg;
    struct vbus_lane *lane;
    vuint32_t *priority;
    vuint32_t priority_count;
    struct vbus_held *held;
    uint8_t *hold_buf;
};

/**
 * @brief Store a 32-bit value at @p dst.
 *
 * @param[out] dst Destination.
 * @param[in]  val Value.
 */
static void put_u32(uint8_t *dst, vuint32_t val)
{
    vplatform_memcpy(dst, &val, sizeof(val));
}

/**
 * @brief Load a 32-bit value from @p src.
 *
 * @param[in] src Source.
 * @return The value.
 */
static vuint32_t get_u32(const uint8_t *src)
{
    vuint32_t val;

    vplatform_memcpy(&val, src, sizeof(val));
    return val;
}

/**
 * @brief Take one credit, or leave the count unchanged.
 *
 * @param[in,out] bus  Bus.
 * @param[in]     ring Ring index.
 * @return V_STATUS_SUCCESS, V_STATUS_BUFFER_FULL, or V_STATUS_TRY_AGAIN.
 */
static v_status_t credit_take(struct vbus *bus, vuint32_t ring)
{
    vuint32_t cur;

    cur = atomic_load_explicit(&bus->lane[ring].available, memory_order_relaxed);
    if (cur == 0) {
        return V_STATUS_BUFFER_FULL;
    }
    if (!atomic_compare_exchange_strong_explicit(&bus->lane[ring].available, &cur, cur - 1u,
                                                 memory_order_acq_rel, memory_order_acquire)) {
        return V_STATUS_TRY_AGAIN;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Return one credit to @p ring.
 *
 * @param[in,out] bus  Bus.
 * @param[in]     ring Ring index.
 */
static void credit_put(struct vbus *bus, vuint32_t ring)
{
    atomic_fetch_add_explicit(&bus->lane[ring].available, 1u, memory_order_release);
}

/**
 * @brief Free rings allocated before a failed open.
 *
 * @param[in,out] bus Bus.
 */
static void free_lanes(struct vbus *bus)
{
    vuint32_t i;

    if (bus->lane == NULL) {
        return;
    }
    for (i = 0; i < bus->cfg.ring_count; i++) {
        vds_ring_destroy(bus->lane[i].ring);
    }
    vplatform_free(bus->lane);
    bus->lane = NULL;
}

/**
 * @brief Free a credit for every packet still in the hold window.
 *
 * @param[in,out] bus Bus.
 */
static void hold_drop_all(struct vbus *bus)
{
    vuint32_t i;
    vuint32_t state;

    if (bus->held == NULL) {
        return;
    }
    for (i = 0; i < bus->cfg.window; i++) {
        state = atomic_exchange_explicit(&bus->held[i].used, VBUS_HOLD_FREE, memory_order_acq_rel);
        if (state == VBUS_HOLD_READY || state == VBUS_HOLD_WRITING) {
            credit_put(bus, bus->held[i].ring);
        }
    }
}

/**
 * @brief Replace the hold window. Existing held packets are discarded.
 *
 * @param[in,out] bus    Bus.
 * @param[in]     window Slot count. Zero frees the window.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
static v_status_t hold_reset(struct vbus *bus, vuint32_t window)
{
    struct vbus_held *held;
    uint8_t *buf;
    vuint32_t i;

    hold_drop_all(bus);
    vplatform_free(bus->held);
    vplatform_free(bus->hold_buf);
    bus->held = NULL;
    bus->hold_buf = NULL;
    bus->cfg.window = window;
    if (window == 0) {
        return V_STATUS_SUCCESS;
    }
    if ((vuint64_t)window * bus->cfg.slot_size > (vuint64_t)SIZE_MAX) {
        vbus_err(__func__, __LINE__, "bus window");
        return V_STATUS_INVALID_PARAMETER;
    }
    held = vplatform_calloc(window, sizeof(*held));
    buf = NULL;
    if (bus->cfg.slot_size > 0) {
        buf = vplatform_calloc(window, bus->cfg.slot_size);
    }
    if (held == NULL || (bus->cfg.slot_size > 0 && buf == NULL)) {
        vbus_err(__func__, __LINE__, "bus hold alloc");
        vplatform_free(held);
        vplatform_free(buf);
        return V_STATUS_NO_MEMORY;
    }
    for (i = 0; i < window; i++) {
        if (buf != NULL) {
            held[i].data = buf + (size_t)i * bus->cfg.slot_size;
        }
    }
    bus->held = held;
    bus->hold_buf = buf;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Write one delivered packet. The caller frees the credit after advance.
 *
 * @param[in]  sequence Sequence stored with the packet.
 * @param[in]  src      Payload bytes.
 * @param[in]  len      Payload length.
 * @param[in]  report   Priority key to return.
 * @param[out] priority Receives @p report.
 * @param[out] pkt      Receives the payload.
 * @param[out] out_len  Receives @p len.
 * @param[out] sideband Receives the sequence.
 */
static void deliver(vuint32_t sequence, const uint8_t *src, vuint32_t len, vuint32_t report,
                    vuint32_t *priority, void *pkt, vuint32_t *out_len, vbus_sideband_t *sideband)
{
    if (len > 0) {
        vplatform_memcpy(pkt, src, len);
    }
    *priority = report;
    *out_len = len;
    sideband->sequence = sequence;
}

/**
 * @brief Park one out-of-order record into a free hold slot.
 *
 * Claiming the slot, writing the header, and publishing the payload are one
 * outcome. A lost race returns V_STATUS_TRY_AGAIN and leaves the window as it
 * was. A full window returns V_STATUS_BUFFER_FULL.
 *
 * @param[in,out] bus      Bus.
 * @param[in]     ring     Ring the record came from.
 * @param[in]     sequence Record sequence.
 * @param[in]     src      Payload.
 * @param[in]     len      Payload length.
 * @return V_STATUS_SUCCESS, V_STATUS_TRY_AGAIN, or V_STATUS_BUFFER_FULL.
 */
static v_status_t hold_put(struct vbus *bus, vuint32_t ring, vuint32_t sequence, const uint8_t *src,
                           vuint32_t len)
{
    vuint32_t slot;
    vuint32_t expected;
    int lost;

    lost = 0;
    for (slot = 0; slot < bus->cfg.window; slot++) {
        if (atomic_load_explicit(&bus->held[slot].used, memory_order_acquire) != VBUS_HOLD_FREE) {
            continue;
        }
        expected = VBUS_HOLD_FREE;
        if (!atomic_compare_exchange_strong_explicit(&bus->held[slot].used, &expected,
                                                     VBUS_HOLD_WRITING, memory_order_acq_rel,
                                                     memory_order_acquire)) {
            lost = 1;
            continue;
        }
        bus->held[slot].sequence = sequence;
        bus->held[slot].len = len;
        bus->held[slot].ring = ring;
        if (len > 0) {
            vplatform_memcpy(bus->held[slot].data, src, len);
        }
        atomic_store_explicit(&bus->held[slot].used, VBUS_HOLD_READY, memory_order_release);
        return V_STATUS_SUCCESS;
    }
    if (lost) {
        return V_STATUS_TRY_AGAIN;
    }
    return V_STATUS_BUFFER_FULL;
}

/**
 * @brief Map a ring back to the highest priority that selects it.
 *
 * @param[in] bus  Bus.
 * @param[in] ring Ring index.
 * @return Priority key, or @p ring when the map has no entry.
 */
static vuint32_t priority_for_ring(const struct vbus *bus, vuint32_t ring)
{
    vuint32_t i;

    i = bus->priority_count;
    while (i > 0) {
        i -= 1u;
        if (bus->priority[i] == ring) {
            return i;
        }
    }
    return ring;
}

/**
 * @brief Deliver a held record whose sequence is next, if one is waiting.
 *
 * Claiming the ready slot is one atomic outcome. A lost race returns
 * V_STATUS_TRY_AGAIN and leaves the window, the ring, the credit count, and
 * next unchanged.
 *
 * @param[in,out] bus      Bus.
 * @param[out]    priority Receives the priority key.
 * @param[out]    pkt      Receives the payload.
 * @param[out]    len      Receives the payload length.
 * @param[out]    sideband Receives the sequence and credits.
 * @return V_STATUS_SUCCESS, V_STATUS_TRY_AGAIN, or V_STATUS_ITEM_NOT_FOUND.
 */
static v_status_t hold_take_next(struct vbus *bus, vuint32_t *priority, void *pkt, vuint32_t *len,
                                 vbus_sideband_t *sideband)
{
    vuint32_t i;
    vuint32_t expected;
    vuint32_t ring;
    vuint32_t sequence;
    vuint32_t got;

    if (bus->held == NULL) {
        return V_STATUS_ITEM_NOT_FOUND;
    }
    for (i = 0; i < bus->cfg.window; i++) {
        if (atomic_load_explicit(&bus->held[i].used, memory_order_acquire) != VBUS_HOLD_READY) {
            continue;
        }
        ring = bus->held[i].ring;
        sequence = bus->held[i].sequence;
        if (sequence != atomic_load_explicit(&bus->lane[ring].next, memory_order_relaxed)) {
            continue;
        }
        expected = VBUS_HOLD_READY;
        if (!atomic_compare_exchange_strong_explicit(&bus->held[i].used, &expected,
                                                     VBUS_HOLD_TAKING, memory_order_acq_rel,
                                                     memory_order_acquire)) {
            return V_STATUS_TRY_AGAIN;
        }
        got = bus->held[i].len;
        deliver(sequence, bus->held[i].data, got, priority_for_ring(bus, ring), priority, pkt, len,
                sideband);
        credit_put(bus, ring);
        sideband->credits = 1;
        atomic_fetch_add_explicit(&bus->lane[ring].next, 1u, memory_order_acq_rel);
        atomic_store_explicit(&bus->held[i].used, VBUS_HOLD_FREE, memory_order_release);
        return V_STATUS_SUCCESS;
    }
    return V_STATUS_ITEM_NOT_FOUND;
}

/**
 * @brief Copy a ring record's header and payload pointer.
 *
 * @param[in]  slot     Ring record.
 * @param[out] sequence Receives the sequence.
 * @param[out] len      Receives the payload length.
 * @param[out] payload  Receives the payload address.
 */
static void read_record(const uint8_t *slot, vuint32_t *sequence, vuint32_t *len,
                        const uint8_t **payload)
{
    *sequence = get_u32(slot);
    *len = get_u32(slot + sizeof(*sequence));
    *payload = slot + VBUS_HDR;
}

/**
 * @brief Pop the oldest record of @p ring into the caller buffers.
 *
 * @param[in,out] bus      Bus.
 * @param[in]     ring     Ring index.
 * @param[in]     report   Priority key to return.
 * @param[out]    priority Receives @p report.
 * @param[out]    pkt      Receives the payload.
 * @param[out]    len      Receives the payload length.
 * @param[out]    sideband Receives the sequence and credits.
 * @return The ring status, or V_STATUS_FAILURE when the record length is corrupt.
 */
static v_status_t take_ring(struct vbus *bus, vuint32_t ring, vuint32_t report, vuint32_t *priority,
                            void *pkt, vuint32_t *len, vbus_sideband_t *sideband)
{
    void *slot;
    const uint8_t *payload;
    vuint32_t sequence;
    vuint32_t got;
    v_status_t st;

    st = vds_ring_claim_read(bus->lane[ring].ring, &slot);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    read_record(slot, &sequence, &got, &payload);
    if (got > bus->cfg.slot_size) {
        vds_ring_advance(bus->lane[ring].ring);
        credit_put(bus, ring);
        vbus_err(__func__, __LINE__, "bus record length");
        return V_STATUS_FAILURE;
    }
    deliver(sequence, payload, got, report, priority, pkt, len, sideband);
    vds_ring_advance(bus->lane[ring].ring);
    credit_put(bus, ring);
    sideband->credits = 1;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Move the oldest record of @p ring into the hold window.
 *
 * @param[in,out] bus  Bus.
 * @param[in]     ring Ring index.
 * @return V_STATUS_SUCCESS, V_STATUS_BUFFER_FULL, V_STATUS_TRY_AGAIN, or the
 *         ring status.
 */
static v_status_t park_oldest(struct vbus *bus, vuint32_t ring)
{
    void *slot;
    const uint8_t *payload;
    vuint32_t sequence;
    vuint32_t got;
    v_status_t st;

    if (bus->held == NULL) {
        return V_STATUS_BUFFER_FULL;
    }
    st = vds_ring_claim_read(bus->lane[ring].ring, &slot);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    read_record(slot, &sequence, &got, &payload);
    st = hold_put(bus, ring, sequence, payload, got);
    if (st != V_STATUS_SUCCESS) {
        vds_ring_keep_oldest(bus->lane[ring].ring);
        return st;
    }
    vds_ring_advance(bus->lane[ring].ring);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Release the next sequence, holding others up to the window.
 *
 * @param[in,out] bus      Bus.
 * @param[out]    priority Receives the priority key.
 * @param[out]    pkt      Receives the payload.
 * @param[out]    len      Receives the payload length.
 * @param[out]    sideband Receives the sequence and credits.
 * @return V_STATUS_SUCCESS or V_STATUS_ITEM_NOT_FOUND.
 */
static v_status_t pop_ordered(struct vbus *bus, vuint32_t *priority, void *pkt, vuint32_t *len,
                              vbus_sideband_t *sideband)
{
    vuint32_t ring;
    v_status_t st;

    st = hold_take_next(bus, priority, pkt, len, sideband);
    if (st == V_STATUS_SUCCESS || st == V_STATUS_TRY_AGAIN) {
        return st;
    }
    for (ring = 0; ring < bus->cfg.ring_count; ring++) {
        for (;;) {
            void *slot;
            const uint8_t *payload;
            vuint32_t sequence;
            vuint32_t got;

            if (!bus->lane[ring].enabled || !bus->lane[ring].ordered) {
                break;
            }
            st = vds_ring_peek(bus->lane[ring].ring, &slot);
            if (st != V_STATUS_SUCCESS) {
                break;
            }
            read_record(slot, &sequence, &got, &payload);
            if (sequence == atomic_load_explicit(&bus->lane[ring].next, memory_order_relaxed)) {
                st = take_ring(bus, ring, priority_for_ring(bus, ring), priority, pkt, len,
                               sideband);
                if (st != V_STATUS_SUCCESS) {
                    return st;
                }
                atomic_fetch_add_explicit(&bus->lane[ring].next, 1u, memory_order_acq_rel);
                return V_STATUS_SUCCESS;
            }
            st = park_oldest(bus, ring);
            if (st == V_STATUS_BUFFER_FULL) {
                break;
            }
            if (st != V_STATUS_SUCCESS) {
                return st;
            }
        }
    }
    return V_STATUS_ITEM_NOT_FOUND;
}

/**
 * @brief Pop the oldest packet on the highest priority that has one.
 *
 * @param[in,out] bus      Bus.
 * @param[out]    priority Receives the priority key.
 * @param[out]    pkt      Receives the payload.
 * @param[out]    len      Receives the payload length.
 * @param[out]    sideband Receives the sequence and credits.
 * @return V_STATUS_SUCCESS or V_STATUS_ITEM_NOT_FOUND.
 */
static v_status_t pop_unordered(struct vbus *bus, vuint32_t *priority, void *pkt, vuint32_t *len,
                                vbus_sideband_t *sideband)
{
    vuint32_t index;

    index = bus->priority_count;
    while (index > 0) {
        vuint32_t ring;

        index -= 1u;
        ring = bus->priority[index];
        if (ring >= bus->cfg.ring_count || !bus->lane[ring].enabled || bus->lane[ring].ordered) {
            continue;
        }
        if (vds_ring_count(bus->lane[ring].ring) == 0) {
            continue;
        }
        return take_ring(bus, ring, index, priority, pkt, len, sideband);
    }
    return V_STATUS_ITEM_NOT_FOUND;
}

/**
 * @brief Resolve @p priority through the map.
 *
 * @param[in]  bus      Bus.
 * @param[in]  priority Priority key.
 * @param[out] ring     Receives the ring index.
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER when unmapped or disabled.
 */
static v_status_t select_ring(const struct vbus *bus, vuint32_t priority, vuint32_t *ring)
{
    vuint32_t selected;

    if (priority >= bus->priority_count) {
        return V_STATUS_INVALID_PARAMETER;
    }
    selected = bus->priority[priority];
    if (selected >= bus->cfg.ring_count || !bus->lane[selected].enabled) {
        return V_STATUS_INVALID_PARAMETER;
    }
    *ring = selected;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Fill the default identity map and the per-ring table from @p cfg.
 *
 * @param[in,out] bus Bus with lanes and a priority array.
 */
static void apply_default(struct vbus *bus)
{
    vuint32_t i;

    for (i = 0; i < bus->cfg.ring_count; i++) {
        bus->lane[i].qos = bus->cfg.qos;
        bus->lane[i].credit_limit = bus->cfg.credit_limit;
        bus->lane[i].ordered = bus->cfg.ordered;
        bus->lane[i].window = bus->cfg.window;
        bus->lane[i].enabled = 1;
        atomic_init(&bus->lane[i].available, bus->cfg.credit_limit);
        atomic_init(&bus->lane[i].next, 0u);
    }
    for (i = 0; i < bus->priority_count; i++) {
        if (i < bus->cfg.ring_count) {
            bus->priority[i] = i;
        } else {
            bus->priority[i] = bus->cfg.ring_count;
        }
    }
}

/**
 * @brief Allocate the rings and the credit counters.
 *
 * @param[in]  cfg Settings.
 * @param[out] out Receives the bus. NULL on failure.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vbus_open(const vbus_cfg_t *cfg, vbus_t **out)
{
    struct vbus *bus;
    vuint64_t bytes;
    vuint32_t slot_bytes;
    vuint32_t priorities;
    vuint32_t i;
    v_status_t st;

    if (out == NULL || cfg == NULL) {
        vbus_err(__func__, __LINE__, "bus open arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    *out = NULL;
    if (cfg->ring_count == 0 || cfg->slots == 0 || cfg->credit_limit == 0 ||
        cfg->credit_limit > cfg->slots) {
        vbus_err(__func__, __LINE__, "bus open size");
        return V_STATUS_INVALID_PARAMETER;
    }
    if (cfg->qos != VBUS_QOS_RETURN && cfg->qos != VBUS_QOS_DROP_OLDEST) {
        vbus_err(__func__, __LINE__, "bus open qos");
        return V_STATUS_INVALID_PARAMETER;
    }
    if (cfg->slot_size > UINT32_MAX - VBUS_HDR) {
        vbus_err(__func__, __LINE__, "bus slot size");
        return V_STATUS_INVALID_PARAMETER;
    }
    slot_bytes = VBUS_HDR + cfg->slot_size;
    priorities = cfg->priority_count != 0 ? cfg->priority_count : cfg->ring_count;

    bus = vplatform_calloc(1, sizeof(*bus));
    if (bus == NULL) {
        vbus_err(__func__, __LINE__, "bus alloc");
        return V_STATUS_NO_MEMORY;
    }
    bus->cfg = *cfg;
    bus->priority_count = priorities;
    bytes = (vuint64_t)cfg->ring_count * sizeof(*bus->lane);
    if (bytes > (vuint64_t)SIZE_MAX ||
        (vuint64_t)priorities * sizeof(*bus->priority) > (vuint64_t)SIZE_MAX) {
        vbus_err(__func__, __LINE__, "bus ring table");
        vplatform_free(bus);
        return V_STATUS_INVALID_PARAMETER;
    }
    bus->lane = vplatform_calloc(cfg->ring_count, sizeof(*bus->lane));
    bus->priority = vplatform_calloc(priorities, sizeof(*bus->priority));
    if (bus->lane == NULL || bus->priority == NULL) {
        vbus_err(__func__, __LINE__, "bus alloc");
        vbus_close(bus);
        return V_STATUS_NO_MEMORY;
    }
    apply_default(bus);
    for (i = 0; i < cfg->ring_count; i++) {
        st = vds_ring_create(cfg->slots, slot_bytes, &bus->lane[i].ring);
        if (st != V_STATUS_SUCCESS) {
            vbus_close(bus);
            return st;
        }
    }
    if (cfg->ordered && cfg->window > 0) {
        st = hold_reset(bus, cfg->window);
        if (st != V_STATUS_SUCCESS) {
            vbus_close(bus);
            return st;
        }
    }
    *out = bus;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Copy a runtime table over the one created by vbus_open.
 *
 * @param[in,out] bus      Bus.
 * @param[in]     ring     Per-ring settings.
 * @param[in]     priority Per-priority ring index.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vbus_configure(vbus_t *bus, const vbus_ring_cfg_t *ring, const vuint32_t *priority)
{
    vuint32_t i;
    vuint32_t window;
    int ordered;
    v_status_t st;

    if (bus == NULL || ring == NULL || priority == NULL) {
        vbus_err(__func__, __LINE__, "bus configure arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    for (i = 0; i < bus->cfg.ring_count; i++) {
        if (ring[i].qos != VBUS_QOS_RETURN && ring[i].qos != VBUS_QOS_DROP_OLDEST) {
            vbus_err(__func__, __LINE__, "bus configure qos");
            return V_STATUS_INVALID_PARAMETER;
        }
        if (ring[i].credit_limit == 0 || ring[i].credit_limit > bus->cfg.slots) {
            vbus_err(__func__, __LINE__, "bus configure credit");
            return V_STATUS_INVALID_PARAMETER;
        }
    }

    window = 0;
    ordered = 0;
    for (i = 0; i < bus->cfg.ring_count; i++) {
        bus->lane[i].qos = ring[i].qos;
        if (ring[i].credit_limit > bus->lane[i].credit_limit) {
            atomic_fetch_add_explicit(&bus->lane[i].available,
                                      ring[i].credit_limit - bus->lane[i].credit_limit,
                                      memory_order_acq_rel);
        } else if (ring[i].credit_limit < bus->lane[i].credit_limit) {
            vuint32_t drop;
            vuint32_t cur;

            drop = bus->lane[i].credit_limit - ring[i].credit_limit;
            cur = atomic_load_explicit(&bus->lane[i].available, memory_order_relaxed);
            for (;;) {
                vuint32_t next;

                next = cur > drop ? cur - drop : 0;
                if (atomic_compare_exchange_weak_explicit(&bus->lane[i].available, &cur, next,
                                                          memory_order_acq_rel,
                                                          memory_order_relaxed)) {
                    break;
                }
            }
        }
        bus->lane[i].credit_limit = ring[i].credit_limit;
        bus->lane[i].ordered = ring[i].ordered;
        bus->lane[i].window = ring[i].window;
        bus->lane[i].enabled = ring[i].enabled;
        if (ring[i].ordered) {
            ordered = 1;
            if (ring[i].window > window) {
                window = ring[i].window;
            }
        }
    }
    for (i = 0; i < bus->priority_count; i++) {
        bus->priority[i] = priority[i];
    }
    if (!ordered) {
        return hold_reset(bus, 0);
    }
    st = hold_reset(bus, window);
    return st;
}

/**
 * @brief Free a bus from vbus_open.
 *
 * @param[in] bus Bus, or NULL.
 */
void vbus_close(vbus_t *bus)
{
    if (bus == NULL) {
        return;
    }
    free_lanes(bus);
    vplatform_free(bus->priority);
    vplatform_free(bus->held);
    vplatform_free(bus->hold_buf);
    vplatform_free(bus);
}

/**
 * @brief Enqueue one packet on the ring selected by @p priority.
 *
 * @param[in,out] bus      Bus.
 * @param[in]     priority Priority key.
 * @param[in]     pkt      Payload, or NULL when @p len is 0.
 * @param[in]     len      Payload bytes.
 * @param[in]     sideband Sequence to store.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_BUFFER_FULL,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vbus_push(vbus_t *bus, vuint32_t priority, const void *pkt, vuint32_t len,
                     const vbus_sideband_t *sideband)
{
    void *slot;
    uint8_t *dst;
    vuint32_t ring;
    v_status_t st;

    if (bus == NULL || sideband == NULL || (len > 0 && pkt == NULL)) {
        vbus_err(__func__, __LINE__, "bus push arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    if (len > bus->cfg.slot_size) {
        vbus_err(__func__, __LINE__, "bus push range");
        return V_STATUS_INVALID_PARAMETER;
    }
    st = select_ring(bus, priority, &ring);
    if (st != V_STATUS_SUCCESS) {
        vbus_err(__func__, __LINE__, "bus push range");
        return st;
    }
    if (bus->lane[ring].qos == VBUS_QOS_DROP_OLDEST) {
        st = vds_ring_claim_oldest(bus->lane[ring].ring, &slot);
        if (st == V_STATUS_SUCCESS) {
            dst = slot;
            put_u32(dst, sideband->sequence);
            put_u32(dst + sizeof(sideband->sequence), len);
            if (len > 0) {
                vplatform_memcpy(dst + VBUS_HDR, pkt, len);
            }
            vds_ring_reuse_finish(bus->lane[ring].ring);
            return V_STATUS_SUCCESS;
        }
        if (st == V_STATUS_TRY_AGAIN) {
            return st;
        }
    }
    st = credit_take(bus, ring);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    st = vds_ring_reserve(bus->lane[ring].ring, &slot);
    if (st != V_STATUS_SUCCESS) {
        credit_put(bus, ring);
        return st;
    }
    dst = slot;
    put_u32(dst, sideband->sequence);
    put_u32(dst + sizeof(sideband->sequence), len);
    if (len > 0) {
        vplatform_memcpy(dst + VBUS_HDR, pkt, len);
    }
    vds_ring_publish(bus->lane[ring].ring);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Remove one packet.
 *
 * @param[in,out] bus      Bus.
 * @param[out]    priority Receives the priority key.
 * @param[out]    pkt      Receives the payload.
 * @param[out]    len      Receives the payload length.
 * @param[out]    sideband Receives the sequence and the freed-credit total.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_ITEM_NOT_FOUND,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vbus_pop(vbus_t *bus, vuint32_t *priority, void *pkt, vuint32_t *len,
                    vbus_sideband_t *sideband)
{
    v_status_t st;

    if (bus == NULL || priority == NULL || pkt == NULL || len == NULL || sideband == NULL) {
        vbus_err(__func__, __LINE__, "bus pop arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    st = pop_unordered(bus, priority, pkt, len, sideband);
    if (st == V_STATUS_ITEM_NOT_FOUND) {
        st = pop_ordered(bus, priority, pkt, len, sideband);
    }
    if (st != V_STATUS_SUCCESS && st != V_STATUS_ITEM_NOT_FOUND && st != V_STATUS_TRY_AGAIN &&
        st != V_STATUS_BUFFER_FULL) {
        vbus_err(__func__, __LINE__, "bus pop %d", (int)st);
    }
    return st;
}

/**
 * @brief Return how many records are waiting on one ring.
 *
 * @param[in] bus  Bus, or NULL.
 * @param[in] ring Ring index.
 * @return The fill, or 0 when the arguments are unusable.
 */
vuint32_t vbus_count(const vbus_t *bus, vuint32_t ring)
{
    if (bus == NULL || ring >= bus->cfg.ring_count) {
        return 0;
    }
    return vds_ring_count(bus->lane[ring].ring);
}
