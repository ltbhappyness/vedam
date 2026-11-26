/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "vti/vti.h"

#include "core/node.h"
#include "platform/platform.h"
#include "util/log.h"
#include "util/trace.h"

/**
 * @brief Allocate an empty descriptor for one carrier kind on @p link.
 *
 * @param[in] link         VTI_LINK_LOCAL, VTI_LINK_IPC, or VTI_LINK_REMOTE.
 * @param[in] carrier_kind Kind to open.
 * @return A new descriptor, or NULL when the node, the link, or the kind is absent.
 */
vti_desc_t *vti_open(int link, vti_carrier_kind_t carrier_kind)
{
    const vti_ops_t *ops;
    vti_desc_t *desc;
    vedam_t *node;

    vtrace_enter();
    node = vedam_node();
    if (node == NULL || (unsigned)link >= VTI_LINK_COUNT ||
        (unsigned)carrier_kind >= VTI_CARRIER_KIND_COUNT) {
        vlog_error("open arguments");
        vtrace_exit();
        return NULL;
    }
    ops = vti_link_kind_ops(&node->link[link], carrier_kind);
    if (ops == NULL) {
        vlog_error("open ops missing");
        vtrace_exit();
        return NULL;
    }
    desc = vplatform_calloc(1, sizeof(*desc));
    if (desc == NULL) {
        vlog_error("open alloc");
        vtrace_exit();
        return NULL;
    }
    desc->ops = ops;
    desc->link = link;
    desc->kind = carrier_kind;
    vtrace_exit();
    return desc;
}

/**
 * @brief Close @p desc and free it.
 *
 * @param[in] desc Transport descriptor.
 */
void vti_close(vti_desc_t *desc)
{
    vedam_t *node;

    if (desc == NULL) {
        return;
    }
    node = vedam_node();
    if (node != NULL && (unsigned)desc->link < VTI_LINK_COUNT) {
        vti_link_clear_conn(&node->link[desc->link], desc);
    }
    if (desc->ops != NULL && desc->ops->close != NULL) {
        (void)desc->ops->close(desc);
    }
    vplatform_free(desc);
}

/**
 * @brief Bind @p desc and wait for callers.
 *
 * @param[in] desc    Transport descriptor.
 * @param[in] address Listen address for this link.
 * @return The transport listen status.
 */
v_status_t vti_listen(vti_desc_t *desc, const char *address)
{
    if (desc == NULL || desc->ops == NULL || desc->ops->listen == NULL) {
        vlog_error("listen arguments");
        return V_STATUS_INVALID_PARAMETER;
    }
    return desc->ops->listen(desc, address);
}

/**
 * @brief Close a descriptor that has no table slot and free it.
 *
 * @param[in,out] client Accepted descriptor. Cleared on return.
 */
static void accept_drop(vti_desc_t **client)
{
    if (client == NULL || *client == NULL) {
        return;
    }
    if ((*client)->ops != NULL && (*client)->ops->close != NULL) {
        (void)(*client)->ops->close(*client);
    }
    vplatform_free(*client);
    *client = NULL;
}

/**
 * @brief Accept one caller on a listen descriptor.
 *
 * @param[in]  desc   Listen descriptor.
 * @param[out] client Receives the accepted descriptor.
 * @return The transport accept status.
 */
v_status_t vti_accept(vti_desc_t *desc, vti_desc_t **client)
{
    vedam_t *node;
    v_status_t st;

    vtrace_enter();
    if (desc == NULL || desc->ops == NULL || desc->ops->accept == NULL || client == NULL) {
        vlog_error("accept arguments");
        vtrace_exit();
        return V_STATUS_INVALID_PARAMETER;
    }
    st = desc->ops->accept(desc, client);
    if (st != V_STATUS_SUCCESS) {
        vlog_error("accept failed %d", (int)st);
        vtrace_exit();
        return st;
    }
    if (*client == NULL) {
        vtrace_exit();
        return V_STATUS_SUCCESS;
    }
    if ((*client)->ops == NULL) {
        (*client)->ops = desc->ops;
    }
    (*client)->link = desc->link;
    (*client)->kind = desc->kind;
    node = vedam_node();
    if (node == NULL || (unsigned)desc->link >= VTI_LINK_COUNT) {
        vlog_error("accept node");
        accept_drop(client);
        vtrace_exit();
        return V_STATUS_UNINITIALIZED;
    }
    st = vti_link_add_conn(&node->link[desc->link], *client, 0);
    if (st != V_STATUS_SUCCESS) {
        vlog_error("accept append %d", (int)st);
        accept_drop(client);
    }
    vtrace_exit();
    return st;
}

/**
 * @brief Dial @p address on @p desc.
 *
 * @param[in] desc    Transport descriptor.
 * @param[in] address Peer address.
 * @return The transport connect status.
 */
v_status_t vti_connect(vti_desc_t *desc, const char *address)
{
    vedam_t *node;
    v_status_t st;

    vtrace_enter();
    if (desc == NULL || desc->ops == NULL || desc->ops->connect == NULL) {
        vlog_error("connect arguments");
        vtrace_exit();
        return V_STATUS_INVALID_PARAMETER;
    }
    st = desc->ops->connect(desc, address);
    if (st != V_STATUS_SUCCESS) {
        vlog_error("connect failed %d", (int)st);
        vtrace_exit();
        return st;
    }
    node = vedam_node();
    if (node == NULL || (unsigned)desc->link >= VTI_LINK_COUNT) {
        vlog_error("connect node");
        if (desc->ops->close != NULL) {
            (void)desc->ops->close(desc);
        }
        vtrace_exit();
        return V_STATUS_UNINITIALIZED;
    }
    st = vti_link_add_conn(&node->link[desc->link], desc, 0);
    if (st != V_STATUS_SUCCESS) {
        vlog_error("connect append %d", (int)st);
        if (desc->ops->close != NULL) {
            (void)desc->ops->close(desc);
        }
    }
    vtrace_exit();
    return st;
}

/**
 * @brief Run one verb on @p desc using a single call/reply message.
 *
 * A non-local descriptor is refused while a Wait-Die attempt is held.
 * The send runs after that attempt releases its locks.
 *
 * @param[in]     desc Transport descriptor.
 * @param[in,out] msg  Call and reply message.
 * @return The transport or dispatch status.
 */
v_status_t vti_call(vti_desc_t *desc, vii_msg_t *msg)
{
    return vedam_node_call(desc, msg);
}
