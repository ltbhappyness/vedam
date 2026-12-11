/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#define _GNU_SOURCE

#include "platform/wait.h"

#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <unistd.h>

struct vplatform_wake {
    int fd;
};

struct vplatform_timer {
    int fd;
};

/**
 * @brief Open a non-blocking eventfd.
 *
 * @param[out] out Receives the wake
 * @return 0 on success, -1 on failure.
 */
int vplatform_wake_open(struct vplatform_wake **out)
{
    struct vplatform_wake *wake;
    int fd;

    if (out == NULL) {
        return -1;
    }
    fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (fd < 0) {
        return -1;
    }
    wake = calloc(1, sizeof(*wake));
    if (wake == NULL) {
        close(fd);
        return -1;
    }
    wake->fd = fd;
    *out = wake;
    return 0;
}

/**
 * @brief Write one count so a poller sees the descriptor readable.
 *
 * @param[in,out] wake Wake. NULL is ignored.
 */
void vplatform_wake_signal(struct vplatform_wake *wake)
{
    uint64_t one;

    if (wake == NULL || wake->fd < 0) {
        return;
    }
    one = 1;
    if (write(wake->fd, &one, sizeof(one)) < 0 && errno == EINTR) {
        (void)write(wake->fd, &one, sizeof(one));
    }
}

/**
 * @brief Read the eventfd until it would block.
 *
 * @param[in,out] wake Wake. NULL is ignored.
 */
void vplatform_wake_clear(struct vplatform_wake *wake)
{
    uint64_t count;

    if (wake == NULL || wake->fd < 0) {
        return;
    }
    for (;;) {
        ssize_t n;

        n = read(wake->fd, &count, sizeof(count));
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return;
        }
        if (n == 0) {
            return;
        }
    }
}

/**
 * @brief Close the eventfd and free @p wake.
 *
 * @param[in] wake Wake. NULL is ignored.
 */
void vplatform_wake_close(struct vplatform_wake *wake)
{
    if (wake == NULL) {
        return;
    }
    if (wake->fd >= 0) {
        close(wake->fd);
    }
    free(wake);
}

/**
 * @brief Return the eventfd.
 *
 * @param[in] wake Wake
 * @return The descriptor, or -1.
 */
int vplatform_wake_fd(const struct vplatform_wake *wake)
{
    if (wake == NULL) {
        return -1;
    }
    return wake->fd;
}

/**
 * @brief Open a repeating monotonic timerfd.
 *
 * @param[in]  period_us Period in microseconds
 * @param[out] out       Receives the timer
 * @return 0 on success, -1 on failure.
 */
int vplatform_timer_open(uint32_t period_us, struct vplatform_timer **out)
{
    struct vplatform_timer *timer;
    struct itimerspec spec;
    int fd;

    if (out == NULL || period_us == 0) {
        return -1;
    }
    fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (fd < 0) {
        return -1;
    }
    spec.it_interval.tv_sec = (time_t)(period_us / 1000000u);
    spec.it_interval.tv_nsec = (long)(period_us % 1000000u) * 1000L;
    spec.it_value = spec.it_interval;
    if (timerfd_settime(fd, 0, &spec, NULL) != 0) {
        close(fd);
        return -1;
    }
    timer = calloc(1, sizeof(*timer));
    if (timer == NULL) {
        close(fd);
        return -1;
    }
    timer->fd = fd;
    *out = timer;
    return 0;
}

/**
 * @brief Close the timerfd and free @p timer.
 *
 * @param[in] timer Timer. NULL is ignored.
 */
void vplatform_timer_close(struct vplatform_timer *timer)
{
    if (timer == NULL) {
        return;
    }
    if (timer->fd >= 0) {
        close(timer->fd);
    }
    free(timer);
}

/**
 * @brief Return the timerfd.
 *
 * @param[in] timer Timer
 * @return The descriptor, or -1.
 */
int vplatform_timer_fd(const struct vplatform_timer *timer)
{
    if (timer == NULL) {
        return -1;
    }
    return timer->fd;
}

/**
 * @brief Poll @p fd once.
 *
 * @param[in] fd         Descriptor
 * @param[in] timeout_ms Milliseconds, -1 to wait, 0 to return at once
 * @return 1 readable, 0 timeout, -1 interrupted, -2 failure.
 */
int vplatform_wait(int fd, int timeout_ms)
{
    struct pollfd pfd;
    int pr;

    if (fd < 0) {
        return -2;
    }
    pfd.fd = fd;
    pfd.events = POLLIN;
    pr = poll(&pfd, 1, timeout_ms);
    if (pr < 0) {
        if (errno == EINTR) {
            return -1;
        }
        return -2;
    }
    if (pr == 0) {
        return 0;
    }
    return 1;
}
