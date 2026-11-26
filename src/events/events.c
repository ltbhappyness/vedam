/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#define _GNU_SOURCE

#include "events/events.h"

#include "ds/list.h"
#include "ds/ring.h"
#include "platform/memory.h"
#include "platform/thread.h"

#include <errno.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdint.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

enum { VEVENT_HDR = 8 };

struct vevent_cb {
    vevent_fn fn;
    void *user;
    struct vds_list link;
};

struct vevent_id {
    struct vds_list cbs;
};

struct vevent {
    vevent_cfg_t cfg;
    vds_ring_t *ring;
    struct vevent_id *ids;
    struct vds_list deferred;
    vplatform_mutex_t mu;
    vuint32_t gen;
    int walking;
    int fd;
    int wake_fd;
    int timer_fd;
    _Atomic int stop;
    _Atomic int dispatching;
    _Atomic int wake_pending;
    _Atomic vuint64_t last_wake_ns;
    vplatform_thread_t thread;
    int has_thread;
    vuint32_t slot_bytes;
    uint8_t *deliver;
};

static __thread int g_in_cb;

/**
 * @brief Write nothing unless a strong definition overrides this function.
 *
 * @param[in] func Unused.
 * @param[in] line Unused.
 * @param[in] fmt  Unused.
 */
__attribute__((weak)) void vevent_err(const char *func, unsigned line, const char *fmt, ...)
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
__attribute__((weak)) void vevent_warn(const char *func, unsigned line, const char *fmt, ...)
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
__attribute__((weak)) void vevent_info(const char *func, unsigned line, const char *fmt, ...)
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
__attribute__((weak)) void vevent_debug(const char *func, unsigned line, const char *fmt, ...)
{
    (void)func;
    (void)line;
    (void)fmt;
}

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
 * @brief Read a monotonic nanosecond count.
 *
 * @return Nanoseconds, or 0 when the clock call fails.
 */
static vuint64_t mono_ns(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (vuint64_t)ts.tv_sec * 1000000000ull + (vuint64_t)ts.tv_nsec;
}

/**
 * @brief Write one eventfd count.
 *
 * @param[in] fd Descriptor, or -1.
 */
static void wake_write_fd(int fd)
{
    uint64_t one;

    if (fd < 0) {
        return;
    }
    one = 1;
    if (write(fd, &one, sizeof(one)) < 0 && errno == EINTR) {
        (void)write(fd, &one, sizeof(one));
    }
}

/**
 * @brief Drain a non-blocking wake descriptor.
 *
 * @param[in] fd Descriptor, or -1.
 */
