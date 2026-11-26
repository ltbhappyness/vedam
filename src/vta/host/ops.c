/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "vti/host.h"

#include "core/node.h"
#include "platform/platform.h"
#include "util/log.h"
#include "util/trace.h"
#include "vti/class_uuid.h"
#include "vti/codec.h"

#include <stdatomic.h>

struct host_ctx {
    vti_host_send_fn send;
    vti_host_recv_fn recv;
    void *user;
    uint8_t *buf;
    vti_codec_ws_t *ws;
    _Atomic vuint32_t busy;
};

/**
 * @brief Free a host context and the buffer opened with it.
 *
 * @param[in,out] desc Transport descriptor
 * @return V_STATUS_SUCCESS.
 */
static v_status_t host_close(vti_desc_t *desc)
{
    struct host_ctx *ctx;

    if (desc == NULL || desc->ctx == NULL) {
        return V_STATUS_SUCCESS;
    }
    ctx = (struct host_ctx *)desc->ctx;
    vti_codec_ws_destroy(ctx->ws);
    vplatform_free(ctx->buf);
    vplatform_free(ctx);
    desc->ctx = NULL;
    return V_STATUS_SUCCESS;
}

/**
 * @brief HOST does not listen inside the node.
 *
 * @param[in] desc    Transport descriptor
 * @param[in] address Unused
 * @return V_STATUS_NOT_IMPLEMENTED.
 */
static v_status_t host_listen(vti_desc_t *desc, const char *address)
{
    (void)desc;
    (void)address;
    return V_STATUS_NOT_IMPLEMENTED;
}

/**
 * @brief HOST has no accept thread.
 *
 * @param[in]  desc   Transport descriptor
 * @param[out] client Unused
 * @return V_STATUS_NOT_IMPLEMENTED.
 */
static v_status_t host_accept(vti_desc_t *desc, vti_desc_t **client)
{
    (void)desc;
    (void)client;
    return V_STATUS_NOT_IMPLEMENTED;
}

/**
 * @brief Copy the bound host functions and allocate the frame buffer.
 *
 * @param[in,out] desc    Transport descriptor
 * @param[in]     address Unused
 * @return V_STATUS_SUCCESS, or a failure status.
 */
static v_status_t host_connect(vti_desc_t *desc, const char *address)
{
    struct host_ctx *ctx;
    struct host_ctx *reg;
    vedam_t *node;
    vti_desc_t *rx;

    vtrace_enter();
    (void)address;
    if (desc == NULL) {
        vlog_error("host connect arguments");
        vtrace_exit();
        return V_STATUS_INVALID_PARAMETER;
    }
    if (desc->ctx != NULL) {
        vtrace_exit();
        return V_STATUS_SUCCESS;
    }
    node = vedam_node();
    if (node == NULL) {
        vlog_error("host connect node");
        vtrace_exit();
        return V_STATUS_UNINITIALIZED;
    }
    rx = vti_link_kind_rx(&node->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_HOST);
    if (rx == NULL || rx->ctx == NULL) {
        vlog_error("host connect carrier");
        vtrace_exit();
        return V_STATUS_FAILURE;
    }

    reg = (struct host_ctx *)rx->ctx;
    ctx = vplatform_calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        vlog_error("host connect alloc");
        vtrace_exit();
        return V_STATUS_NO_MEMORY;
    }
    ctx->buf = vplatform_calloc(1, VTI_CODEC_BUF_SIZE);
    ctx->ws = vti_codec_ws_create();
    if (ctx->buf == NULL || ctx->ws == NULL) {
        vti_codec_ws_destroy(ctx->ws);
        vplatform_free(ctx->buf);
        vplatform_free(ctx);
        vlog_error("host connect buffer");
        vtrace_exit();
        return V_STATUS_NO_MEMORY;
    }
    ctx->send = reg->send;
    ctx->recv = reg->recv;
    ctx->user = reg->user;
    desc->ctx = ctx;
    vtrace_exit();
    return V_STATUS_SUCCESS;
}

/**
 * @brief Encode one call, hand the frame to the host, and decode the reply frame.
 *
 * @param[in]     desc Connected descriptor
 * @param[in,out] msg  Call and reply message
 * @return The peer status, or a local failure.
 */
