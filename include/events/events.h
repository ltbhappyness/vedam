/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VEDAM_EVENTS_H
#define VEDAM_EVENTS_H

#include "api/vi/types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum vevent_wake {
    VEVENT_WAKE_CALLER = 0,
    VEVENT_WAKE_THREAD = 1,
    VEVENT_WAKE_TIMER = 2
} vevent_wake_t;

typedef struct vevent vevent_t;

/**
 * @brief Settings for one event queue.
 *
 * @p queue_depth is the ring record count and must be a power of two.
 * @p msg_size is the user payload only. The library stores the id and the
 * length beside that payload. @p id_cap is the maximum number of distinct
 * event ids. @p timer_us is the timer period in microseconds. @p wake_gap_us
 * is how long vevent_post coalesces wakes after one wake has been sent.
 * Zero sends a wake on every post.
 */
typedef struct vevent_cfg {
    vuint32_t queue_depth;
    vuint32_t msg_size;
    vuint32_t id_cap;
    vevent_wake_t wake;
    vuint32_t timer_us;
    vuint32_t wake_gap_us;
} vevent_cfg_t;

/**
 * @brief Callback for one event id.
 *
 * A callback returns immediately. It does not post, does not wait, and does
 * not dispatch. Those calls return V_STATUS_INVALID_PARAMETER.
 */
typedef void (*vevent_fn)(vuint32_t id, const void *msg, vuint32_t len, void *user);

/**
 * @brief Open one queue. There is no process-wide queue.
 *
 * VEVENT_WAKE_CALLER starts neither a thread nor a timer. vevent_fd returns
 * an eventfd the owner can poll. VEVENT_WAKE_THREAD starts one thread that
 * waits and then dispatches. vevent_wait and vevent_fd on that queue return
 * V_STATUS_INVALID_PARAMETER. If the thread cannot start, open returns
 * V_STATUS_NOT_SUPPORTED and leaves @p out NULL. VEVENT_WAKE_TIMER arms a
 * CLOCK_MONOTONIC timerfd and starts no thread. vevent_fd returns that
 * descriptor. If timerfd_create fails, open returns V_STATUS_NOT_SUPPORTED
 * and leaves @p out NULL.
 *
 * @param[in]  cfg Queue depth, payload size, id cap, wake, timer, and gap.
 * @param[out] out Receives the queue. NULL on failure.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_NO_MEMORY,
 *         or V_STATUS_NOT_SUPPORTED.
 */
v_status_t vevent_open(const vevent_cfg_t *cfg, vevent_t **out);

/**
 * @brief Stop a waiter and free @p ev.
 *
 * @param[in] ev Queue, or NULL.
 * @return V_STATUS_SUCCESS.
 */
v_status_t vevent_close(vevent_t *ev);

/**
 * @brief Link one callback at the tail of @p id.
 *
 * @p id is the application's own value. Any value may be registered until
 * @p id_cap distinct ids are in use. The next new id returns
 * V_STATUS_NO_MEMORY. The callback returns immediately and does not post,
 * wait, or dispatch.
 *
 * @param[in,out] ev   Queue.
 * @param[in]     id   Application event id.
 * @param[in]     fn   Callback.
 * @param[in]     user Pointer passed to @p fn.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vevent_register(vevent_t *ev, vuint32_t id, vevent_fn fn, void *user);

/**
 * @brief Unlink and free the callback @p fn at @p id.
 *
 * @param[in,out] ev Queue.
 * @param[in]     id Application event id.
 * @param[in]     fn Callback registered at @p id.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_ITEM_NOT_FOUND.
 */
v_status_t vevent_unregister(vevent_t *ev, vuint32_t id, vevent_fn fn);

/**
 * @brief Reserve the next payload so the caller can write it in place.
 *
 * Publish with vevent_publish. A callback's call returns
 * V_STATUS_INVALID_PARAMETER. A full ring returns V_STATUS_BUFFER_FULL.
 * A lost race returns V_STATUS_TRY_AGAIN. Reserve does not allocate.
 *
 * @param[in,out] ev   Queue.
 * @param[in]     id   Application event id stored with the payload.
 * @param[in]     len  Payload bytes. Not greater than msg_size.
 * @param[out]    slot Receives the payload address.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_BUFFER_FULL,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vevent_reserve(vevent_t *ev, vuint32_t id, vuint32_t len, void **slot);

/**
 * @brief Publish the payload reserved by vevent_reserve and coalesce the wake.
 *
 * @param[in,out] ev Queue that has a reserved payload.
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER from a callback.
 */
