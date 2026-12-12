/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "services.h"

#include <cstring>

namespace
{

/**
 * @brief Map a serve failure onto a gRPC status.
 *
 * @param[in] st Serve status
 * @return The gRPC status for @p st.
 */
grpc::Status grpc_from_serve(v_status_t st)
{
    if (st == V_STATUS_NOT_IMPLEMENTED) {
        return grpc::Status(grpc::StatusCode::UNIMPLEMENTED, "unimplemented");
    }
    if (st == V_STATUS_INVALID_PARAMETER) {
        return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "invalid_argument");
    }
    if (st == V_STATUS_TRY_AGAIN) {
        return grpc::Status(grpc::StatusCode::RESOURCE_EXHAUSTED, "resource_exhausted");
    }
    return grpc::Status(grpc::StatusCode::INTERNAL, "internal");
}

/**
 * @brief Claim one idle slot.
 *
 * @param[in,out] ln Listener
 * @return Slot index, or -1 when every slot is busy.
 */
int claim_slot(GrpcListen *ln)
{
    uint32_t i;

    for (i = 0; i < ln->slot_n; i++) {
        int idle = 0;

        if (ln->slot[i].busy.compare_exchange_strong(idle, 1)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

} // namespace

/**
 * @brief Serve one unary RPC through the shared path.
 *
 * @param[in,out] ln   Listener and its slots
 * @param[in]     ctx  Call context. method() is the full path.
 * @param[in]     req  Request already parsed by the library
 * @param[out]    resp Reply filled on success
 * @return gRPC status. OK when a reply Message was written.
 */
grpc::Status grpc_unary(GrpcListen *ln, grpc::ServerContext *ctx, const char *path,
                        const vedam::v1::Message *req, vedam::v1::Message *resp)
{
    GrpcSlot *slot;
    v_status_t overall = V_STATUS_FAILURE;
    v_status_t st;
    int index;

    if (ln == nullptr || ctx == nullptr || path == nullptr || req == nullptr || resp == nullptr ||
        vti_grpc_imp == nullptr) {
        return grpc::Status(grpc::StatusCode::INTERNAL, "internal");
    }
    index = claim_slot(ln);
    if (index < 0) {
        return grpc::Status(grpc::StatusCode::RESOURCE_EXHAUSTED, "busy");
    }
    slot = &ln->slot[index];
    {
        std::lock_guard<std::mutex> lock(ln->peer_mu);
        std::snprintf(ln->peer, sizeof(ln->peer), "%s", ctx->peer().c_str());
    }
    st = vti_codec_serve_message(path, req, resp, &overall, &slot->mem);
    if (st != V_STATUS_SUCCESS) {
        slot->busy.store(0);
        return grpc_from_serve(st);
    }
    (void)overall;
    slot->busy.store(0);
    return grpc::Status::OK;
}
