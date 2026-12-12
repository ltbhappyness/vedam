/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef V_UTIL_LOG_H
#define V_UTIL_LOG_H

#include "api/vi/types.h"

#include <stdarg.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Syslog severity numbers. A smaller number is more severe.
 *
 * A record is kept when its number is less than or equal to the threshold
 * stored on that log instance.
 */
enum vlog_level {
    VLOG_EMERG = 0,
    VLOG_ALERT = 1,
    VLOG_CRIT = 2,
    VLOG_ERR = 3,
    VLOG_WARNING = 4,
    VLOG_NOTICE = 5,
    VLOG_INFO = 6,
    VLOG_DEBUG = 7
};

/**
 * @brief Log event id. VLOG_ID_COUNT is the id cap passed to the event queue.
 */
enum vlog_id { VLOG_ID_RECORD = 0, VLOG_ID_COUNT = 1 };

typedef struct vlog vlog_t;

/**
 * @brief Open one log queue and its thread.
 *
 * The queue holds 64 records. A line is capped at 1024 bytes. The instance
 * uses VEVENT_WAKE_THREAD. @p threshold is the highest severity number kept.
 *
 * @param[in]  threshold VLOG_EMERG .. VLOG_DEBUG.
 * @param[out] out       Receives the log. NULL on failure.
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_NO_MEMORY,
 *         or V_STATUS_NOT_SUPPORTED.
 */
v_status_t vlog_open(vuint32_t threshold, vlog_t **out);

/**
 * @brief Stop the thread and free @p log.
 *
 * @param[in] log Log, or NULL.
 */
void vlog_close(vlog_t *log);

/**
 * @brief Return the highest severity number @p log keeps.
 *
 * @param[in] log Log, or NULL.
 * @return The threshold, or 0 when @p log is NULL.
 */
vuint32_t vlog_threshold(const vlog_t *log);

/**
 * @brief Post one record on @p log.
 *
 * A null @p log writes nothing. The level is checked against that instance
 * before a record is built or posted. A full queue returns
 * V_STATUS_BUFFER_FULL and does not drop a record already stored.
 *
 * @param[in,out] log   Log, or NULL.
 * @param[in]     level Severity number.
 * @param[in]     func  Function name.
 * @param[in]     line  Source line.
 * @param[in]     fmt   printf format, or NULL.
 * @return V_STATUS_SUCCESS, V_STATUS_BUFFER_FULL, or V_STATUS_TRY_AGAIN.
 */
v_status_t vlog_emit(vlog_t *log, vuint32_t level, const char *func, vuint32_t line,
                     const char *fmt, ...);

/**
 * @brief Post one record on @p log from a va_list.
 *
 * vlog_emit cannot take a list the caller already started. A null @p log
 * writes nothing. The level is checked before a record is built or posted.
 * A full queue returns V_STATUS_BUFFER_FULL and does not drop a stored record.
 *
 * @param[in,out] log   Log, or NULL.
 * @param[in]     level Severity number.
 * @param[in]     func  Function name.
 * @param[in]     line  Source line.
 * @param[in]     fmt   printf format, or NULL.
 * @param[in]     ap    Format arguments already started by the caller.
 * @return V_STATUS_SUCCESS, V_STATUS_BUFFER_FULL, or V_STATUS_TRY_AGAIN.
 */
v_status_t vlog_emitv(vlog_t *log, vuint32_t level, const char *func, vuint32_t line,
                      const char *fmt, va_list ap);

/**
 * @brief Post on vedam_node()->log.
 *
 * A null node or a null instance writes nothing. The caller includes
 * core/node.h. core, va, via, vta, src/lib, and the lock use these.
 */
#define vlog_debug(fmt, ...)                                                                       \
    do {                                                                                           \
        vedam_t *node_ = vedam_node();                                                             \
        if (node_ != NULL) {                                                                       \
            (void)vlog_emit(node_->log, VLOG_DEBUG, __func__, __LINE__, fmt, ##__VA_ARGS__);       \
        }                                                                                          \
    } while (0)
#define vlog_info(fmt, ...)                                                                        \
    do {                                                                                           \
        vedam_t *node_ = vedam_node();                                                             \
        if (node_ != NULL) {                                                                       \
            (void)vlog_emit(node_->log, VLOG_INFO, __func__, __LINE__, fmt, ##__VA_ARGS__);        \
        }                                                                                          \
    } while (0)
#define vlog_warn(fmt, ...)                                                                        \
    do {                                                                                           \
        vedam_t *node_ = vedam_node();                                                             \
        if (node_ != NULL) {                                                                       \
            (void)vlog_emit(node_->log, VLOG_WARNING, __func__, __LINE__, fmt, ##__VA_ARGS__);     \
        }                                                                                          \
    } while (0)
#define vlog_error(fmt, ...)                                                                       \
    do {                                                                                           \
        vedam_t *node_ = vedam_node();                                                             \
        if (node_ != NULL) {                                                                       \
            (void)vlog_emit(node_->log, VLOG_ERR, __func__, __LINE__, fmt, ##__VA_ARGS__);         \
        }                                                                                          \
    } while (0)

#ifdef __cplusplus
}
#endif

#endif /* V_UTIL_LOG_H */