v_status_t vevent_publish(vevent_t *ev);

/**
 * @brief Enqueue @p msg and coalesce wakes inside wake_gap_us.
 *
 * @p len greater than msg_size returns V_STATUS_INVALID_PARAMETER. A full
 * ring returns V_STATUS_BUFFER_FULL. A second post that loses the race
 * returns V_STATUS_TRY_AGAIN. A callback's post returns
 * V_STATUS_INVALID_PARAMETER. Post does not allocate.
 *
 * @param[in,out] ev  Queue.
 * @param[in]     id  Application event id stored with the payload.
 * @param[in]     msg Payload, or NULL when @p len is 0.
 * @param[in]     len Payload bytes.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_BUFFER_FULL,
 *         or V_STATUS_TRY_AGAIN.
 */
v_status_t vevent_post(vevent_t *ev, vuint32_t id, const void *msg, vuint32_t len);

/**
 * @brief Pop queued payloads and run each id's callbacks in registration order.
 *
 * A callback returns immediately. It does not post, wait, or dispatch. If
 * the callback list changes during the walk, dispatch returns
 * V_STATUS_TRY_AGAIN. Callbacks already called stay called. A second
 * dispatch returns V_STATUS_TRY_AGAIN. A callback's dispatch returns
 * V_STATUS_INVALID_PARAMETER.
 *
 * @param[in,out] ev Queue.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_TRY_AGAIN.
 */
v_status_t vevent_dispatch(vevent_t *ev);

/**
 * @brief Wait until the wake descriptor is readable, or until @p timeout_us.
 *
 * Does not dispatch. The owner calls vevent_dispatch after this returns
 * success. VEVENT_WAKE_THREAD returns V_STATUS_INVALID_PARAMETER. A timeout
 * returns V_STATUS_TRY_AGAIN. A callback's wait returns
 * V_STATUS_INVALID_PARAMETER.
 *
 * @param[in,out] ev         Queue.
 * @param[in]     timeout_us Wait limit in microseconds. Zero polls once.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_TRY_AGAIN.
 */
v_status_t vevent_wait(vevent_t *ev, vuint32_t timeout_us);

/**
 * @brief Return the caller's eventfd, the timerfd, or a status.
 *
 * VEVENT_WAKE_CALLER returns the eventfd. VEVENT_WAKE_TIMER returns the
 * timerfd. VEVENT_WAKE_THREAD returns V_STATUS_INVALID_PARAMETER. NULL
 * returns -1.
 *
 * @param[in] ev Queue, or NULL.
 * @return A descriptor, -1, or V_STATUS_INVALID_PARAMETER.
 */
int vevent_fd(const vevent_t *ev);

/**
 * @brief Return how many payloads are queued.
 *
 * @param[in] ev Queue, or NULL.
 * @return Occupied records, or 0.
 */
vuint32_t vevent_count(const vevent_t *ev);

/**
 * @brief Return the queue_depth passed to open.
 *
 * @param[in] ev Queue, or NULL.
 * @return Depth, or 0.
 */
vuint32_t vevent_depth(const vevent_t *ev);

/**
 * @brief Return the wake passed to open.
 *
 * @param[in] ev Queue, or NULL.
 * @return Wake, or VEVENT_WAKE_CALLER when @p ev is NULL.
 */
vevent_wake_t vevent_wake(const vevent_t *ev);

/**
 * @brief Report an error from this library.
 *
 * A strong definition may override this function. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vevent_err(const char *func, unsigned line, const char *fmt, ...);

/**
 * @brief Report a warning from this library.
 *
 * A strong definition may override this function. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vevent_warn(const char *func, unsigned line, const char *fmt, ...);

/**
 * @brief Report an informational record from this library.
 *
 * A strong definition may override this function. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vevent_info(const char *func, unsigned line, const char *fmt, ...);

/**
 * @brief Report a debug record from this library.
 *
 * A strong definition may override this function. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vevent_debug(const char *func, unsigned line, const char *fmt, ...);

#ifdef __cplusplus
}
#endif

#endif /* VEDAM_EVENTS_H */
