/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "platform/wait.h"

#include <stdatomic.h>
#include <stdlib.h>

struct vplatform_wake {
    _Atomic int pending;
};

struct vplatform_timer {
    uint32_t period_us;
};

/**
 * @brief Open a wake flag. This build has no caller-visible descriptor.
 *
 * @param[out] out Receives the wake
 * @return 0 on success, -1 on failure.
 */
int vplatform_wake_open(struct vplatform_wake **out)
{
    struct vplatform_wake *wake;

    if (out == NULL) {
        return -1;
    }
    wake = calloc(1, sizeof(*wake));
    if (wake == NULL) {
        return -1;
    }
    *out = wake;
    return 0;
}

/**
 * @brief Set the wake flag.
 *
 * @param[in,out] wake Wake. NULL is ignored.
 */
void vplatform_wake_signal(struct vplatform_wake *wake)
{
    if (wake == NULL) {
        return;
    }
    atomic_store_explicit(&wake->pending, 1, memory_order_release);
}

/**
 * @brief Clear the wake flag.
 *
 * @param[in,out] wake Wake. NULL is ignored.
 */
void vplatform_wake_clear(struct vplatform_wake *wake)
{
    if (wake == NULL) {
        return;
    }
    atomic_store_explicit(&wake->pending, 0, memory_order_release);
}

/**
 * @brief Free @p wake.
 *
 * @param[in] wake Wake. NULL is ignored.
 */
void vplatform_wake_close(struct vplatform_wake *wake)
{
    free(wake);
}

/**
 * @brief Report that this build has no descriptor to poll.
 *
 * @param[in] wake Wake
 * @return -1.
 */
int vplatform_wake_fd(const struct vplatform_wake *wake)
{
    (void)wake;
    return -1;
}

/**
 * @brief Remember @p period_us. This build does not arm a kernel timer.
 *
 * @param[in]  period_us Period in microseconds
 * @param[out] out       Receives the timer
 * @return 0 on success, -1 on failure.
 */
int vplatform_timer_open(uint32_t period_us, struct vplatform_timer **out)
{
    struct vplatform_timer *timer;

    if (out == NULL || period_us == 0) {
        return -1;
    }
    timer = calloc(1, sizeof(*timer));
    if (timer == NULL) {
        return -1;
    }
    timer->period_us = period_us;
    *out = timer;
    return 0;
}

/**
 * @brief Free @p timer.
 *
 * @param[in] timer Timer. NULL is ignored.
 */
void vplatform_timer_close(struct vplatform_timer *timer)
{
    free(timer);
}

/**
 * @brief Report that this build has no descriptor to poll.
 *
 * @param[in] timer Timer
 * @return -1.
 */
int vplatform_timer_fd(const struct vplatform_timer *timer)
{
    (void)timer;
    return -1;
}

/**
 * @brief Return without blocking. The page has one thread and no descriptor to wait on.
 *
 * @param[in] fd         Unused
 * @param[in] timeout_ms Unused
 * @return 0.
 */
int vplatform_wait(int fd, int timeout_ms)
{
    (void)fd;
    (void)timeout_ms;
    return 0;
}
