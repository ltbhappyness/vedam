/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "module.h"

#include "core/node.h"
#include "platform/dl.h"
#include "platform/env.h"
#include "util/log.h"
#include "vti/addr.h"
#include "vti/class_uuid.h"
#include "vti/codec.h"
#include "vti/uds.h"

#include <string.h>

static struct vti_grpc_export loaded;
static int is_loaded;

/**
 * @brief Write @p text on the info log.
 *
 * @param[in] text Text, or NULL
 */
static void import_log_info(const char *text)
{
    vlog_info("%s", text != NULL ? text : "");
}

/**
 * @brief Write @p text on the error log.
 *
 * @param[in] text Text, or NULL
 */
static void import_log_error(const char *text)
{
    vlog_error("%s", text != NULL ? text : "");
}

static struct vti_grpc_import imports;

/**
 * @brief Keep a path only when it is non-empty.
 *
 * @param[in] path Path, or NULL
 * @return @p path, or NULL when it is missing or empty.
 */
static const char *path_or_null(const char *path)
{
    if (path == NULL || path[0] == '\0') {
        return NULL;
    }
    return path;
}

/**
 * @brief Fill the import table for this process.
 *
 * @param[in] cert Certificate path, or empty
 * @param[in] key  Private key path, or empty
 * @param[in] ca   CA path, or empty
 */
static void fill_imports(const char *cert, const char *key, const char *ca)
{
    memset(&imports, 0, sizeof(imports));
    imports.abi = VTI_GRPC_MODULE_ABI;
    imports.serve_path = vti_codec_serve_path;
    imports.encode = vti_codec_encode;
    imports.decode = vti_codec_decode;
    imports.ws_create = vti_codec_ws_create;
    imports.ws_destroy = vti_codec_ws_destroy;
    imports.service_name = vti_service_name;
    imports.verb_name = vti_codec_verb_name;
    imports.uds_path = vti_uds_path;
    imports.addr_loopback = vti_addr_loopback;
    imports.tls_cert = path_or_null(cert);
    imports.tls_key = path_or_null(key);
    imports.tls_ca = path_or_null(ca);
    imports.log_info = import_log_info;
    imports.log_error = import_log_error;
}

/**
 * @brief Load the gRPC module and keep its operations.
 *
 * A missing module leaves the carriers closed. Init still succeeds.
 * Empty TLS paths are stored as unset.
 *
 * @param[in] cert Certificate path, or empty
 * @param[in] key  Private key path, or empty
 * @param[in] ca   CA path, or empty
 * @return V_STATUS_SUCCESS when the module is ready, or V_STATUS_NOT_SUPPORTED.
 */
v_status_t vti_grpc_load(const char *cert, const char *key, const char *ca)
{
#if VEDAM_GRPC_LINK_STATIC
    v_status_t st;

    fill_imports(cert, key, ca);
    if (is_loaded) {
        return V_STATUS_SUCCESS;
    }
    st = vti_grpc_module_init(&imports, &loaded);
    if (st != V_STATUS_SUCCESS) {
        vlog_info("grpc module not loaded");
        is_loaded = 0;
        return V_STATUS_NOT_SUPPORTED;
    }
    is_loaded = 1;
    return V_STATUS_SUCCESS;
#else
    struct vplatform_dl *dl;
    vti_grpc_module_init_fn init;
    const char *path;
    v_status_t st;

    fill_imports(cert, key, ca);
    if (is_loaded) {
        return V_STATUS_SUCCESS;
    }
    path = vplatform_getenv("VEDAM_GRPC_MODULE");
    if (path == NULL) {
        path = "libvedam_grpc.so";
    }
    st = vplatform_dl_open(path, &dl);
    if (st != V_STATUS_SUCCESS) {
        vlog_info("grpc module not loaded");
        is_loaded = 0;
        return V_STATUS_NOT_SUPPORTED;
    }
    init = (vti_grpc_module_init_fn)vplatform_dl_sym(dl, "vti_grpc_module_init");
    if (init == NULL) {
        vlog_info("grpc module not loaded");
        is_loaded = 0;
        return V_STATUS_NOT_SUPPORTED;
    }
    st = init(&imports, &loaded);
    if (st != V_STATUS_SUCCESS || loaded.abi != VTI_GRPC_MODULE_ABI) {
        vlog_info("grpc module not loaded");
        is_loaded = 0;
        return V_STATUS_NOT_SUPPORTED;
    }
    is_loaded = 1;
    return V_STATUS_SUCCESS;
#endif
}

/**
 * @brief Forget the gRPC operations. The module stays mapped.
 */
void vti_grpc_unload(void)
{
    memset(&loaded, 0, sizeof(loaded));
    is_loaded = 0;
}

/**
 * @brief Operations for gRPC on TCP, or NULL when the module is not loaded.
 *
 * @return Operations pointer, or NULL.
 */
const vti_ops_t *vti_grpc_tcp_ops(void)
{
    if (!is_loaded) {
        return NULL;
    }
    return loaded.tcp_ops;
}

/**
 * @brief Operations for gRPC on a Unix socket, or NULL when the module is not loaded.
 *
 * @return Operations pointer, or NULL.
 */
const vti_ops_t *vti_grpc_uds_ops(void)
{
    if (!is_loaded) {
        return NULL;
    }
    return loaded.uds_ops;
}

/**
 * @brief Bound address of a gRPC listen descriptor.
 *
 * @param[in] desc Listen descriptor
 * @return Bound string, or NULL.
 */
const char *vti_grpc_bound(vti_desc_t *desc)
{
    if (!is_loaded || loaded.bound == NULL) {
        return NULL;
    }
    return loaded.bound(desc);
}

/**
 * @brief Copy the peer of the last gRPC call on @p desc.
 *
 * @param[in]  desc Listen descriptor
 * @param[out] buf  Destination
 * @param[in]  cap  Size of @p buf
 * @return The module status, or V_STATUS_NOT_SUPPORTED when the module is absent.
 */
v_status_t vti_grpc_last_peer(vti_desc_t *desc, char *buf, size_t cap)
{
    if (!is_loaded || loaded.last_peer == NULL) {
        return V_STATUS_NOT_SUPPORTED;
    }
    return loaded.last_peer(desc, buf, cap);
}