static v_status_t host_call(vti_desc_t *desc, vii_msg_t *msg)
{
    struct host_ctx *ctx;
    const uint8_t *uuid;
    size_t body;
    size_t framed;
    vuint32_t got;
    vuint32_t len;
    vuint32_t zero;
    v_status_t st;
    v_status_t overall;
    int held;

    if (desc == NULL || desc->ctx == NULL || msg == NULL || msg->msg == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    ctx = (struct host_ctx *)desc->ctx;
    if (ctx->send == NULL || ctx->recv == NULL || ctx->buf == NULL || ctx->ws == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    zero = 0;
    if (!atomic_compare_exchange_strong_explicit(&ctx->busy, &zero, 1u, memory_order_acq_rel,
                                                 memory_order_acquire)) {
        return V_STATUS_TRY_AGAIN;
    }
    held = 1;
    uuid = vti_class_uuid_bytes(msg->class_id);
    if (uuid == NULL) {
        st = V_STATUS_NOT_IMPLEMENTED;
        goto out;
    }
    st = vti_codec_encode(
        msg, V_STATUS_SUCCESS, 0, ctx->buf + VTI_CODEC_RECORD_PREFIX + VTI_CODEC_GRPC_HDR,
        VTI_CODEC_BUF_SIZE - VTI_CODEC_RECORD_PREFIX - VTI_CODEC_GRPC_HDR, &body, ctx->ws);
    if (st != V_STATUS_SUCCESS) {
        goto out;
    }
    vplatform_memcpy(ctx->buf, uuid, VTI_CODEC_UUID_LEN);
    ctx->buf[VTI_CODEC_UUID_LEN] = (uint8_t)msg->verb;
    st = vti_codec_grpc_frame(ctx->buf + VTI_CODEC_RECORD_PREFIX,
                              VTI_CODEC_BUF_SIZE - VTI_CODEC_RECORD_PREFIX, body, &framed);
    if (st != V_STATUS_SUCCESS) {
        goto out;
    }
    st = ctx->send(ctx->buf, (vuint32_t)(VTI_CODEC_RECORD_PREFIX + framed), ctx->user);
    if (st != V_STATUS_SUCCESS) {
        goto out;
    }

    got = 0;
    st = ctx->recv(ctx->buf, VTI_CODEC_BUF_SIZE, &got, ctx->user);
    if (st != V_STATUS_SUCCESS) {
        goto out;
    }
    if (got < (vuint32_t)(VTI_CODEC_RECORD_PREFIX + VTI_CODEC_GRPC_HDR) ||
        ctx->buf[VTI_CODEC_RECORD_PREFIX] != 0) {
        st = V_STATUS_INVALID_PARAMETER;
        goto out;
    }
    len = ((vuint32_t)ctx->buf[VTI_CODEC_RECORD_PREFIX + 1] << 24) |
          ((vuint32_t)ctx->buf[VTI_CODEC_RECORD_PREFIX + 2] << 16) |
          ((vuint32_t)ctx->buf[VTI_CODEC_RECORD_PREFIX + 3] << 8) |
          (vuint32_t)ctx->buf[VTI_CODEC_RECORD_PREFIX + 4];
    if ((vuint32_t)VTI_CODEC_RECORD_PREFIX + VTI_CODEC_GRPC_HDR + len != got) {
        st = V_STATUS_BUFFER_OVERFLOW;
        goto out;
    }
    st = vti_codec_decode(ctx->buf + VTI_CODEC_RECORD_PREFIX + VTI_CODEC_GRPC_HDR, len, msg,
                          &overall, ctx->ws, NULL);
    if (st != V_STATUS_SUCCESS) {
        goto out;
    }
    st = overall;

out:
    if (held) {
        atomic_store_explicit(&ctx->busy, 0u, memory_order_release);
    }
    return st;
}

static const vti_ops_t vti_host_ops = {
    .close = host_close,
    .listen = host_listen,
    .accept = host_accept,
    .connect = host_connect,
    .call = host_call,
};

/**
 * @brief Store @p send and @p recv on the next free remote HOST carrier.
 *
 * @param[in] send Function that copies one frame out. Not NULL.
 * @param[in] recv Function that copies one frame in. Not NULL.
 * @param[in] user Pointer passed back to @p send and @p recv
 * @return V_STATUS_SUCCESS, V_STATUS_UNINITIALIZED, V_STATUS_INVALID_PARAMETER,
 *         V_STATUS_ITEM_ALREADY_EXISTS, or V_STATUS_NO_MEMORY.
 */
v_status_t vti_host_bind(vti_host_send_fn send, vti_host_recv_fn recv, void *user)
{
    struct vti_link *link;
    struct host_ctx *ctx;
    vti_desc_t *desc;
    vedam_t *node;
    vint32_t slot;
    v_status_t st;

    vtrace_enter();
    if (send == NULL || recv == NULL) {
        vlog_error("host bind arguments");
        vtrace_exit();
        return V_STATUS_INVALID_PARAMETER;
    }
    node = vedam_node();
    if (node == NULL) {
        vlog_error("host bind node");
        vtrace_exit();
        return V_STATUS_UNINITIALIZED;
    }
    link = &node->link[VTI_LINK_REMOTE];
    if (vti_link_find(link, VTI_CARRIER_KIND_HOST) >= 0) {
        vlog_error("host bind exists");
        vtrace_exit();
        return V_STATUS_ITEM_ALREADY_EXISTS;
    }

    ctx = vplatform_calloc(1, sizeof(*ctx));
    desc = vplatform_calloc(1, sizeof(*desc));
    if (ctx == NULL || desc == NULL) {
        vplatform_free(ctx);
        vplatform_free(desc);
        vlog_error("host bind alloc");
        vtrace_exit();
        return V_STATUS_NO_MEMORY;
    }
    ctx->send = send;
    ctx->recv = recv;
    ctx->user = user;
    desc->ops = &vti_host_ops;
    desc->ctx = ctx;
    desc->link = VTI_LINK_REMOTE;
    desc->kind = VTI_CARRIER_KIND_HOST;

    st = vti_link_add(link, VTI_CARRIER_KIND_HOST, &vti_host_ops);
    if (st != V_STATUS_SUCCESS) {
        vplatform_free(desc);
        vplatform_free(ctx);
        vlog_error("host bind add %d", (int)st);
        vtrace_exit();
        return st;
    }
    slot = vti_link_find(link, VTI_CARRIER_KIND_HOST);
    vti_link_set_rx(link, (vuint32_t)slot, desc);
    vtrace_exit();
    return V_STATUS_SUCCESS;
}
