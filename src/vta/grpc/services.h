/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VTA_GRPC_SERVICES_H
#define VTA_GRPC_SERVICES_H

#include "client_table.h"
#include "services_table.h"

#include "vti/codec.h"
#include "vti/vti.h"

#include <grpcpp/grpcpp.h>

#include <atomic>
#include <memory>
#include <mutex>

struct GrpcSlot {
    std::atomic<int> busy{0};
    struct vti_codec_mem mem;
    uint8_t in[VTI_CODEC_BUF_SIZE];
    uint8_t out[VTI_CODEC_BUF_SIZE];
};

struct GrpcListen {
    explicit GrpcListen(uint32_t n)
        : services(this), slot(std::make_unique<GrpcSlot[]>(n)), slot_n(n), bound{}, uds_path{},
          peer{}
    {
    }
    GrpcServices services;
    std::unique_ptr<GrpcSlot[]> slot;
    uint32_t slot_n;
    std::unique_ptr<grpc::Server> server;
    char bound[128];
    char uds_path[108];
    std::mutex peer_mu;
    char peer[64];
};

struct GrpcClient {
    /* gRPC hands a channel out only as a shared_ptr. */
    std::shared_ptr<grpc::Channel> channel;
    GrpcClientStubs stubs;
    std::atomic<int> busy{0};
};

struct GrpcCtx {
    std::unique_ptr<GrpcListen> ln;
    std::unique_ptr<GrpcClient> cl;
};

grpc::Status grpc_unary(GrpcListen *ln, grpc::ServerContext *ctx, const char *path,
                        const vedam::v1::Message *req, vedam::v1::Message *resp);

extern "C" v_status_t grpc_client_connect(vti_desc_t *desc, const char *address);
extern "C" v_status_t grpc_client_call(vti_desc_t *desc, vii_msg_t *msg);

#endif /* VTA_GRPC_SERVICES_H */
