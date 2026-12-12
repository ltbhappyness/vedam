/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VTA_GRPC_MODULE_H
#define VTA_GRPC_MODULE_H

#include "vii/types.h"
#include "vti/codec.h"
#include "vti/vti.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { VTI_GRPC_MODULE_ABI = 2 };

struct vti_grpc_import {
    vuint32_t abi;
    v_status_t (*serve_path)(const char *path, const uint8_t *body, size_t body_len, uint8_t *out,
                             size_t out_cap, size_t *out_len, v_status_t *overall,
                             struct vti_codec_mem *mem);
    v_status_t (*encode)(const vii_msg_t *call, v_status_t overall, int reply, uint8_t *buf,
                         size_t cap, size_t *out_len, vti_codec_ws_t *ws);
    v_status_t (*decode)(const uint8_t *buf, size_t len, vii_msg_t *call, v_status_t *overall,
                         vti_codec_ws_t *ws, struct vti_codec_mem *mem);
    vti_codec_ws_t *(*ws_create)(void);
    void (*ws_destroy)(vti_codec_ws_t *ws);
    const char *(*service_name)(v_class_id_t class_id, vuint32_t major);
    const char *(*verb_name)(v_verb_t verb);
    int (*uds_path)(char *buf, size_t cap);
    int (*addr_loopback)(const char *address);
    const char *tls_cert;
    const char *tls_key;
    const char *tls_ca;
    void (*log_info)(const char *text);
    void (*log_error)(const char *text);
};

struct vti_grpc_export {
    vuint32_t abi;
    const vti_ops_t *tcp_ops;
    const vti_ops_t *uds_ops;
    const char *(*bound)(vti_desc_t *desc);
    v_status_t (*last_peer)(vti_desc_t *desc, char *buf, size_t cap);
};

typedef v_status_t (*vti_grpc_module_init_fn)(const struct vti_grpc_import *imp,
                                              struct vti_grpc_export *exp);

/* Filled by vti_grpc_module_init. Callers in this folder read it. */
extern const struct vti_grpc_import *vti_grpc_imp;

extern const vti_ops_t vti_grpc_tcp_table;
extern const vti_ops_t vti_grpc_uds_table;

const char *vti_grpc_table_bound(vti_desc_t *desc);
v_status_t vti_grpc_table_peer(vti_desc_t *desc, char *buf, size_t cap);

v_status_t vti_grpc_module_init(const struct vti_grpc_import *imp, struct vti_grpc_export *exp);

#ifdef __cplusplus
}
#endif

#endif /* VTA_GRPC_MODULE_H */
