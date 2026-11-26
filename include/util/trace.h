/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef V_UTIL_TRACE_H
#define V_UTIL_TRACE_H

#include "util/log.h"

/**
 * @brief Post enter, exit, and state on vedam_node()->trace.
 *
 * The record has the same shape as a log record. It does not copy a Vedam
 * message. A null node or a null instance writes nothing. The caller includes
 * core/node.h. The trace default threshold is info.
 */
#define vtrace_enter()                                                                             \
    do {                                                                                           \
        vedam_t *node_ = vedam_node();                                                             \
        if (node_ != NULL) {                                                                       \
            (void)vlog_emit(node_->trace, VLOG_INFO, __func__, __LINE__, "enter");                 \
        }                                                                                          \
    } while (0)
#define vtrace_exit()                                                                              \
    do {                                                                                           \
        vedam_t *node_ = vedam_node();                                                             \
        if (node_ != NULL) {                                                                       \
            (void)vlog_emit(node_->trace, VLOG_INFO, __func__, __LINE__, "exit");                  \
        }                                                                                          \
    } while (0)
#define vtrace_state(fmt, ...)                                                                     \
    do {                                                                                           \
        vedam_t *node_ = vedam_node();                                                             \
        if (node_ != NULL) {                                                                       \
            (void)vlog_emit(node_->trace, VLOG_INFO, __func__, __LINE__, fmt, ##__VA_ARGS__);      \
        }                                                                                          \
    } while (0)

#endif
