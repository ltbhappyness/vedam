/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "core/node.h"

#include "api/vi/vedam.h"
#include "lock/store.h"
#include "platform/platform.h"
#include "util/log.h"
#include "util/trace.h"
#include "vii/class/system.h"
#include "vii/dispatch.h"
#include "vii/meta.h"
#include "vti/class_uuid.h"
#include "vti/inproc.h"
#include "vti/vti.h"
#if !VEDAM_NODE_PROFILE_E
#include "vti/uds.h"
#if VEDAM_ENABLE_GRPC
#include "vti/grpc.h"
#endif
#endif

#if !VEDAM_NODE_PROFILE_E && VEDAM_ENABLE_GRPC
#include <stdio.h>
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
static v_status_t boot_slot(vedam_t *node, int link, vuint32_t slot, const char *address)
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
 * @brief Allocate the node and start receive paths, then run internal create.
 *
 * Profile E adds the direct carrier only. HOST is added when the host binds.
 * Any other profile adds UDS, and adds the present gRPC carrier at H2 when
 * that flag is set. Connect stays unregistered.
 *
 * @return V_STATUS_SUCCESS, or a failure status when setup cannot finish.
 */
v_status_t vedam_init(void)
{
    vedam_t *node;
    v_status_t rc;
#if !VEDAM_NODE_PROFILE_E && VEDAM_ENABLE_GRPC
    vuint32_t grpc_slot;
#endif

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

    node->classes = vii_classes;
    g_vedam_node = node;
    vtrace_enter();
    rc = vti_link_reset(&node->link[VTI_LINK_LOCAL]);
    if (rc != V_STATUS_SUCCESS) {
        goto out_clear;
    }
    rc = vti_link_reset(&node->link[VTI_LINK_IPC]);
    if (rc != V_STATUS_SUCCESS) {
        goto out_clear;
    }
    rc = vti_link_reset(&node->link[VTI_LINK_REMOTE]);
    if (rc != V_STATUS_SUCCESS) {
        goto out_clear;
    }

    rc = vti_link_add(&node->link[VTI_LINK_LOCAL], VTI_CARRIER_KIND_DIRECT, &vti_inproc_ops);
    if (rc != V_STATUS_SUCCESS) {
        goto out_clear;
    }
#if !VEDAM_NODE_PROFILE_E
    rc = vti_link_add(&node->link[VTI_LINK_IPC], VTI_CARRIER_KIND_UDS, &vti_uds_ops);
    if (rc != V_STATUS_SUCCESS) {
        goto out_clear;
    }
#if VEDAM_ENABLE_GRPC
    grpc_slot = node->link[VTI_LINK_REMOTE].count;
    rc = vti_link_add(&node->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_H2, &vti_grpc_ops);
    if (rc != V_STATUS_SUCCESS) {
        goto out_clear;
    }
#endif
#endif

    rc = vedam_lockdb_open(node);
    if (rc != V_STATUS_SUCCESS) {
        goto out_clear;
    }
    rc = vti_class_uuid_map_init();
    if (rc != V_STATUS_SUCCESS) {
        goto out_close_locks;
    }

    rc = boot_slot(node, VTI_LINK_LOCAL, 0, NULL);
    if (rc != V_STATUS_SUCCESS) {
        goto out_close_rx;
    }
#if !VEDAM_NODE_PROFILE_E
    rc = boot_slot(node, VTI_LINK_IPC, 0, NULL);
    if (rc != V_STATUS_SUCCESS) {
        goto out_close_rx;
    }
#if VEDAM_ENABLE_GRPC
    {
        int n;
        char remote_fallback[64];

        n = snprintf(remote_fallback, sizeof(remote_fallback), "127.0.0.1:0");
        if (n < 0 || (size_t)n >= sizeof(remote_fallback)) {
            rc = V_STATUS_FAILURE;
            goto out_close_rx;
        }
        rc = boot_slot(node, VTI_LINK_REMOTE, grpc_slot, remote_fallback);
        if (rc != V_STATUS_SUCCESS) {
            goto out_close_rx;
        }
    }
#endif
#endif

    vlog_info("ipc=%u remote=%u",
              node->link[VTI_LINK_IPC].count > 0 ? node->link[VTI_LINK_IPC].carrier[0]->opened : 0,
              node->link[VTI_LINK_REMOTE].count > 0 ? node->link[VTI_LINK_REMOTE].carrier[0]->opened
                                                    : 0);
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
        rc = vii_dispatch(&call);
    }
    if (rc != V_STATUS_SUCCESS) {
        goto out_close_rx;
    }
    vtrace_exit();
    return V_STATUS_SUCCESS;

out_close_rx:
    close_links(node);
    vti_class_uuid_map_fini();
out_close_locks:
    vedam_lockdb_close(node);
out_clear:
    vtrace_exit();
    g_vedam_node = NULL;
    free_links(node);
    close_logs(node);
    vplatform_free(node);
    return rc;
}

/**
 * @brief Delete the system object, stop receive paths, and free the node.
 */
v_status_t vedam_deinit(void)
{
    vedam_t *node;

    if (g_vedam_node == NULL) {
        return V_STATUS_UNINITIALIZED;
    }
    vtrace_enter();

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
        (void)vii_dispatch(&call);
    }
    node = g_vedam_node;
    close_links(node);
    free_links(node);
    vti_class_uuid_map_fini();
    vedam_lockdb_close(node);
    vtrace_exit();
    g_vedam_node = NULL;
    close_logs(node);
    vplatform_free(node);
    return V_STATUS_SUCCESS;
}
