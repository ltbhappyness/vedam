/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef V_PLATFORM_WAIT_H
#define V_PLATFORM_WAIT_H

#include <stdint.h>

struct vplatform_wake;
struct vplatform_timer;

/**
 * @brief Open a wake the owner can signal and wait on.
 *
 * @param[out] out Receives the wake. Unchanged on failure.
 * @return 0 on success, -1 on failure.
 */
int vplatform_wake_open(struct vplatform_wake **out);

/**
 * @brief Signal @p wake. A waiter blocked in vplatform_wait wakes.
 *
 * @param[in,out] wake Wake from vplatform_wake_open. NULL is ignored.
 */
void vplatform_wake_signal(struct vplatform_wake *wake);

/**
 * @brief Drop a signal that a waiter has observed.
 *
 * @param[in,out] wake Wake from vplatform_wake_open. NULL is ignored.
 */
void vplatform_wake_clear(struct vplatform_wake *wake);

/**
 * @brief Close @p wake and release it.
 *
 * @param[in] wake Wake from vplatform_wake_open. NULL is ignored.
 */
void vplatform_wake_close(struct vplatform_wake *wake);

/**
 * @brief Return the descriptor a caller can pass to vplatform_wait.
 *
 * @param[in] wake Wake from vplatform_wake_open
 * @return A descriptor, or -1 when this build has no caller-visible descriptor.
 */
int vplatform_wake_fd(const struct vplatform_wake *wake);

/**
 * @brief Open a repeating timer.
 *
 * @param[in]  period_us Period in microseconds. Zero is rejected.
 * @param[out] out       Receives the timer. Unchanged on failure.
 * @return 0 on success, -1 on failure.
 */
int vplatform_timer_open(uint32_t period_us, struct vplatform_timer **out);

/**
 * @brief Close @p timer and release it.
 *
 * @param[in] timer Timer from vplatform_timer_open. NULL is ignored.
 */
void vplatform_timer_close(struct vplatform_timer *timer);

/**
 * @brief Return the descriptor a caller can pass to vplatform_wait.
 *
 * @param[in] timer Timer from vplatform_timer_open
 * @return A descriptor, or -1 when this build has no caller-visible descriptor.
 */
int vplatform_timer_fd(const struct vplatform_timer *timer);

/**
 * @brief Wait until @p fd is readable, or until @p timeout_ms elapses.
 *
 * @param[in] fd         Descriptor from vplatform_wake_fd or vplatform_timer_fd
 * @param[in] timeout_ms Milliseconds to wait. -1 waits without a limit. 0 does not block.
 * @return 1 when @p fd is readable, 0 on timeout, -1 when the wait was interrupted,
 *         -2 on failure.
 */
int vplatform_wait(int fd, int timeout_ms);

#endif
