/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 *
 * THIS IS GENERATED CODE AND DO NOT EDIT
 */
#include "services.h"

/**
 * @brief Serve Get for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status ContractServiceImpl::Get(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                      vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.contract.v1.ContractService/Get", req, resp);
}

/**
 * @brief Serve Subscribe for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status ContractServiceImpl::Subscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                            vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.contract.v1.ContractService/Subscribe", req, resp);
}

/**
 * @brief Serve Unsubscribe for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status ContractServiceImpl::Unsubscribe(grpc::ServerContext *ctx,
                                              const vedam::v1::Message *req,
                                              vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.contract.v1.ContractService/Unsubscribe", req, resp);
}

/**
 * @brief Reject Notify. This reply is a stream.
 *
 * @param[in] ctx    Call context.
 * @param[in] req    Request message.
 * @param[in] writer Reply stream.
 * @return The gRPC status unimplemented.
 */
grpc::Status ContractServiceImpl::Notify(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                         grpc::ServerWriter<vedam::v1::Message> *writer)
{
    (void)ctx;
    (void)req;
    (void)writer;
    return grpc::Status(grpc::StatusCode::UNIMPLEMENTED, "notify");
}

/**
 * @brief Serve Get for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status IdentityServiceImpl::Get(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                      vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.identity.v1.IdentityService/Get", req, resp);
}

/**
 * @brief Serve Subscribe for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status IdentityServiceImpl::Subscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                            vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.identity.v1.IdentityService/Subscribe", req, resp);
}

/**
 * @brief Serve Unsubscribe for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status IdentityServiceImpl::Unsubscribe(grpc::ServerContext *ctx,
                                              const vedam::v1::Message *req,
                                              vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.identity.v1.IdentityService/Unsubscribe", req, resp);
}

/**
 * @brief Reject Notify. This reply is a stream.
 *
 * @param[in] ctx    Call context.
 * @param[in] req    Request message.
 * @param[in] writer Reply stream.
 * @return The gRPC status unimplemented.
 */
grpc::Status IdentityServiceImpl::Notify(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                         grpc::ServerWriter<vedam::v1::Message> *writer)
{
    (void)ctx;
    (void)req;
    (void)writer;
    return grpc::Status(grpc::StatusCode::UNIMPLEMENTED, "notify");
}

/**
 * @brief Serve Get for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status PluginServiceImpl::Get(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                    vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.plugin.v1.PluginService/Get", req, resp);
}

/**
 * @brief Serve Subscribe for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status PluginServiceImpl::Subscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                          vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.plugin.v1.PluginService/Subscribe", req, resp);
}

/**
 * @brief Serve Unsubscribe for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status PluginServiceImpl::Unsubscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                            vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.plugin.v1.PluginService/Unsubscribe", req, resp);
}

/**
 * @brief Reject Notify. This reply is a stream.
 *
 * @param[in] ctx    Call context.
 * @param[in] req    Request message.
 * @param[in] writer Reply stream.
 * @return The gRPC status unimplemented.
 */
grpc::Status PluginServiceImpl::Notify(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                       grpc::ServerWriter<vedam::v1::Message> *writer)
{
    (void)ctx;
    (void)req;
    (void)writer;
    return grpc::Status(grpc::StatusCode::UNIMPLEMENTED, "notify");
}

/**
 * @brief Serve Get for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status SecurityServiceImpl::Get(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                      vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.security.v1.SecurityService/Get", req, resp);
}

/**
 * @brief Serve Subscribe for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status SecurityServiceImpl::Subscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                            vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.security.v1.SecurityService/Subscribe", req, resp);
}

/**
 * @brief Serve Unsubscribe for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status SecurityServiceImpl::Unsubscribe(grpc::ServerContext *ctx,
                                              const vedam::v1::Message *req,
                                              vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.security.v1.SecurityService/Unsubscribe", req, resp);
}

/**
 * @brief Reject Notify. This reply is a stream.
 *
 * @param[in] ctx    Call context.
 * @param[in] req    Request message.
 * @param[in] writer Reply stream.
 * @return The gRPC status unimplemented.
 */
grpc::Status SecurityServiceImpl::Notify(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                         grpc::ServerWriter<vedam::v1::Message> *writer)
{
    (void)ctx;
    (void)req;
    (void)writer;
    return grpc::Status(grpc::StatusCode::UNIMPLEMENTED, "notify");
}

/**
 * @brief Serve Get for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status StorageServiceImpl::Get(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                     vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.storage.v1.StorageService/Get", req, resp);
}

/**
 * @brief Serve Subscribe for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status StorageServiceImpl::Subscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                           vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.storage.v1.StorageService/Subscribe", req, resp);
}

/**
 * @brief Serve Unsubscribe for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status StorageServiceImpl::Unsubscribe(grpc::ServerContext *ctx,
                                             const vedam::v1::Message *req,
                                             vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.storage.v1.StorageService/Unsubscribe", req, resp);
}

/**
 * @brief Reject Notify. This reply is a stream.
 *
 * @param[in] ctx    Call context.
 * @param[in] req    Request message.
 * @param[in] writer Reply stream.
 * @return The gRPC status unimplemented.
 */
grpc::Status StorageServiceImpl::Notify(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                        grpc::ServerWriter<vedam::v1::Message> *writer)
{
    (void)ctx;
    (void)req;
    (void)writer;
    return grpc::Status(grpc::StatusCode::UNIMPLEMENTED, "notify");
}

/**
 * @brief Serve Get for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status SystemServiceImpl::Get(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                    vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.system.v1.SystemService/Get", req, resp);
}

/**
 * @brief Serve Subscribe for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status SystemServiceImpl::Subscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                          vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.system.v1.SystemService/Subscribe", req, resp);
}

/**
 * @brief Serve Unsubscribe for this service.
 *
 * @param[in]  ctx  Call context.
 * @param[in]  req  Request message.
 * @param[out] resp Reply message.
 * @return The gRPC status.
 */
grpc::Status SystemServiceImpl::Unsubscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                            vedam::v1::Message *resp)
{
    return grpc_unary(ln_, ctx, "/vedam.system.v1.SystemService/Unsubscribe", req, resp);
}

/**
 * @brief Reject Notify. This reply is a stream.
 *
 * @param[in] ctx    Call context.
 * @param[in] req    Request message.
 * @param[in] writer Reply stream.
 * @return The gRPC status unimplemented.
 */
grpc::Status SystemServiceImpl::Notify(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                                       grpc::ServerWriter<vedam::v1::Message> *writer)
{
    (void)ctx;
    (void)req;
    (void)writer;
    return grpc::Status(grpc::StatusCode::UNIMPLEMENTED, "notify");
}

/**
 * @brief Register every service on @p builder.
 *
 * @param[in,out] builder  Server being built.
 * @param[in]     services Services bound to the listener.
 */
void grpc_register_services(grpc::ServerBuilder *builder, GrpcServices *services)
{
    builder->RegisterService(&services->contract);
    builder->RegisterService(&services->identity);
    builder->RegisterService(&services->plugin);
    builder->RegisterService(&services->security);
    builder->RegisterService(&services->storage);
    builder->RegisterService(&services->system);
}
