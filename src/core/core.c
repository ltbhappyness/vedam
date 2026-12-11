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
#if VEDAM_ENABLE_GRPC
#include "vti/grpc.h"
#endif
#endif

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

    st = vlog_open(VLOG_WARNING, &node->log);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }

    st = vlog_open(VLOG_INFO, &node->trace);
    if (st != V_STATUS_SUCCESS) {
        vlog_close(node->log);
        node->log = NULL;
        return st;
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
 * @brief Reset the three links and add the carriers this profile builds.
 *
 * Profile E adds the direct carrier only. Any other profile also adds the
 * unix-domain carrier, and adds the gRPC carrier when that flag is set.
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
#if VEDAM_ENABLE_GRPC
    rc = vti_link_add(&node->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_H2, &vti_grpc_ops);
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
#endif /* VEDAM_ENABLE_GRPC */
#endif /* !VEDAM_NODE_PROFILE_E */
    return V_STATUS_SUCCESS;
}

/**
 * @brief Listen on the carriers open_links added.
 *
 * The gRPC carrier is the first remote slot and binds 127.0.0.1:0.
 *
 * @param[in,out] node Process node
 * @return V_STATUS_SUCCESS, or the first listen failure.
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
#if VEDAM_ENABLE_GRPC
    rc = boot_link_slot(node, VTI_LINK_REMOTE, 0, "127.0.0.1:0");
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
#endif /* VEDAM_ENABLE_GRPC */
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
 * @return V_STATUS_SUCCESS, or a failure status when setup cannot finish.
 */
v_status_t vedam_init(void)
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
        goto out_classes;
    }
    rc = boot_links(node);
    if (rc != V_STATUS_SUCCESS) {
        goto out_links;
    }
    vlog_info("ipc=%u remote=%u",
              node->link[VTI_LINK_IPC].count > 0 ? node->link[VTI_LINK_IPC].carrier[0]->opened : 0,
              node->link[VTI_LINK_REMOTE].count > 0 ? node->link[VTI_LINK_REMOTE].carrier[0]->opened
                                                    : 0);
    rc = start();
    if (rc != V_STATUS_SUCCESS) {
        goto out_links;
    }
    vtrace_exit();
    return V_STATUS_SUCCESS;

out_links:
    close_links(node);
out_classes:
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
