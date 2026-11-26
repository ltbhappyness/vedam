/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "ds/ring.h"

#include "platform/memory.h"

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

/*
 * The counters are free-running. Empty is a difference of zero and full is a
 * difference of slots. A counter masked down to the slot count would make
 * those two states the same, so the last record would have to stay unused.
 * The mask selects the slot only. claim stays one ahead of write while a
 * producer is filling a record, and take stays one ahead of read while a
 * consumer is copying one. The published pointers move after the record.
 */
struct vds_ring {
    vuint32_t slots;
    vuint32_t slot_size;
    vuint32_t mask;
    _Atomic vuint32_t read;
    _Atomic vuint32_t write;
    _Atomic vuint32_t claim;
    _Atomic vuint32_t take;
    uint8_t *buf;
};

/**
 * @brief Write nothing unless a strong definition overrides this function.
 *
 * @param[in] func Unused.
 * @param[in] line Unused.
 * @param[in] fmt  Unused.
 */
__attribute__((weak)) void vds_err(const char *func, unsigned line, const char *fmt, ...)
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
__attribute__((weak)) void vds_warn(const char *func, unsigned line, const char *fmt, ...)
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
__attribute__((weak)) void vds_info(const char *func, unsigned line, const char *fmt, ...)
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
__attribute__((weak)) void vds_debug(const char *func, unsigned line, const char *fmt, ...)
{
    (void)func;
    (void)line;
    (void)fmt;
}

/**
 * @brief Address of the record at a free-running index.
 *
 * @param[in] ring  Ring.
 * @param[in] index Free-running counter.
 * @return Pointer to that record.
 */
static uint8_t *ring_at(vds_ring_t *ring, vuint32_t index)
{
    return ring->buf + (size_t)(index & ring->mask) * ring->slot_size;
}

/**
 * @brief Claim the next write index.
 *
 * Acq_rel publishes the claim before the caller fills the slot, and a failed
 * exchange acquires the winner's claim.
 *
 * @param[in,out] ring  Ring.
 * @param[out]    index Claimed free-running index.
 * @return V_STATUS_SUCCESS, V_STATUS_BUFFER_FULL, or V_STATUS_TRY_AGAIN.
 */
