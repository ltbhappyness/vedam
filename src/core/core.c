/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "core/node.h"

#include "api/vi/vedam.h"
#include "lock/lock.h"
#include "platform/platform.h"
#include "util/log.h"
#include "util/trace.h"
#include "vii/class.h"
#include "vii/class/system.h"
#include "vii/dispatch.h"
#include "vii/meta.h"
#include "vti/inproc.h"
#include "vti/vti.h"
#if !VEDAM_NODE_PROFILE_E
#include "vti/uds.h"
#if VEDAM_ENABLE_GRPC || VEDAM_ENABLE_GRPC_UDS
#include "vti/grpc.h"
#endif
#if VEDAM_ENABLE_CONNECT || VEDAM_ENABLE_H3
#include "vti/connect.h"
#endif
#endif

#include <stdio.h>

vedam_t *g_vedam_node;

extern char vedam_log_helper_anchor;

/*
 * This address pulls the strong log definitions into the static archive.
 * Without it, the weak bodies remain.
 */
static char *const log_helper_keep __attribute__((used)) = &vedam_log_helper_anchor;

/**
 * @brief Close every listen descriptor stored on the node.
 *
 * @param[in,out] node Process node
 */
static void close_links(vedam_t *node)
{
    int link;
    vuint32_t slot;

    vtrace_enter();
    for (link = 0; link < VTI_LINK_COUNT; link++) {
        for (slot = 0; slot < node->link[link].count; slot++) {
            struct vti_carrier *carrier;
            vti_desc_t *rx;

            carrier = node->link[link].carrier[slot];
            if (carrier == NULL || carrier->rx == NULL) {
                continue;
            }
            rx = carrier->rx;
            carrier->rx = NULL;
            carrier->opened = 0;
            vti_close(rx);
        }
    }
    for (link = 0; link < VTI_LINK_COUNT; link++) {
        for (slot = 0; slot < node->link[link].count; slot++) {
            struct vti_carrier *carrier;
            vti_desc_t *conn;

            carrier = node->link[link].carrier[slot];
            if (carrier == NULL || carrier->own_conn == 0 || carrier->conn == NULL) {
                continue;
            }
            conn = carrier->conn;
            vti_close(conn);
        }
    }
    vtrace_exit();
}

/**
 * @brief Free carrier tables after their descriptors are closed.
 *
 * @param[in,out] node Process node.
 */
static void free_links(vedam_t *node)
{
    int link;

    for (link = 0; link < VTI_LINK_COUNT; link++) {
        vti_link_free(&node->link[link]);
    }
}

/**
 * @brief Open the log and the trace. The log default is warning. The trace default is info.
 *
 * @param[in,out] node Process node.
 * @return V_STATUS_SUCCESS, or the open status. A failed trace open closes the log.
 */
