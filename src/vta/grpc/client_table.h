/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 *
 * THIS IS GENERATED CODE AND DO NOT EDIT
 */
#ifndef VTA_GRPC_CLIENT_TABLE_H
#define VTA_GRPC_CLIENT_TABLE_H

#include <grpcpp/grpcpp.h>

#include <memory>

#include "api/vti/vedam/contract/v1/contract.grpc.pb.h"
#include "api/vti/vedam/identity/v1/identity.grpc.pb.h"
#include "api/vti/vedam/plugin/v1/plugin.grpc.pb.h"
#include "api/vti/vedam/security/v1/security.grpc.pb.h"
#include "api/vti/vedam/storage/v1/storage.grpc.pb.h"
#include "api/vti/vedam/system/v1/system.grpc.pb.h"
#include "api/vti/vedam/v1/types.pb.h"
#include "vii/types.h"

/**
 * @brief One stub per service, filled when the client connects.
 */
struct GrpcClientStubs {
    std::unique_ptr<vedam::contract::v1::ContractService::Stub> contract;
    std::unique_ptr<vedam::identity::v1::IdentityService::Stub> identity;
    std::unique_ptr<vedam::plugin::v1::PluginService::Stub> plugin;
    std::unique_ptr<vedam::security::v1::SecurityService::Stub> security;
    std::unique_ptr<vedam::storage::v1::StorageService::Stub> storage;
    std::unique_ptr<vedam::system::v1::SystemService::Stub> system;
};

/**
 * @brief Build one stub for each service on @p channel.
 *
 * @param[out] stubs   Stubs to fill.
 * @param[in]  channel Connected channel.
 */
void grpc_client_fill_stubs(GrpcClientStubs *stubs, const std::shared_ptr<grpc::Channel> &channel);

/**
 * @brief Drop every stub.
 *
 * @param[in,out] stubs Stubs filled by grpc_client_fill_stubs, or NULL.
 */
void grpc_client_clear_stubs(GrpcClientStubs *stubs);

/**
 * @brief Call the stub method for @p class_id and @p verb.
 *
 * @param[in]     stubs    Stubs for this client.
 * @param[in]     class_id Class id.
 * @param[in]     verb     Verb id.
 * @param[in]     ctx      Call context.
 * @param[in]     req      Request message.
 * @param[out]    resp     Reply message.
 * @return The stub status, or UNIMPLEMENTED when that slot is empty.
 */
grpc::Status grpc_client_dispatch(GrpcClientStubs *stubs, v_class_id_t class_id, v_verb_t verb,
                                  grpc::ClientContext *ctx, const vedam::v1::Message &req,
                                  vedam::v1::Message *resp);

#endif /* VTA_GRPC_CLIENT_TABLE_H */
