/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#define _POSIX_C_SOURCE 200809L

#include "util/log.h"

#include "events/events.h"
#include "platform/memory.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

enum { VLOG_SITES = 16, VLOG_BURST = 5, VLOG_DEPTH = 64, VLOG_GAP_US = 1000, VLOG_MSG = 1024 };

struct vlog_site {
    const char *func;
    uint32_t line;
    _Atomic uint64_t state;
};

struct vlog_rec {
    vuint32_t level;
    vuint32_t line;
    vuint64_t sec;
    vuint32_t nsec;
    const char *func;
    char msg[VLOG_MSG];
};

struct vlog {
    vevent_t *ev;
    vuint32_t threshold;
    struct vlog_site site[VLOG_SITES];
};

static __thread int g_direct;
static __thread int g_depth;

/**
 * @brief Name one syslog number.
 *
 * @param[in] level Severity number.
 * @return A short name.
 */
static const char *level_name(vuint32_t level)
{
    static const char *name[] = {"emerg",   "alert",  "crit", "err",
                                 "warning", "notice", "info", "debug"};

    if (level > VLOG_DEBUG) {
        return "debug";
    }
    return name[level];
}

/**
 * @brief Format CLOCK_REALTIME as 2026-11-25T19:28:28.546993+00:00.
 *
 * @param[out] dst  Destination.
 * @param[in]  cap  Bytes available at @p dst.
 * @param[in]  sec  Seconds.
 * @param[in]  nsec Nanoseconds.
 */
static void format_stamp(char *dst, size_t cap, vuint64_t sec, vuint32_t nsec)
{
    struct tm tm;
    time_t when;
    vuint32_t usec;

    when = (time_t)sec;
    usec = nsec / 1000u;
    if (gmtime_r(&when, &tm) == NULL) {
        snprintf(dst, cap, "1970-01-01T00:00:00.000000+00:00");
        return;
    }
    snprintf(dst, cap, "%04d-%02d-%02dT%02d:%02d:%02d.%06u+00:00", tm.tm_year + 1900, tm.tm_mon + 1,
             tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, usec);
}

/**
 * @brief Write one record. The stamp is formatted immediately before the write.
 *
 * @param[in] rec Record, or NULL.
 */
static void vlog_write(const struct vlog_rec *rec)
{
    char stamp[40];

    if (rec == NULL) {
        return;
    }
    format_stamp(stamp, sizeof(stamp), rec->sec, rec->nsec);
    fprintf(stdout, "%s %s %s:%u %s\n", stamp, level_name(rec->level),
            rec->func != NULL ? rec->func : "", rec->line, rec->msg);
}

/**
 * @brief Print one queued record on the log thread.
 *
 * @param[in] id   Event id. Unused.
 * @param[in] msg  Log record.
 * @param[in] len  Byte length.
 * @param[in] user Unused.
 */
static void log_print(vuint32_t id, const void *msg, vuint32_t len, void *user)
{
    (void)id;
    (void)user;
    g_direct = 1;
    if (msg == NULL || len < sizeof(struct vlog_rec)) {
        return;
    }
    vlog_write((const struct vlog_rec *)msg);
}

/**
 * @brief Drop a site that already emitted its burst in this second.
 *
 * @param[in,out] log  Log.
 * @param[in]     func Function name.
 * @param[in]     line Source line.
 * @param[in]     now  Timestamp already taken, in nanoseconds.
 * @return 1 when the record is dropped.
 */
/**
 * @brief Pack a one-second window and a count into one word.
 *
 * @param[in] sec   Seconds.
 * @param[in] count Count in that second.
 * @return Packed state. The high bit stays clear.
 */
static uint64_t site_pack(uint32_t sec, uint32_t count)
{
    return ((uint64_t)sec << 32) | (uint64_t)count;
}