static v_status_t claim_write(vds_ring_t *ring, vuint32_t *index)
{
    vuint32_t claim;
    vuint32_t write;
    vuint32_t read;

    claim = atomic_load_explicit(&ring->claim, memory_order_relaxed);
    write = atomic_load_explicit(&ring->write, memory_order_relaxed);
    read = atomic_load_explicit(&ring->read, memory_order_acquire);
    if (claim != write) {
        return V_STATUS_TRY_AGAIN;
    }
    if (claim - read == ring->slots) {
        return V_STATUS_BUFFER_FULL;
    }
    if (!atomic_compare_exchange_strong_explicit(&ring->claim, &claim, claim + 1u,
                                                 memory_order_acq_rel, memory_order_acquire)) {
        return V_STATUS_TRY_AGAIN;
    }
    *index = claim;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Publish a claimed write.
 *
 * Release makes the filled record visible to a consumer that acquires write.
 *
 * @param[in,out] ring Ring.
 */
static void publish_write(vds_ring_t *ring)
{
    vuint32_t write;

    write = atomic_load_explicit(&ring->write, memory_order_relaxed);
    atomic_store_explicit(&ring->write, write + 1u, memory_order_release);
}

/**
 * @brief Claim the next read index.
 *
 * Acquire on write sees the record published before that pointer.
 *
 * @param[in,out] ring  Ring.
 * @param[out]    index Claimed free-running index.
 * @return V_STATUS_SUCCESS, V_STATUS_ITEM_NOT_FOUND, or V_STATUS_TRY_AGAIN.
 */
static v_status_t claim_read(vds_ring_t *ring, vuint32_t *index)
{
    vuint32_t take;
    vuint32_t read;
    vuint32_t write;

    take = atomic_load_explicit(&ring->take, memory_order_relaxed);
    read = atomic_load_explicit(&ring->read, memory_order_relaxed);
    write = atomic_load_explicit(&ring->write, memory_order_acquire);
    if (take != read) {
        return V_STATUS_TRY_AGAIN;
    }
    if (read == write) {
        return V_STATUS_ITEM_NOT_FOUND;
    }
    if (!atomic_compare_exchange_strong_explicit(&ring->take, &take, take + 1u,
                                                 memory_order_acq_rel, memory_order_acquire)) {
        return V_STATUS_TRY_AGAIN;
    }
    *index = read;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Advance the read pointer after the consumer has finished the slot.
 *
 * Release lets the producer, which acquires read, reuse the slot.
 *
 * @param[in,out] ring Ring.
 */
static void advance_read(vds_ring_t *ring)
{
    vuint32_t read;

    read = atomic_load_explicit(&ring->read, memory_order_relaxed);
    atomic_store_explicit(&ring->read, read + 1u, memory_order_release);
}

/**
 * @brief Allocate one FIFO of exactly @p slots records.
 *
 * @param[in]  slots     Record count. Power of two, not zero.
 * @param[in]  slot_size Bytes in one record. Not zero.
 * @param[out] out       Receives the ring. NULL on failure.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vds_ring_create(vuint32_t slots, vuint32_t slot_size, vds_ring_t **out)
{
    vds_ring_t *ring;
    vuint64_t bytes;
    size_t total;

    if (out == NULL) {
        vds_err(__func__, __LINE__, "ring create arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    *out = NULL;
    if (slots == 0 || slot_size == 0 || (slots & (slots - 1u)) != 0) {
        vds_err(__func__, __LINE__, "ring create size");
        return V_STATUS_INVALID_PARAMETER;
    }

    bytes = (vuint64_t)slots * (vuint64_t)slot_size;
    if (bytes > (vuint64_t)UINT32_MAX || bytes > (vuint64_t)SIZE_MAX - sizeof(*ring)) {
        vds_err(__func__, __LINE__, "ring create overflow");
        return V_STATUS_INVALID_PARAMETER;
    }

    total = sizeof(*ring) + (size_t)bytes;
    ring = vplatform_calloc(1, total);
    if (ring == NULL) {
        vds_err(__func__, __LINE__, "ring create alloc");
        return V_STATUS_NO_MEMORY;
    }
    ring->slots = slots;
    ring->slot_size = slot_size;
    ring->mask = slots - 1u;
    ring->buf = (uint8_t *)(ring + 1);
    *out = ring;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Free a ring from vds_ring_create.
 *
 * @param[in] ring Ring, or NULL.
 */
void vds_ring_destroy(vds_ring_t *ring)
{
    vplatform_free(ring);
}

/**
 * @brief Reserve the next record so the caller can write it in place.
 *
 * @param[in,out] ring Ring.
 * @param[out]    slot Receives the record address.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_BUFFER_FULL,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vds_ring_reserve(vds_ring_t *ring, void **slot)
{
    vuint32_t index;
    v_status_t st;

    if (ring == NULL || slot == NULL) {
        vds_err(__func__, __LINE__, "ring reserve arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    st = claim_write(ring, &index);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    *slot = ring_at(ring, index);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Publish the record reserved by vds_ring_reserve.
 *
 * @param[in,out] ring Ring that has a reserved record.
 */
void vds_ring_publish(vds_ring_t *ring)
{
    if (ring == NULL) {
        return;
    }
    publish_write(ring);
}

/**
 * @brief Copy one record into the ring.
 *
 * @param[in,out] ring Ring.
 * @param[in]     slot Bytes of slot_size.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_BUFFER_FULL,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vds_ring_push(vds_ring_t *ring, const void *slot)
{
    void *dst;
    v_status_t st;

    if (slot == NULL) {
        vds_err(__func__, __LINE__, "ring push arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    st = vds_ring_reserve(ring, &dst);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    vplatform_memcpy(dst, slot, ring->slot_size);
    vds_ring_publish(ring);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Reserve the oldest record for the caller to read.
 *
 * @param[in,out] ring Ring.
 * @param[out]    slot Receives the record address.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_ITEM_NOT_FOUND,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vds_ring_claim_read(vds_ring_t *ring, void **slot)
{
    vuint32_t index;
    v_status_t st;

    if (ring == NULL || slot == NULL) {
        vds_err(__func__, __LINE__, "ring read arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    st = claim_read(ring, &index);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    *slot = ring_at(ring, index);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Release the record reserved by vds_ring_claim_read.
 *
 * @param[in,out] ring Ring that has a claimed record.
 */
void vds_ring_advance(vds_ring_t *ring)
{
    if (ring == NULL) {
        return;
    }
    advance_read(ring);
}

/**
 * @brief Point at the oldest published record without moving the read pointer.
 *
 * @param[in]  ring Ring.
 * @param[out] slot Receives the record address.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_ITEM_NOT_FOUND.
 */
v_status_t vds_ring_peek(vds_ring_t *ring, void **slot)
{
    vuint32_t read;
    vuint32_t write;

    if (ring == NULL || slot == NULL) {
        vds_err(__func__, __LINE__, "ring peek arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    read = atomic_load_explicit(&ring->read, memory_order_acquire);
    write = atomic_load_explicit(&ring->write, memory_order_acquire);
    if (read == write) {
        return V_STATUS_ITEM_NOT_FOUND;
    }
    *slot = ring_at(ring, read);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Copy the oldest record out of the ring.
 *
 * @param[in,out] ring Ring.
 * @param[out]    slot Receives slot_size bytes on success.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_ITEM_NOT_FOUND,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vds_ring_pop(vds_ring_t *ring, void *slot)
{
    void *src;
    v_status_t st;

    if (slot == NULL) {
        vds_err(__func__, __LINE__, "ring pop arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    st = vds_ring_claim_read(ring, &src);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    vplatform_memcpy(slot, src, ring->slot_size);
    vds_ring_advance(ring);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Put the read claim back on the current read index.
 *
 * @param[in,out] ring Ring.
 */
static void unclaim_read(vds_ring_t *ring)
{
    vuint32_t read;

    read = atomic_load_explicit(&ring->read, memory_order_relaxed);
    atomic_store_explicit(&ring->take, read, memory_order_release);
}

/**
 * @brief Claim the oldest record when the ring is full.
 *
 * @param[in,out] ring Ring.
 * @param[out]    slot Receives the oldest record.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_ITEM_NOT_FOUND,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vds_ring_claim_oldest(vds_ring_t *ring, void **slot)
{
    vuint32_t read;
    vuint32_t write;
    vuint32_t claim;
    v_status_t st;

    if (ring == NULL || slot == NULL) {
        vds_err(__func__, __LINE__, "ring replace arguments");
        return V_STATUS_INVALID_PARAMETER;
    }

    st = vds_ring_claim_read(ring, slot);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    write = atomic_load_explicit(&ring->write, memory_order_acquire);
    read = atomic_load_explicit(&ring->read, memory_order_relaxed);
    claim = atomic_load_explicit(&ring->claim, memory_order_acquire);
    if (write - read != ring->slots || claim != write) {
        unclaim_read(ring);
        return claim != write ? V_STATUS_TRY_AGAIN : V_STATUS_ITEM_NOT_FOUND;
    }
    if (!atomic_compare_exchange_strong_explicit(&ring->claim, &claim, claim + 1u,
                                                 memory_order_acq_rel, memory_order_acquire)) {
        unclaim_read(ring);
        return V_STATUS_TRY_AGAIN;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Publish a reused oldest slot as the new tail.
 *
 * @param[in,out] ring Ring whose oldest slot was claimed and overwritten.
 */
void vds_ring_reuse_finish(vds_ring_t *ring)
{
    vuint32_t read;
    vuint32_t write;

    if (ring == NULL) {
        return;
    }
    read = atomic_load_explicit(&ring->read, memory_order_relaxed);
    write = atomic_load_explicit(&ring->write, memory_order_relaxed);
    atomic_store_explicit(&ring->write, write + 1u, memory_order_release);
    atomic_store_explicit(&ring->read, read + 1u, memory_order_release);
}

/**
 * @brief Put a claimed oldest record back, including bytes just written there.
 *
 * @param[in,out] ring Ring whose oldest record was claimed.
 */
void vds_ring_keep_oldest(vds_ring_t *ring)
{
    if (ring == NULL) {
        return;
    }
    unclaim_read(ring);
}

/**
 * @brief Return how many published records are waiting.
 *
 * @param[in] ring Ring, or NULL.
 * @return Occupied records, or 0 when @p ring is NULL.
 */
vuint32_t vds_ring_count(const vds_ring_t *ring)
{
    vds_ring_t *live;
    vuint32_t read;
    vuint32_t write;

    if (ring == NULL) {
        return 0;
    }
    live = (vds_ring_t *)ring;
    write = atomic_load_explicit(&live->write, memory_order_acquire);
    read = atomic_load_explicit(&live->read, memory_order_acquire);
    return write - read;
}

/**
 * @brief Return the record count passed to create.
 *
 * @param[in] ring Ring, or NULL.
 * @return Record count, or 0 when @p ring is NULL.
 */
vuint32_t vds_ring_slots(const vds_ring_t *ring)
{
    if (ring == NULL) {
        return 0;
    }
    return ring->slots;
}
