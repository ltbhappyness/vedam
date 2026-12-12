/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 *
 * THIS IS GENERATED CODE AND DO NOT EDIT
 */
#include "client_table.h"

namespace
{

using GrpcClientCall = grpc::Status (*)(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                                        const vedam::v1::Message &req, vedam::v1::Message *resp);

/**
 * @brief Call contract Get.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_contract_get(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                               const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->contract->Get(ctx, req, resp);
}

/**
 * @brief Call contract Subscribe.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_contract_subscribe(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                                     const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->contract->Subscribe(ctx, req, resp);
}

/**
 * @brief Call contract Unsubscribe.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_contract_unsubscribe(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                                       const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->contract->Unsubscribe(ctx, req, resp);
}

/**
 * @brief Call identity Get.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_identity_get(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                               const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->identity->Get(ctx, req, resp);
}

/**
 * @brief Call identity Subscribe.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_identity_subscribe(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                                     const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->identity->Subscribe(ctx, req, resp);
}

/**
 * @brief Call identity Unsubscribe.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_identity_unsubscribe(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                                       const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->identity->Unsubscribe(ctx, req, resp);
}

/**
 * @brief Call plugin Get.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_plugin_get(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                             const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->plugin->Get(ctx, req, resp);
}

/**
 * @brief Call plugin Subscribe.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_plugin_subscribe(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                                   const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->plugin->Subscribe(ctx, req, resp);
}

/**
 * @brief Call plugin Unsubscribe.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_plugin_unsubscribe(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                                     const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->plugin->Unsubscribe(ctx, req, resp);
}

/**
 * @brief Call security Get.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_security_get(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                               const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->security->Get(ctx, req, resp);
}

/**
 * @brief Call security Subscribe.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_security_subscribe(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                                     const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->security->Subscribe(ctx, req, resp);
}

/**
 * @brief Call security Unsubscribe.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_security_unsubscribe(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                                       const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->security->Unsubscribe(ctx, req, resp);
}

/**
 * @brief Call storage Get.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_storage_get(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                              const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->storage->Get(ctx, req, resp);
}

/**
 * @brief Call storage Subscribe.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_storage_subscribe(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                                    const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->storage->Subscribe(ctx, req, resp);
}

/**
 * @brief Call storage Unsubscribe.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_storage_unsubscribe(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                                      const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->storage->Unsubscribe(ctx, req, resp);
}

/**
 * @brief Call system Get.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_system_get(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                             const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->system->Get(ctx, req, resp);
}

/**
 * @brief Call system Subscribe.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_system_subscribe(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                                   const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->system->Subscribe(ctx, req, resp);
}

/**
 * @brief Call system Unsubscribe.
 *
 * @param[in]  stubs Client stubs.
 * @param[in]  ctx   Call context.
 * @param[in]  req   Request message.
 * @param[out] resp  Reply message.
 * @return The stub status.
 */
grpc::Status call_system_unsubscribe(GrpcClientStubs *stubs, grpc::ClientContext *ctx,
                                     const vedam::v1::Message &req, vedam::v1::Message *resp)
{
    return stubs->system->Unsubscribe(ctx, req, resp);
}

GrpcClientCall const grpc_client_slots[7][V_VERB_COUNT] = {
    {
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
    },
    {
        nullptr,
        call_system_get,
        nullptr,
        nullptr,
        call_system_subscribe,
        call_system_unsubscribe,
        nullptr,
    },
    {
        nullptr,
        call_identity_get,
        nullptr,
        nullptr,
        call_identity_subscribe,
        call_identity_unsubscribe,
        nullptr,
    },
    {
        nullptr,
        call_storage_get,
        nullptr,
        nullptr,
        call_storage_subscribe,
        call_storage_unsubscribe,
        nullptr,
    },
    {
        nullptr,
        call_security_get,
        nullptr,
        nullptr,
        call_security_subscribe,
        call_security_unsubscribe,
        nullptr,
    },
    {
        nullptr,
        call_contract_get,
        nullptr,
        nullptr,
        call_contract_subscribe,
        call_contract_unsubscribe,
        nullptr,
    },
    {
        nullptr,
        call_plugin_get,
        nullptr,
        nullptr,
        call_plugin_subscribe,
        call_plugin_unsubscribe,
        nullptr,
    },
};

static_assert(V_VERB_COUNT == 7, "verb table");

} // namespace

/**
 * @brief Build one stub for each service on @p channel.
 *
 * @param[out] stubs   Stubs to fill.
 * @param[in]  channel Connected channel.
 */
void grpc_client_fill_stubs(GrpcClientStubs *stubs, const std::shared_ptr<grpc::Channel> &channel)
{
    stubs->contract = vedam::contract::v1::ContractService::NewStub(channel);
    stubs->identity = vedam::identity::v1::IdentityService::NewStub(channel);
    stubs->plugin = vedam::plugin::v1::PluginService::NewStub(channel);
    stubs->security = vedam::security::v1::SecurityService::NewStub(channel);
    stubs->storage = vedam::storage::v1::StorageService::NewStub(channel);
    stubs->system = vedam::system::v1::SystemService::NewStub(channel);
}

/**
 * @brief Drop every stub.
 *
 * @param[in,out] stubs Stubs filled by grpc_client_fill_stubs, or NULL.
 */
void grpc_client_clear_stubs(GrpcClientStubs *stubs)
{
    if (stubs == nullptr) {
        return;
    }
    stubs->contract.reset();
    stubs->identity.reset();
    stubs->plugin.reset();
    stubs->security.reset();
    stubs->storage.reset();
    stubs->system.reset();
}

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
                                  vedam::v1::Message *resp)
{
    GrpcClientCall call;

    if (stubs == nullptr || class_id >= 7 ||
        static_cast<unsigned>(verb) >= static_cast<unsigned>(V_VERB_COUNT)) {
        return grpc::Status(grpc::StatusCode::UNIMPLEMENTED, "unimplemented");
    }
    call = grpc_client_slots[class_id][verb];
    if (call == nullptr) {
        return grpc::Status(grpc::StatusCode::UNIMPLEMENTED, "unimplemented");
    }
    return call(stubs, ctx, req, resp);
}