static int vlog_suppress(struct vlog *log, const char *func, vuint32_t line, vuint64_t now)
{
    uint64_t cur;
    uint64_t neu;
    uint32_t sec;
    uint32_t count;
    int attempt;
    int i;
    int free_i;

    sec = (uint32_t)(now / 1000000000ull);
    for (attempt = 0; attempt < 4; attempt++) {
        free_i = -1;
        for (i = 0; i < VLOG_SITES; i++) {
            cur = atomic_load_explicit(&log->site[i].state, memory_order_acquire);
            if (cur == 0) {
                if (free_i < 0) {
                    free_i = i;
                }
                continue;
            }
            if ((cur & (1ull << 63)) != 0) {
                continue;
            }
            if (log->site[i].func != func || log->site[i].line != line) {
                continue;
            }
            for (;;) {
                cur = atomic_load_explicit(&log->site[i].state, memory_order_acquire);
                if (log->site[i].func != func || log->site[i].line != line) {
                    break;
                }
                if ((uint32_t)(cur >> 32) != sec) {
                    neu = site_pack(sec, 1);
                    if (atomic_compare_exchange_strong_explicit(&log->site[i].state, &cur, neu,
                                                                memory_order_acq_rel,
                                                                memory_order_acquire)) {
                        return 0;
                    }
                    continue;
                }
                count = (uint32_t)cur;
                neu = site_pack(sec, count + 1u);
                if (atomic_compare_exchange_strong_explicit(&log->site[i].state, &cur, neu,
                                                            memory_order_acq_rel,
                                                            memory_order_acquire)) {
                    return count + 1u > VLOG_BURST;
                }
            }
        }
        if (free_i < 0) {
            free_i = 0;
        }
        cur = 0;
        if (!atomic_compare_exchange_strong_explicit(&log->site[free_i].state, &cur, 1ull << 63,
                                                     memory_order_acq_rel, memory_order_acquire)) {
            continue;
        }
        log->site[free_i].func = func;
        log->site[free_i].line = line;
        atomic_store_explicit(&log->site[free_i].state, site_pack(sec, 1), memory_order_release);
        return 0;
    }
    return 0;
}

/**
 * @brief Fill @p rec from a timestamp already taken.
 *
 * @param[out] rec   Record.
 * @param[in]  level Severity number.
 * @param[in]  func  Function name.
 * @param[in]  line  Source line.
 * @param[in]  ts    CLOCK_REALTIME sample.
 * @param[in]  fmt   printf format, or NULL.
 * @param[in]  ap    Format arguments.
 */
static void fill_rec(struct vlog_rec *rec, vuint32_t level, const char *func, vuint32_t line,
                     const struct timespec *ts, const char *fmt, va_list ap)
{
    rec->level = level;
    rec->line = line;
    rec->sec = (vuint64_t)ts->tv_sec;
    rec->nsec = (vuint32_t)ts->tv_nsec;
    rec->func = func;
    rec->msg[0] = '\0';
    if (fmt != NULL) {
        vsnprintf(rec->msg, sizeof(rec->msg), fmt, ap);
    }
}

/**
 * @brief Open one log queue and its thread.
 *
 * @param[in]  threshold Highest severity number kept.
 * @param[out] out       Receives the log. NULL on failure.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_NO_MEMORY,
 *         or V_STATUS_NOT_SUPPORTED.
 */