static void wake_clear(int fd)
{
    uint64_t count;

    if (fd < 0) {
        return;
    }
    for (;;) {
        ssize_t n;

        n = read(fd, &count, sizeof(count));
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
 * @brief Send one wake, or share a wake already sent inside the gap.
 *
 * A pending wake is enough while it is still unread. The gap skips another
 * write until that interval has passed.
 *
 * @param[in,out] ev Queue.
 */
static void note_wake(struct vevent *ev)
{
    vuint64_t now;
    vuint64_t last;
    int pending;

    if (ev->wake_fd < 0) {
        return;
    }
    now = mono_ns();
    last = atomic_load_explicit(&ev->last_wake_ns, memory_order_relaxed);
    pending = atomic_load_explicit(&ev->wake_pending, memory_order_acquire);
    if (pending && ev->cfg.wake_gap_us != 0 &&
        now - last < (vuint64_t)ev->cfg.wake_gap_us * 1000ull) {
        return;
    }
    atomic_store_explicit(&ev->last_wake_ns, now, memory_order_relaxed);
    atomic_store_explicit(&ev->wake_pending, 1, memory_order_release);
    wake_write_fd(ev->wake_fd);
}

/**
 * @brief Drop a consumed wake once the ring is empty, then rearm if needed.
 *
 * @param[in,out] ev Queue.
 */
static void wake_after(struct vevent *ev)
{
    if (ev->wake_fd < 0 || vds_ring_count(ev->ring) != 0) {
        return;
    }
    wake_clear(ev->wake_fd);
    atomic_store_explicit(&ev->wake_pending, 0, memory_order_release);
    if (vds_ring_count(ev->ring) != 0) {
        note_wake(ev);
    }
}

/**
 * @brief Close the eventfd and the timerfd.
 *
 * @param[in,out] ev Queue.
 */
static void wake_close(struct vevent *ev)
{
    if (ev->wake_fd >= 0) {
        close(ev->wake_fd);
    }
    ev->wake_fd = -1;
    if (ev->timer_fd >= 0) {
        close(ev->timer_fd);
    }
    ev->timer_fd = -1;
    ev->fd = -1;
}

/**
 * @brief Arm a monotonic timerfd for @p timer_us.
 *
 * The timer does not start a thread and does not raise a signal.
 *
 * @param[in] timer_us Period in microseconds.
 * @return The descriptor, or -1.
 */
static int timer_open(vuint32_t timer_us)
{
    struct itimerspec spec;
    int fd;

    fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (fd < 0) {
        return -1;
    }
    spec.it_interval.tv_sec = (time_t)(timer_us / 1000000u);
    spec.it_interval.tv_nsec = (long)(timer_us % 1000000u) * 1000L;
    spec.it_value = spec.it_interval;
    if (timerfd_settime(fd, 0, &spec, NULL) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/**
 * @brief Free callbacks waiting until a walk finishes.
 *
 * @param[in,out] ev Queue.
 */
static void free_deferred(struct vevent *ev)
{
    while (!vds_list_empty(&ev->deferred)) {
        struct vevent_cb *cb;

        cb = vds_container_of(ev->deferred.next, struct vevent_cb, link);
        vds_list_del(&cb->link);
        vplatform_free(cb);
    }
}

/**
 * @brief Free every callback and the id table.
 *
 * @param[in,out] ev Queue.
 */
static void free_ids(struct vevent *ev)
{
    vuint32_t i;

    if (ev->ids == NULL) {
        return;
    }
    for (i = 0; i < ev->cfg.id_cap; i++) {
        struct vds_list *pos;
        struct vds_list *tmp;

        vds_list_for_each_safe (pos, tmp, &ev->ids[i].cbs) {
            struct vevent_cb *cb;

            cb = vds_container_of(pos, struct vevent_cb, link);
            vds_list_del(&cb->link);
            vplatform_free(cb);
        }
    }
    free_deferred(ev);
    vplatform_free(ev->ids);
    ev->ids = NULL;
}

/**
 * @brief Unlink one callback and free it when no walk is active.
 *
 * @param[in,out] ev Queue.
 * @param[in]     cb Callback object.
 */
static void unlink_cb(struct vevent *ev, struct vevent_cb *cb)
{
    vds_list_del(&cb->link);
    if (ev->walking) {
        vds_list_add_tail(&cb->link, &ev->deferred);
        return;
    }
    vplatform_free(cb);
}

/**
 * @brief Free a queue that failed before the caller received it.
 *
 * @param[in] ev Queue.
 */
static void open_fail(struct vevent *ev)
{
    if (ev->has_thread) {
        atomic_store_explicit(&ev->stop, 1, memory_order_release);
        wake_write_fd(ev->wake_fd);
        (void)vplatform_thread_join(&ev->thread);
        ev->has_thread = 0;
    }
    wake_close(ev);
    vds_ring_destroy(ev->ring);
    free_ids(ev);
    (void)vplatform_mutex_destroy(&ev->mu);
    vplatform_free(ev->deliver);
    vplatform_free(ev);
}

/**
 * @brief Copy one ring record into @p dst and release it.
 *
 * @param[in,out] ev  Queue.
 * @param[out]    dst Buffer of slot_bytes.
 * @return The ring status.
 */
static v_status_t take_record(struct vevent *ev, uint8_t *dst)
{
    void *slot;
    v_status_t st;

    st = vds_ring_claim_read(ev->ring, &slot);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    vplatform_memcpy(dst, slot, ev->slot_bytes);
    vds_ring_advance(ev->ring);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Run the callbacks for one popped record.
 *
 * @param[in,out] ev      Queue.
 * @param[in]     id      Event id.
 * @param[in]     payload Payload bytes.
 * @param[in]     len     Payload length.
 * @return V_STATUS_SUCCESS or V_STATUS_TRY_AGAIN.
 */
static v_status_t run_callbacks(struct vevent *ev, vuint32_t id, const uint8_t *payload,
                                vuint32_t len)
{
    struct vevent_cb *cb;
    struct vds_list *pos;
    struct vds_list *next;
    vuint32_t start;

    if (id >= ev->cfg.id_cap) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (vplatform_mutex_lock(&ev->mu) != 0) {
        return V_STATUS_FAILURE;
    }
    if (vds_list_empty(&ev->ids[id].cbs)) {
        (void)vplatform_mutex_unlock(&ev->mu);
        return V_STATUS_SUCCESS;
    }
    start = ev->gen;
    ev->walking = 1;
    pos = ev->ids[id].cbs.next;
    while (pos != &ev->ids[id].cbs) {
        cb = vds_container_of(pos, struct vevent_cb, link);
        next = pos->next;
        (void)vplatform_mutex_unlock(&ev->mu);
        g_in_cb = 1;
        cb->fn(id, payload, len, cb->user);
        g_in_cb = 0;
        if (vplatform_mutex_lock(&ev->mu) != 0) {
            return V_STATUS_FAILURE;
        }
        if (ev->gen != start) {
            ev->walking = 0;
            free_deferred(ev);
            (void)vplatform_mutex_unlock(&ev->mu);
            return V_STATUS_TRY_AGAIN;
        }
        pos = next;
    }
    ev->walking = 0;
    free_deferred(ev);
    (void)vplatform_mutex_unlock(&ev->mu);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Reject post, wait, and dispatch made from a callback.
 *
 * @return 1 when the caller is inside a callback.
 */
static int callback_blocked(void)
{
    static __thread int logging;

    if (!g_in_cb) {
        return 0;
    }
    if (!logging) {
        logging = 1;
        vevent_err(__func__, __LINE__, "event callback reentered");
        logging = 0;
    }
    return 1;
}

/**
 * @brief Reserve a payload slot and write its header.
 *
 * @param[in,out] ev   Queue.
 * @param[in]     id   Event id.
 * @param[in]     len  Payload bytes.
 * @param[out]    slot Receives the payload address.
 * @return The ring status, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t reserve_slot(struct vevent *ev, vuint32_t id, vuint32_t len, void **slot)
{
    void *rec;
    uint8_t *dst;
    v_status_t st;

    if (ev == NULL || slot == NULL) {
        vevent_err(__func__, __LINE__, "event reserve arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    if (id >= ev->cfg.id_cap || len > ev->cfg.msg_size) {
        vevent_err(__func__, __LINE__, "event post length");
        return V_STATUS_INVALID_PARAMETER;
    }
    st = vds_ring_reserve(ev->ring, &rec);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    dst = rec;
    put_u32(dst, id);
    put_u32(dst + sizeof(id), len);
    *slot = dst + VEVENT_HDR;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Publish a reserved record and coalesce the wake.
 *
 * @param[in,out] ev Queue.
 */
static void publish_slot(struct vevent *ev)
{
    vds_ring_publish(ev->ring);
    note_wake(ev);
}

/**
 * @brief Block until stop or a post, then dispatch. Flush once on the way out.
 *
 * @param[in] arg Queue.
 * @return NULL.
 */
static void *thread_main(void *arg)
{
    struct vevent *ev;

    ev = (struct vevent *)arg;
    while (atomic_load_explicit(&ev->stop, memory_order_acquire) == 0) {
        struct pollfd pfd;
        int pr;

        pfd.fd = ev->wake_fd;
        pfd.events = POLLIN;
        pr = poll(&pfd, 1, -1);
        if (atomic_load_explicit(&ev->stop, memory_order_acquire) != 0) {
            break;
        }
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        (void)vevent_dispatch(ev);
    }
    (void)vevent_dispatch(ev);
    return NULL;
}

/**
 * @brief Open one queue.
 *
 * @param[in]  cfg Queue depth, payload size, id cap, wake, timer, and gap.
 * @param[out] out Receives the queue. NULL on failure.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_NO_MEMORY,
 *         or V_STATUS_NOT_SUPPORTED.
 */
v_status_t vevent_open(const vevent_cfg_t *cfg, vevent_t **out)
{
    struct vevent *ev;
    v_status_t st;
    vuint64_t bytes;
    int fd;

    if (out == NULL || cfg == NULL) {
        vevent_err(__func__, __LINE__, "event open arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    *out = NULL;
    if (cfg->id_cap == 0 || cfg->wake > VEVENT_WAKE_TIMER) {
        vevent_err(__func__, __LINE__, "event open config");
        return V_STATUS_INVALID_PARAMETER;
    }
    if (cfg->wake == VEVENT_WAKE_TIMER && cfg->timer_us == 0) {
        vevent_err(__func__, __LINE__, "event timer period");
        return V_STATUS_INVALID_PARAMETER;
    }
    if (cfg->msg_size > UINT32_MAX - VEVENT_HDR) {
        vevent_err(__func__, __LINE__, "event payload size");
        return V_STATUS_INVALID_PARAMETER;
    }

    ev = vplatform_calloc(1, sizeof(*ev));
    if (ev == NULL) {
        vevent_err(__func__, __LINE__, "event open alloc");
        return V_STATUS_NO_MEMORY;
    }
    ev->cfg = *cfg;
    if (vplatform_mutex_init(&ev->mu) != 0) {
        vplatform_free(ev);
        vevent_err(__func__, __LINE__, "event open alloc");
        return V_STATUS_NO_MEMORY;
    }
    ev->fd = -1;
    ev->wake_fd = -1;
    ev->timer_fd = -1;
    ev->slot_bytes = VEVENT_HDR + cfg->msg_size;
    vds_list_init(&ev->deferred);

    bytes = (vuint64_t)cfg->id_cap * sizeof(*ev->ids);
    if (bytes > (vuint64_t)SIZE_MAX) {
        vevent_err(__func__, __LINE__, "event id table");
        open_fail(ev);
        return V_STATUS_INVALID_PARAMETER;
    }
    ev->ids = vplatform_calloc(cfg->id_cap, sizeof(*ev->ids));
    if (ev->ids != NULL) {
        vuint32_t id;

        for (id = 0; id < cfg->id_cap; id++) {
            vds_list_init(&ev->ids[id].cbs);
        }
    }
    ev->deliver = vplatform_calloc(1, ev->slot_bytes);
    if (ev->ids == NULL || ev->deliver == NULL) {
        vevent_err(__func__, __LINE__, "event open alloc");
        open_fail(ev);
        return V_STATUS_NO_MEMORY;
    }

    st = vds_ring_create(cfg->queue_depth, ev->slot_bytes, &ev->ring);
    if (st != V_STATUS_SUCCESS) {
        open_fail(ev);
        return st;
    }

    if (cfg->wake == VEVENT_WAKE_CALLER || cfg->wake == VEVENT_WAKE_THREAD) {
        fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (fd < 0) {
            vevent_err(__func__, __LINE__, "event fd");
            open_fail(ev);
            return V_STATUS_NOT_SUPPORTED;
        }
        ev->wake_fd = fd;
        if (cfg->wake == VEVENT_WAKE_CALLER) {
            ev->fd = fd;
        }
    }
    if (cfg->wake == VEVENT_WAKE_TIMER) {
        ev->timer_fd = timer_open(cfg->timer_us);
        if (ev->timer_fd < 0) {
            vevent_err(__func__, __LINE__, "event timer");
            open_fail(ev);
            return V_STATUS_NOT_SUPPORTED;
        }
        ev->fd = ev->timer_fd;
    }
    if (cfg->wake == VEVENT_WAKE_THREAD) {
        if (vplatform_thread_create(&ev->thread, thread_main, ev) != 0) {
            vevent_err(__func__, __LINE__, "event thread");
            open_fail(ev);
            return V_STATUS_NOT_SUPPORTED;
        }
        ev->has_thread = 1;
    }

    *out = ev;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Stop a waiter and free @p ev.
 *
 * @param[in] ev Queue, or NULL.
 * @return V_STATUS_SUCCESS.
 */
v_status_t vevent_close(vevent_t *ev)
{
    if (ev == NULL) {
        return V_STATUS_SUCCESS;
    }
    if (ev->has_thread) {
        atomic_store_explicit(&ev->stop, 1, memory_order_release);
        wake_write_fd(ev->wake_fd);
        (void)vplatform_thread_join(&ev->thread);
        ev->has_thread = 0;
    }
    wake_close(ev);
    vds_ring_destroy(ev->ring);
    free_ids(ev);
    (void)vplatform_mutex_destroy(&ev->mu);
    vplatform_free(ev->deliver);
    vplatform_free(ev);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Link one callback at the tail of @p id.
 *
 * @param[in,out] ev   Queue.
 * @param[in]     id   Application event id.
 * @param[in]     fn   Callback.
 * @param[in]     user Pointer passed to @p fn.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vevent_register(vevent_t *ev, vuint32_t id, vevent_fn fn, void *user)
{
    struct vevent_cb *cb;

    if (ev == NULL || fn == NULL || id >= ev->cfg.id_cap) {
        vevent_err(__func__, __LINE__, "event register arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    cb = vplatform_calloc(1, sizeof(*cb));
    if (cb == NULL) {
        vevent_err(__func__, __LINE__, "event callback alloc");
        return V_STATUS_NO_MEMORY;
    }
    cb->fn = fn;
    cb->user = user;
    if (vplatform_mutex_lock(&ev->mu) != 0) {
        vplatform_free(cb);
        return V_STATUS_FAILURE;
    }
    vds_list_add_tail(&cb->link, &ev->ids[id].cbs);
    ev->gen++;
    (void)vplatform_mutex_unlock(&ev->mu);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Unlink and free the callback @p fn at @p id.
 *
 * @param[in,out] ev Queue.
 * @param[in]     id Application event id.
 * @param[in]     fn Callback registered at @p id.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_ITEM_NOT_FOUND.
 */
v_status_t vevent_unregister(vevent_t *ev, vuint32_t id, vevent_fn fn)
{
    struct vds_list *pos;
    struct vds_list *tmp;
    v_status_t st;

    if (ev == NULL || fn == NULL || id >= ev->cfg.id_cap) {
        vevent_err(__func__, __LINE__, "event unregister arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    if (vplatform_mutex_lock(&ev->mu) != 0) {
        return V_STATUS_FAILURE;
    }
    st = V_STATUS_ITEM_NOT_FOUND;
    vds_list_for_each_safe (pos, tmp, &ev->ids[id].cbs) {
        struct vevent_cb *cb;

        cb = vds_container_of(pos, struct vevent_cb, link);
        if (cb->fn != fn) {
            continue;
        }
        unlink_cb(ev, cb);
        ev->gen++;
        st = V_STATUS_SUCCESS;
        break;
    }
    (void)vplatform_mutex_unlock(&ev->mu);
    return st;
}

/**
 * @brief Reserve the next payload so the caller can write it in place.
 *
 * @param[in,out] ev   Queue.
 * @param[in]     id   Application event id.
 * @param[in]     len  Payload bytes.
 * @param[out]    slot Receives the payload address.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_BUFFER_FULL,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vevent_reserve(vevent_t *ev, vuint32_t id, vuint32_t len, void **slot)
{
    if (callback_blocked()) {
        return V_STATUS_INVALID_PARAMETER;
    }
    return reserve_slot(ev, id, len, slot);
}

/**
 * @brief Publish the payload reserved by vevent_reserve.
 *
 * @param[in,out] ev Queue that has a reserved payload.
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER from a callback.
 */
v_status_t vevent_publish(vevent_t *ev)
{
    if (callback_blocked()) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (ev == NULL) {
        vevent_err(__func__, __LINE__, "event publish arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    publish_slot(ev);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Enqueue @p msg and coalesce wakes inside wake_gap_us.
 *
 * @param[in,out] ev  Queue.
 * @param[in]     id  Application event id.
 * @param[in]     msg Payload, or NULL when @p len is 0.
 * @param[in]     len Payload bytes.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_BUFFER_FULL,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vevent_post(vevent_t *ev, vuint32_t id, const void *msg, vuint32_t len)
{
    void *slot;
    v_status_t st;

    if (callback_blocked()) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (len > 0 && msg == NULL) {
        vevent_err(__func__, __LINE__, "event post arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    st = reserve_slot(ev, id, len, &slot);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    if (len > 0) {
        vplatform_memcpy(slot, msg, len);
    }
    publish_slot(ev);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Pop queued payloads and run each id's callbacks in registration order.
 *
 * @param[in,out] ev Queue.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_TRY_AGAIN.
 */
v_status_t vevent_dispatch(vevent_t *ev)
{
    int held;

    if (callback_blocked()) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (ev == NULL) {
        vevent_err(__func__, __LINE__, "event dispatch arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    held = 0;
    if (!atomic_compare_exchange_strong_explicit(&ev->dispatching, &held, 1, memory_order_acq_rel,
                                                 memory_order_acquire)) {
        return V_STATUS_TRY_AGAIN;
    }
    for (;;) {
        vuint32_t id;
        vuint32_t len;
        v_status_t st;

        st = take_record(ev, ev->deliver);
        if (st == V_STATUS_ITEM_NOT_FOUND) {
            break;
        }
        if (st != V_STATUS_SUCCESS) {
            atomic_store_explicit(&ev->dispatching, 0, memory_order_release);
            return st;
        }
        id = get_u32(ev->deliver);
        len = get_u32(ev->deliver + sizeof(id));
        if (len > ev->cfg.msg_size) {
            vevent_err(__func__, __LINE__, "event record length");
            atomic_store_explicit(&ev->dispatching, 0, memory_order_release);
            return V_STATUS_FAILURE;
        }
        st = run_callbacks(ev, id, ev->deliver + VEVENT_HDR, len);
        if (st != V_STATUS_SUCCESS) {
            wake_after(ev);
            atomic_store_explicit(&ev->dispatching, 0, memory_order_release);
            return st;
        }
    }
    wake_after(ev);
    atomic_store_explicit(&ev->dispatching, 0, memory_order_release);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Wait until the wake descriptor is readable, or until @p timeout_us.
 *
 * @param[in,out] ev         Queue.
 * @param[in]     timeout_us Wait limit in microseconds.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_TRY_AGAIN.
 */
v_status_t vevent_wait(vevent_t *ev, vuint32_t timeout_us)
{
    struct pollfd pfd;
    int ms;
    int pr;

    if (callback_blocked()) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (ev == NULL) {
        vevent_err(__func__, __LINE__, "event wait arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    if (ev->cfg.wake == VEVENT_WAKE_THREAD) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (ev->fd < 0) {
        vevent_err(__func__, __LINE__, "event wait arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    if (timeout_us == 0) {
        ms = 0;
    } else {
        ms = (int)((timeout_us + 999u) / 1000u);
    }
    pfd.fd = ev->fd;
    pfd.events = POLLIN;
    pr = poll(&pfd, 1, ms);
    if (pr < 0) {
        if (errno == EINTR) {
            return V_STATUS_TRY_AGAIN;
        }
        vevent_err(__func__, __LINE__, "event wait");
        return V_STATUS_FAILURE;
    }
    if (pr == 0) {
        return V_STATUS_TRY_AGAIN;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Return the caller's eventfd, the timerfd, or a status.
 *
 * @param[in] ev Queue, or NULL.
 * @return A descriptor, -1, or V_STATUS_INVALID_PARAMETER.
 */
int vevent_fd(const vevent_t *ev)
{
    if (ev == NULL) {
        return -1;
    }
    if (ev->cfg.wake == VEVENT_WAKE_THREAD) {
        return V_STATUS_INVALID_PARAMETER;
    }
    return ev->fd;
}

/**
 * @brief Return how many payloads are queued.
 *
 * @param[in] ev Queue, or NULL.
 * @return Occupied records, or 0.
 */
vuint32_t vevent_count(const vevent_t *ev)
{
    if (ev == NULL) {
        return 0;
    }
    return vds_ring_count(ev->ring);
}

/**
 * @brief Return the queue_depth passed to open.
 *
 * @param[in] ev Queue, or NULL.
 * @return Depth, or 0.
 */
vuint32_t vevent_depth(const vevent_t *ev)
{
    if (ev == NULL) {
        return 0;
    }
    return ev->cfg.queue_depth;
}

/**
 * @brief Return the wake passed to open.
 *
 * @param[in] ev Queue, or NULL.
 * @return Wake, or VEVENT_WAKE_CALLER when @p ev is NULL.
 */
vevent_wake_t vevent_wake(const vevent_t *ev)
{
    if (ev == NULL) {
        return VEVENT_WAKE_CALLER;
    }
    return ev->cfg.wake;
}
