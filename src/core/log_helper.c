/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "bus/bus.h"
#include "core/node.h"
#include "ds/ring.h"
#include "events/events.h"
#include "util/log.h"

#include <stdarg.h>

/*
 * A unit that is always linked takes this address so the static archive
 * extracts these strong definitions. Without that address, the weak bodies
 * remain.
 */
char vedam_log_helper_anchor;

/**
 * @brief Post one library record on the node log.
 *
 * A null node writes nothing. The level check stays inside vlog_emitv.
 *
 * @param[in] level Severity number.
 * @param[in] func  Function name.
 * @param[in] line  Source line.
 * @param[in] fmt   printf format.
 * @param[in] ap    Format arguments.
 */
static void node_emit(vuint32_t level, const char *func, unsigned line, const char *fmt, va_list ap)
{
    if (g_vedam_node == NULL) {
        return;
    }

    (void)vlog_emitv(g_vedam_node->log, level, func, (vuint32_t)line, fmt, ap);
}

/**
 * @brief Strong data-structure error log. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vds_err(const char *func, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    node_emit(VLOG_ERR, func, line, fmt, ap);
    va_end(ap);
}

/**
 * @brief Strong data-structure warning log. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vds_warn(const char *func, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    node_emit(VLOG_WARNING, func, line, fmt, ap);
    va_end(ap);
}

/**
 * @brief Strong data-structure info log. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vds_info(const char *func, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    node_emit(VLOG_INFO, func, line, fmt, ap);
    va_end(ap);
}

/**
 * @brief Strong data-structure debug log. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vds_debug(const char *func, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    node_emit(VLOG_DEBUG, func, line, fmt, ap);
    va_end(ap);
}

/**
 * @brief Strong event error log. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vevent_err(const char *func, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    node_emit(VLOG_ERR, func, line, fmt, ap);
    va_end(ap);
}

/**
 * @brief Strong event warning log. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vevent_warn(const char *func, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    node_emit(VLOG_WARNING, func, line, fmt, ap);
    va_end(ap);
}

/**
 * @brief Strong event info log. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vevent_info(const char *func, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    node_emit(VLOG_INFO, func, line, fmt, ap);
    va_end(ap);
}

/**
 * @brief Strong event debug log. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vevent_debug(const char *func, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    node_emit(VLOG_DEBUG, func, line, fmt, ap);
    va_end(ap);
}

/**
 * @brief Strong bus error log. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vbus_err(const char *func, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    node_emit(VLOG_ERR, func, line, fmt, ap);
    va_end(ap);
}

/**
 * @brief Strong bus warning log. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vbus_warn(const char *func, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    node_emit(VLOG_WARNING, func, line, fmt, ap);
    va_end(ap);
}

/**
 * @brief Strong bus info log. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vbus_info(const char *func, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    node_emit(VLOG_INFO, func, line, fmt, ap);
    va_end(ap);
}

/**
 * @brief Strong bus debug log. The weak body writes nothing.
 *
 * @param[in] func Function name.
 * @param[in] line Source line.
 * @param[in] fmt  printf format.
 */
void vbus_debug(const char *func, unsigned line, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    node_emit(VLOG_DEBUG, func, line, fmt, ap);
    va_end(ap);
}
