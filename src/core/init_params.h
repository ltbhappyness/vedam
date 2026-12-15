/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 *
 * THIS IS GENERATED CODE AND DO NOT EDIT
 */
#ifndef CORE_INIT_PARAMS_H
#define CORE_INIT_PARAMS_H

#include "api/vi/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Settings loaded once before the queues open.
 *
 * A field the file omits keeps the descriptor default. A key the descriptor
 * does not name is ignored.
 */
struct init_params {
    struct {
        struct {
            char host[128];
            vuint16_t port;
            char uds[108];
        } grpc;
        struct {
            char host[128];
            vuint16_t port;
        } connect;
        struct {
            char host[128];
            vuint16_t port;
        } h3;
    } listen;
    struct {
        char cert[256];
        char key[256];
        char ca[256];
    } tls;
    struct {
        vbool_t enabled;
        vuint32_t level;
    } log;
    struct {
        vbool_t enabled;
    } trace;
    struct {
        char name[32];
    } labels[4];
    vuint32_t labels_count;
};

/**
 * @brief Fill @p out from the file @p path, or from defaults when @p path is NULL.
 *
 * @param[in]  path File path, or NULL.
 * @param[out] out  Settings to fill.
 * @return V_STATUS_SUCCESS, V_STATUS_NO_MEMORY, or V_STATUS_INVALID_PARAMETER.
 */
v_status_t core_load_init_params(const char *path, struct init_params *out);

#ifdef __cplusplus
}
#endif

#endif /* CORE_INIT_PARAMS_H */