v_status_t vlog_open(vuint32_t threshold, vlog_t **out)
{
    vevent_cfg_t cfg;
    vlog_t *log;
    v_status_t st;

    if (out == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    *out = NULL;

    log = vplatform_calloc(1, sizeof(*log));
    if (log == NULL) {
        return V_STATUS_NO_MEMORY;
    }
    log->threshold = threshold;

    vplatform_memset(&cfg, 0, sizeof(cfg));
    cfg.queue_depth = VLOG_DEPTH;
    cfg.msg_size = sizeof(struct vlog_rec);
    cfg.id_cap = VLOG_ID_COUNT;
#if VEDAM_NODE_PROFILE_E
    /* One thread. The wake is a flag, so the log does not start a waiter. */
    cfg.wake = VEVENT_WAKE_CALLER;
#else
    cfg.wake = VEVENT_WAKE_THREAD;
#endif
    cfg.wake_gap_us = VLOG_GAP_US;
    st = vevent_open(&cfg, &log->ev);
    if (st != V_STATUS_SUCCESS) {
        vplatform_free(log);
        return st;
    }

    st = vevent_register(log->ev, VLOG_ID_RECORD, log_print, NULL);
    if (st != V_STATUS_SUCCESS) {
        vevent_close(log->ev);
        vplatform_free(log);
        return st;
    }
    *out = log;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Stop the thread and free @p log.
 *
 * @param[in] log Log, or NULL.
 */
void vlog_close(vlog_t *log)
{
    if (log == NULL) {
        return;
    }
    vevent_close(log->ev);
    log->ev = NULL;
    vplatform_free(log);
}

/**
 * @brief Return the highest severity number @p log keeps.
 *
 * @param[in] log Log, or NULL.
 * @return The threshold, or 0 when @p log is NULL.
 */
vuint32_t vlog_threshold(const vlog_t *log)
{
    if (log == NULL) {
        return 0;
    }
    return log->threshold;
}

/**
 * @brief Build one record on @p log and post it.
 *
 * @param[in,out] log   Log.
 * @param[in]     level Severity number.
 * @param[in]     func  Function name.
 * @param[in]     line  Source line.
 * @param[in]     fmt   printf format, or NULL.
 * @param[in]     ap    Format arguments.
 * @return V_STATUS_SUCCESS, V_STATUS_BUFFER_FULL, or V_STATUS_TRY_AGAIN.
 */
v_status_t vlog_emitv(vlog_t *log, vuint32_t level, const char *func, vuint32_t line,
                      const char *fmt, va_list ap)
{
    struct vlog_rec local;
    struct vlog_rec *rec;
    struct timespec ts;
    vuint64_t now;
    void *slot;
    v_status_t st;

    if (log == NULL || level > log->threshold) {
        return V_STATUS_SUCCESS;
    }
    if (func == NULL) {
        func = "";
    }

    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
        ts.tv_sec = 0;
        ts.tv_nsec = 0;
    }
    now = (vuint64_t)ts.tv_sec * 1000000000ull + (vuint64_t)ts.tv_nsec;
    if (vlog_suppress(log, func, line, now)) {
        return V_STATUS_SUCCESS;
    }

    if (g_direct || g_depth || log->ev == NULL) {
        vplatform_memset(&local, 0, sizeof(local));
        fill_rec(&local, level, func, line, &ts, fmt, ap);
        vlog_write(&local);
        return V_STATUS_SUCCESS;
    }

    g_depth = 1;
    st = vevent_reserve(log->ev, VLOG_ID_RECORD, sizeof(*rec), &slot);
    if (st != V_STATUS_SUCCESS) {
        g_depth = 0;
        return st;
    }
    rec = slot;
    vplatform_memset(rec, 0, sizeof(*rec));
    fill_rec(rec, level, func, line, &ts, fmt, ap);
    st = vevent_publish(log->ev);
    g_depth = 0;
    return st;
}

/**
 * @brief Post one record on @p log.
 *
 * @param[in,out] log   Log, or NULL.
 * @param[in]     level Severity number.
 * @param[in]     func  Function name.
 * @param[in]     line  Source line.
 * @param[in]     fmt   printf format, or NULL.
 * @return V_STATUS_SUCCESS, V_STATUS_BUFFER_FULL, or V_STATUS_TRY_AGAIN.
 */
v_status_t vlog_emit(vlog_t *log, vuint32_t level, const char *func, vuint32_t line,
                     const char *fmt, ...)
{
    va_list ap;
    v_status_t st;

    va_start(ap, fmt);
    st = vlog_emitv(log, level, func, line, fmt, ap);
    va_end(ap);
    return st;
}