static v_status_t open_logs(vedam_t *node)
{
    v_status_t st;

    node->log = NULL;
    node->trace = NULL;
    if (node->init_params.log.enabled != 0) {
        st = vlog_open(node->init_params.log.level, &node->log);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
    }
    if (node->init_params.trace.enabled != 0) {
        st = vlog_open(VLOG_INFO, &node->trace);
        if (st != V_STATUS_SUCCESS) {
            vlog_close(node->log);
            node->log = NULL;
            return st;
        }
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Stop both queues. The trace stops first so its shutdown can still log.
 *
 * @param[in,out] node Process node.
 */
static void close_logs(vedam_t *node)
{
    vlog_close(node->trace);
    node->trace = NULL;
    vlog_close(node->log);
    node->log = NULL;
}

/**
 * @brief Listen on one carrier slot.
 *
 * Two carriers of the same kind can share a link. The slot selects which one.
 *
 * @param[in,out] node    Process node.
 * @param[in]     link    Link index.
 * @param[in]     slot    Carrier index on that link.
 * @param[in]     address Listen address, or NULL when the carrier names itself.
 * @return V_STATUS_SUCCESS, V_STATUS_NO_MEMORY, or the listen status.
 */
static v_status_t boot_link_slot(vedam_t *node, int link, vuint32_t slot, const char *address)
{
    struct vti_carrier *carrier;
    vti_desc_t *desc;
    v_status_t st;

    vtrace_enter();
    if (slot >= node->link[link].count || node->link[link].carrier[slot] == NULL) {
        vlog_error("boot carrier missing");
        vtrace_exit();
        return V_STATUS_FAILURE;
    }
    carrier = node->link[link].carrier[slot];
    desc = vplatform_calloc(1, sizeof(*desc));
    if (desc == NULL) {
        vlog_error("boot open");
        vtrace_exit();
        return V_STATUS_NO_MEMORY;
    }
    desc->ops = carrier->ops;
    desc->link = link;
    desc->kind = carrier->carrier_kind;

    st = vti_listen(desc, address);
    if (st != V_STATUS_SUCCESS) {
        vlog_error("receiver listen failed %d", (int)st);
        vti_close(desc);
        vtrace_exit();
        return st;
    }
    vti_link_set_rx(&node->link[link], slot, desc);
    vtrace_exit();
    return V_STATUS_SUCCESS;
}

/**
 * @brief Open the lock group, the name maps, and every class index.
 *
 * Built-in classes are registered before any call can arrive. On failure
 * the steps that finished are closed.
 *
 * @param[in,out] node Process node
 * @return V_STATUS_SUCCESS, or the first open failure.
 */
static v_status_t open_classes(vedam_t *node)
{
    v_status_t rc;

    rc = vlock_group_open(&node->lock_group);
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
    rc = vii_maps_open(node);
    if (rc != V_STATUS_SUCCESS) {
        goto out_locks;
    }
    rc = vii_class_register_builtins(node);
    if (rc != V_STATUS_SUCCESS) {
        goto out_maps;
    }
    rc = vii_class_init_all(node);
    if (rc != V_STATUS_SUCCESS) {
        goto out_maps;
    }
    return V_STATUS_SUCCESS;

out_maps:
    vii_class_deinit_all(node);
    vii_maps_close(node);
out_locks:
    vlock_group_close(node->lock_group);
    node->lock_group = NULL;
    vii_classes_free(node);
    return rc;
}

/**
 * @brief Close every class index, the name maps, and the lock group.
 *
 * @param[in,out] node Process node
 */
static void close_classes(vedam_t *node)
{
    vii_class_deinit_all(node);
    vii_maps_close(node);
    vlock_group_close(node->lock_group);
    node->lock_group = NULL;
    vii_classes_free(node);
}

/**
 * @brief Listen on one optional carrier. A failure leaves that slot closed.
 *
 * @param[in,out] node    Process node
 * @param[in]     link    Link index
 * @param[in]     kind    Carrier kind
 * @param[in]     address Listen address, or NULL when the carrier names itself
 * @return V_STATUS_SUCCESS. The slot keeps opened at 0 when listen fails.
 */
static v_status_t boot_optional(vedam_t *node, int link, vti_carrier_kind_t kind,
                                const char *address)
{
    vint32_t slot;
    v_status_t st;

    slot = vti_link_find(&node->link[link], kind);
    if (slot < 0) {
        return V_STATUS_SUCCESS;
    }
    st = boot_link_slot(node, link, (vuint32_t)slot, address);
    if (st != V_STATUS_SUCCESS) {
        vlog_info("carrier %d on link %d not opened: %d", (int)kind, link, (int)st);
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Reset the three links and add the carriers this profile builds.
 *
 * Profile E adds the direct carrier only. Any other profile also adds the
 * record socket, and the optional gRPC, Connect, and HTTP/3 carriers when
 * those flags are set.
 *
 * @param[in,out] node Process node
 * @return V_STATUS_SUCCESS, or the first reset or add failure.
 */
static v_status_t open_links(vedam_t *node)
{
    v_status_t rc;

    rc = vti_link_reset(&node->link[VTI_LINK_LOCAL]);
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
    rc = vti_link_reset(&node->link[VTI_LINK_IPC]);
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
    rc = vti_link_reset(&node->link[VTI_LINK_REMOTE]);
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
    rc = vti_link_add(&node->link[VTI_LINK_LOCAL], VTI_CARRIER_KIND_DIRECT, &vti_inproc_ops);
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
#if !VEDAM_NODE_PROFILE_E
    rc = vti_link_add(&node->link[VTI_LINK_IPC], VTI_CARRIER_KIND_UDS, &vti_uds_ops);
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
#if VEDAM_ENABLE_GRPC_UDS
    rc = vti_link_add(&node->link[VTI_LINK_IPC], VTI_CARRIER_KIND_GRPC_UDS, &vti_grpc_uds_ops);
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
#endif /* VEDAM_ENABLE_GRPC_UDS */
#if VEDAM_ENABLE_GRPC
    rc = vti_link_add(&node->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_H2, &vti_grpc_tcp_ops);
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
#endif /* VEDAM_ENABLE_GRPC */
#if VEDAM_ENABLE_CONNECT
    rc = vti_link_add(&node->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_CONNECT, &vti_connect_ops);
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
#endif /* VEDAM_ENABLE_CONNECT */
#if VEDAM_ENABLE_H3
    rc = vti_link_add(&node->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_H3, &vti_h3_ops);
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
#endif /* VEDAM_ENABLE_H3 */
#endif /* !VEDAM_NODE_PROFILE_E */
    return V_STATUS_SUCCESS;
}

/**
 * @brief Write one info line for each carrier: link, slot, kind, and opened.
 *
 * @param[in] node Process node
 */
static void log_carriers(const vedam_t *node)
{
    struct vti_carrier *carrier;
    int link;
    vuint32_t slot;

    for (link = 0; link < VTI_LINK_COUNT; link++) {
        for (slot = 0; slot < node->link[link].count; slot++) {
            carrier = node->link[link].carrier[slot];
            if (carrier == NULL || carrier->conn != NULL) {
                continue;
            }
            vlog_info("link %d slot %u kind %d opened %u", link, slot, (int)carrier->carrier_kind,
                      (unsigned)carrier->opened);
        }
    }
}

#if !VEDAM_NODE_PROFILE_E
/* Host text, a colon, a port, and the terminating NUL. */
enum { LISTEN_TEXT_CAP = 160 };

/**
 * @brief Write host:port into @p buf.
 *
 * @param[in]  host Host text
 * @param[in]  port Port number
 * @param[out] buf  Destination
 * @param[in]  cap  Size of @p buf
 * @return V_STATUS_SUCCESS, or V_STATUS_FAILURE when @p buf is too small.
 */
static v_status_t format_listen(const char *host, vuint16_t port, char *buf, size_t cap)
{
    int n;

    if (host == NULL || buf == NULL || cap == 0) {
        return V_STATUS_FAILURE;
    }
    n = snprintf(buf, cap, "%s:%u", host, (unsigned)port);
    if (n < 0 || (size_t)n >= cap) {
        return V_STATUS_FAILURE;
    }
    return V_STATUS_SUCCESS;
}
#endif /* !VEDAM_NODE_PROFILE_E */

/**
 * @brief Listen on the carriers open_links added.
 *
 * The record socket is required. gRPC, Connect, and HTTP/3 stay closed when
 * listen fails.
 *
 * @param[in,out] node Process node
 * @return V_STATUS_SUCCESS, or the record-socket listen failure.
 */
static v_status_t boot_links(vedam_t *node)
{
    v_status_t rc;

    rc = boot_link_slot(node, VTI_LINK_LOCAL, 0, NULL);
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
#if !VEDAM_NODE_PROFILE_E
    rc = boot_link_slot(node, VTI_LINK_IPC, 0, NULL);
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
#if VEDAM_ENABLE_GRPC_UDS
    {
        const char *uds = NULL;

        if (node->init_params.listen.grpc.uds[0] != '\0') {
            uds = node->init_params.listen.grpc.uds;
        }
        (void)boot_optional(node, VTI_LINK_IPC, VTI_CARRIER_KIND_GRPC_UDS, uds);
    }
#endif
#if VEDAM_ENABLE_GRPC
    {
        char grpc_listen[LISTEN_TEXT_CAP];

        rc = format_listen(node->init_params.listen.grpc.host, node->init_params.listen.grpc.port,
                           grpc_listen, sizeof(grpc_listen));
        if (rc != V_STATUS_SUCCESS) {
            return rc;
        }
        (void)boot_optional(node, VTI_LINK_REMOTE, VTI_CARRIER_KIND_H2, grpc_listen);
    }
#endif
#if VEDAM_ENABLE_CONNECT
    {
        char connect_listen[LISTEN_TEXT_CAP];

        rc = format_listen(node->init_params.listen.connect.host,
                           node->init_params.listen.connect.port, connect_listen,
                           sizeof(connect_listen));
        if (rc != V_STATUS_SUCCESS) {
            return rc;
        }
        (void)boot_optional(node, VTI_LINK_REMOTE, VTI_CARRIER_KIND_CONNECT, connect_listen);
    }
#endif
#if VEDAM_ENABLE_H3
    {
        char h3_listen[LISTEN_TEXT_CAP];

        rc = format_listen(node->init_params.listen.h3.host, node->init_params.listen.h3.port,
                           h3_listen, sizeof(h3_listen));
        if (rc != V_STATUS_SUCCESS) {
            return rc;
        }
        (void)boot_optional(node, VTI_LINK_REMOTE, VTI_CARRIER_KIND_H3, h3_listen);
    }
#endif
#endif /* !VEDAM_NODE_PROFILE_E */
    return V_STATUS_SUCCESS;
}

/**
 * @brief Create the system object.
 *
 * This creates the system object today. Later startup steps will be added here.
 *
 * @return The dispatch status.
 */
static v_status_t start(void)
{
    vi_msg_t vim;
    vii_msg_t call;

    vplatform_memset(&vim, 0, sizeof(vim));
    vplatform_memset(&call, 0, sizeof(call));
    call.class_id = V_CLASS_SYSTEM;
    call.origin = V_ORIGIN_INTERNAL;
    call.verb = V_VERB_CREATE;
    call.major = VII_SYSTEM_MAJOR;
    call.minor = VII_SYSTEM_MINOR;
    call.msg = &vim;
    return vii_dispatch(&call);
}

/**
 * @brief Delete the system object.
 *
 * This deletes the system object today. Later shutdown steps will be added here.
 *
 * @return The dispatch status.
 */
static v_status_t stop(void)
{
    vi_msg_t vim;
    vii_msg_t call;

    vplatform_memset(&vim, 0, sizeof(vim));
    vplatform_memset(&call, 0, sizeof(call));
    call.class_id = V_CLASS_SYSTEM;
    call.origin = V_ORIGIN_INTERNAL;
    call.verb = V_VERB_DELETE;
    call.major = VII_SYSTEM_MAJOR;
    call.minor = VII_SYSTEM_MINOR;
    call.msg = &vim;
    return vii_dispatch(&call);
}

/**
 * @brief Allocate the node and start receive paths, then run internal create.
 *
 * @param[in] init_yaml Path of the settings file, or NULL for the defaults.
 * @return V_STATUS_SUCCESS, or a failure status when setup cannot finish.
 */
v_status_t vedam_init(const char *init_yaml)
{
    vedam_t *node;
    v_status_t rc;

    if (g_vedam_node != NULL) {
        return V_STATUS_ITEM_ALREADY_EXISTS;
    }
    node = vplatform_calloc(1, sizeof(*node));
    if (node == NULL) {
        return V_STATUS_NO_MEMORY;
    }
    rc = core_load_init_params(init_yaml, &node->init_params);
    if (rc != V_STATUS_SUCCESS) {
        vplatform_free(node);
        return rc;
    }
    rc = open_logs(node);
    if (rc != V_STATUS_SUCCESS) {
        vplatform_free(node);
        return rc;
    }
    g_vedam_node = node;
    vtrace_enter();
    rc = open_classes(node);
    if (rc != V_STATUS_SUCCESS) {
        goto out_node;
    }
    rc = open_links(node);
    if (rc != V_STATUS_SUCCESS) {
        goto out_links;
    }
    rc = boot_links(node);
    if (rc != V_STATUS_SUCCESS) {
        goto out_links;
    }
    log_carriers(node);
    rc = start();
    if (rc != V_STATUS_SUCCESS) {
        goto out_links;
    }
    vtrace_exit();
    return V_STATUS_SUCCESS;

out_links:
    close_links(node);
    close_classes(node);
out_node:
    vtrace_exit();
    g_vedam_node = NULL;
    free_links(node);
    close_logs(node);
    vplatform_free(node);
    return rc;
}

/**
 * @brief Delete the system object, stop receive paths, and free the node.
 *
 * @return V_STATUS_SUCCESS, or V_STATUS_UNINITIALIZED when init has not run.
 */
v_status_t vedam_deinit(void)
{
    vedam_t *node;

    if (g_vedam_node == NULL) {
        return V_STATUS_UNINITIALIZED;
    }
    vtrace_enter();
    (void)stop();
    node = g_vedam_node;
    close_links(node);
    free_links(node);
    close_classes(node);
    vtrace_exit();
    g_vedam_node = NULL;
    close_logs(node);
    vplatform_free(node);
    return V_STATUS_SUCCESS;
}
