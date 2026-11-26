/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VDS_RING_H
#define VDS_RING_H

#include "api/vi/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct vds_ring vds_ring_t;

/**
 * @brief Allocate one FIFO of exactly @p slots records.
 *
 * @p slots must be a power of two and not zero. The ring stores that many
 * records. Empty means the read pointer and the write pointer are equal.
 * Full means the distance between them is @p slots. The write pointer does
 * not pass the read pointer, and the read pointer does not pass the write
 * pointer. Push and pop do not allocate. @p slots times @p slot_size must
 * fit in a 32-bit length and in size_t, including the ring header.
 *
 * @param[in]  slots     Record count. Power of two, not zero.
 * @param[in]  slot_size Bytes in one record. Not zero.
 * @param[out] out       Receives the ring. NULL on failure.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vds_ring_create(vuint32_t slots, vuint32_t slot_size, vds_ring_t **out);

/**
 * @brief Free a ring from vds_ring_create.
 *
 * @param[in] ring Ring, or NULL.
 */
void vds_ring_destroy(vds_ring_t *ring);

/**
 * @brief Copy one record into the ring.
 *
 * One producer and one consumer may run together. The record is published,
 * then the write pointer. A full ring returns V_STATUS_BUFFER_FULL and does
 * not drop a record. A second push that loses the race returns
 * V_STATUS_TRY_AGAIN and does not write a partial record. There is no mutex.
 * The caller may retry or stop.
 *
 * @param[in,out] ring Ring.
 * @param[in]     slot Bytes of slot_size.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_BUFFER_FULL,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vds_ring_push(vds_ring_t *ring, const void *slot);

/**
 * @brief Copy the oldest record out of the ring.
 *
 * The consumer acquires the write pointer, copies, then releases the read
 * pointer. A second pop that loses the race returns V_STATUS_TRY_AGAIN and
 * leaves @p slot unchanged. There is no mutex.
 *
 * @param[in,out] ring Ring.
 * @param[out]    slot Receives slot_size bytes on success.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_ITEM_NOT_FOUND,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vds_ring_pop(vds_ring_t *ring, void *slot);

/**
 * @brief Reserve the next record so the caller can write it in place.
 *
 * Publish with vds_ring_publish after the record is complete. A lost race
 * returns V_STATUS_TRY_AGAIN and does not hand out a record. A full ring
 * returns V_STATUS_BUFFER_FULL.
 *
 * @param[in,out] ring Ring.
 * @param[out]    slot Receives the record address.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_BUFFER_FULL,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vds_ring_reserve(vds_ring_t *ring, void **slot);

/**
 * @brief Publish the record reserved by vds_ring_reserve.
 *
 * @param[in,out] ring Ring that has a reserved record.
 */
void vds_ring_publish(vds_ring_t *ring);

/**
 * @brief Reserve the oldest record for the caller to read.
 *
 * Release it with vds_ring_advance. A lost race returns V_STATUS_TRY_AGAIN
 * and does not hand out a record.
 *
 * @param[in,out] ring Ring.
 * @param[out]    slot Receives the record address.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_ITEM_NOT_FOUND,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vds_ring_claim_read(vds_ring_t *ring, void **slot);

/**
 * @brief Release the record reserved by vds_ring_claim_read.
 *
 * @param[in,out] ring Ring that has a claimed record.
 */
void vds_ring_advance(vds_ring_t *ring);

/**
 * @brief Claim the oldest record when the ring is full.
 *
 * On success the caller writes the new record into @p slot and then calls
 * vds_ring_reuse_finish. That publishes the record at the tail and drops the
 * previous oldest. A ring that is not full is left unchanged and returns
 * V_STATUS_ITEM_NOT_FOUND. A lost race returns V_STATUS_TRY_AGAIN and leaves
 * the old record.
 *
 * @param[in,out] ring Ring.
 * @param[out]    slot Receives the oldest record.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_ITEM_NOT_FOUND,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vds_ring_claim_oldest(vds_ring_t *ring, void **slot);

/**
 * @brief Publish a record written by vds_ring_claim_oldest and drop the old head.
 *
 * @param[in,out] ring Ring whose oldest slot was claimed and overwritten.
 */
void vds_ring_reuse_finish(vds_ring_t *ring);

/**
 * @brief Put a claimed read back so the oldest record stays.
 *
 * @param[in,out] ring Ring whose oldest record was claimed.
 */
void vds_ring_keep_oldest(vds_ring_t *ring);

/**
 * @brief Point at the oldest published record without moving the read pointer.
 *
 * @param[in]  ring Ring.
 * @param[out] slot Receives the record address.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_ITEM_NOT_FOUND.
 */
v_status_t vds_ring_peek(vds_ring_t *ring, void **slot);

/**
 * @brief Return how many published records are waiting.
 *
 * @param[in] ring Ring, or NULL.
 * @return Occupied records, or 0 when @p ring is NULL.
 */
vuint32_t vds_ring_count(const vds_ring_t *ring);

/**
 * @brief Return the record count passed to create.
 *
 * @param[in] ring Ring, or NULL.
 * @return Record count, or 0 when @p ring is NULL.
 */
vuint32_t vds_ring_slots(const vds_ring_t *ring);

/**
 * @brief Report an error from this library.
 *
 * A strong definition may override this function. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vds_err(const char *func, unsigned line, const char *fmt, ...);

/**
 * @brief Report a warning from this library.
 *
 * A strong definition may override this function. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vds_warn(const char *func, unsigned line, const char *fmt, ...);

/**
 * @brief Report an informational record from this library.
 *
 * A strong definition may override this function. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vds_info(const char *func, unsigned line, const char *fmt, ...);

/**
 * @brief Report a debug record from this library.
 *
 * A strong definition may override this function. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vds_debug(const char *func, unsigned line, const char *fmt, ...);

#ifdef __cplusplus
}
#endif

#endif /* VDS_RING_H */
