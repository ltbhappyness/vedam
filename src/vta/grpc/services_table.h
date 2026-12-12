/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 *
 * THIS IS GENERATED CODE AND DO NOT EDIT
 */
#ifndef VTA_GRPC_SERVICES_TABLE_H
#define VTA_GRPC_SERVICES_TABLE_H

#include <grpcpp/grpcpp.h>

#include "api/vti/vedam/contract/v1/contract.grpc.pb.h"
#include "api/vti/vedam/identity/v1/identity.grpc.pb.h"
#include "api/vti/vedam/plugin/v1/plugin.grpc.pb.h"
#include "api/vti/vedam/security/v1/security.grpc.pb.h"
#include "api/vti/vedam/storage/v1/storage.grpc.pb.h"
#include "api/vti/vedam/system/v1/system.grpc.pb.h"
#include "api/vti/vedam/v1/types.pb.h"

struct GrpcListen;

/**
 * @brief Service ContractServiceImpl bound to one listener.
 */
class ContractServiceImpl final : public vedam::contract::v1::ContractService::Service
{
  public:
    /**
     * @brief Bind this service to @p ln.
     *
     * @param[in] ln Listener that serves the call.
     */
    explicit ContractServiceImpl(GrpcListen *ln) : ln_(ln)
    {
    }
    /**
     * @brief Serve Get for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Get(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                     vedam::v1::Message *resp) override;
    /**
     * @brief Serve Subscribe for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Subscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                           vedam::v1::Message *resp) override;
    /**
     * @brief Serve Unsubscribe for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Unsubscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                             vedam::v1::Message *resp) override;
    /**
     * @brief Reject Notify. This reply is a stream.
     *
     * @param[in] ctx    Call context.
     * @param[in] req    Request message.
     * @param[in] writer Reply stream.
     * @return The gRPC status unimplemented.
     */
    grpc::Status Notify(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                        grpc::ServerWriter<vedam::v1::Message> *writer) override;

  private:
    GrpcListen *ln_;
};

/**
 * @brief Service IdentityServiceImpl bound to one listener.
 */
class IdentityServiceImpl final : public vedam::identity::v1::IdentityService::Service
{
  public:
    /**
     * @brief Bind this service to @p ln.
     *
     * @param[in] ln Listener that serves the call.
     */
    explicit IdentityServiceImpl(GrpcListen *ln) : ln_(ln)
    {
    }
    /**
     * @brief Serve Get for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Get(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                     vedam::v1::Message *resp) override;
    /**
     * @brief Serve Subscribe for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Subscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                           vedam::v1::Message *resp) override;
    /**
     * @brief Serve Unsubscribe for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Unsubscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                             vedam::v1::Message *resp) override;
    /**
     * @brief Reject Notify. This reply is a stream.
     *
     * @param[in] ctx    Call context.
     * @param[in] req    Request message.
     * @param[in] writer Reply stream.
     * @return The gRPC status unimplemented.
     */
    grpc::Status Notify(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                        grpc::ServerWriter<vedam::v1::Message> *writer) override;

  private:
    GrpcListen *ln_;
};

/**
 * @brief Service PluginServiceImpl bound to one listener.
 */
class PluginServiceImpl final : public vedam::plugin::v1::PluginService::Service
{
  public:
    /**
     * @brief Bind this service to @p ln.
     *
     * @param[in] ln Listener that serves the call.
     */
    explicit PluginServiceImpl(GrpcListen *ln) : ln_(ln)
    {
    }
    /**
     * @brief Serve Get for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Get(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                     vedam::v1::Message *resp) override;
    /**
     * @brief Serve Subscribe for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Subscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                           vedam::v1::Message *resp) override;
    /**
     * @brief Serve Unsubscribe for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Unsubscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                             vedam::v1::Message *resp) override;
    /**
     * @brief Reject Notify. This reply is a stream.
     *
     * @param[in] ctx    Call context.
     * @param[in] req    Request message.
     * @param[in] writer Reply stream.
     * @return The gRPC status unimplemented.
     */
    grpc::Status Notify(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                        grpc::ServerWriter<vedam::v1::Message> *writer) override;

  private:
    GrpcListen *ln_;
};

/**
 * @brief Service SecurityServiceImpl bound to one listener.
 */
class SecurityServiceImpl final : public vedam::security::v1::SecurityService::Service
{
  public:
    /**
     * @brief Bind this service to @p ln.
     *
     * @param[in] ln Listener that serves the call.
     */
    explicit SecurityServiceImpl(GrpcListen *ln) : ln_(ln)
    {
    }
    /**
     * @brief Serve Get for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Get(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                     vedam::v1::Message *resp) override;
    /**
     * @brief Serve Subscribe for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Subscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                           vedam::v1::Message *resp) override;
    /**
     * @brief Serve Unsubscribe for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Unsubscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                             vedam::v1::Message *resp) override;
    /**
     * @brief Reject Notify. This reply is a stream.
     *
     * @param[in] ctx    Call context.
     * @param[in] req    Request message.
     * @param[in] writer Reply stream.
     * @return The gRPC status unimplemented.
     */
    grpc::Status Notify(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                        grpc::ServerWriter<vedam::v1::Message> *writer) override;

  private:
    GrpcListen *ln_;
};

/**
 * @brief Service StorageServiceImpl bound to one listener.
 */
class StorageServiceImpl final : public vedam::storage::v1::StorageService::Service
{
  public:
    /**
     * @brief Bind this service to @p ln.
     *
     * @param[in] ln Listener that serves the call.
     */
    explicit StorageServiceImpl(GrpcListen *ln) : ln_(ln)
    {
    }
    /**
     * @brief Serve Get for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Get(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                     vedam::v1::Message *resp) override;
    /**
     * @brief Serve Subscribe for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Subscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                           vedam::v1::Message *resp) override;
    /**
     * @brief Serve Unsubscribe for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Unsubscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                             vedam::v1::Message *resp) override;
    /**
     * @brief Reject Notify. This reply is a stream.
     *
     * @param[in] ctx    Call context.
     * @param[in] req    Request message.
     * @param[in] writer Reply stream.
     * @return The gRPC status unimplemented.
     */
    grpc::Status Notify(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                        grpc::ServerWriter<vedam::v1::Message> *writer) override;

  private:
    GrpcListen *ln_;
};

/**
 * @brief Service SystemServiceImpl bound to one listener.
 */
class SystemServiceImpl final : public vedam::system::v1::SystemService::Service
{
  public:
    /**
     * @brief Bind this service to @p ln.
     *
     * @param[in] ln Listener that serves the call.
     */
    explicit SystemServiceImpl(GrpcListen *ln) : ln_(ln)
    {
    }
    /**
     * @brief Serve Get for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Get(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                     vedam::v1::Message *resp) override;
    /**
     * @brief Serve Subscribe for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Subscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                           vedam::v1::Message *resp) override;
    /**
     * @brief Serve Unsubscribe for this service.
     *
     * @param[in]  ctx  Call context.
     * @param[in]  req  Request message.
     * @param[out] resp Reply message.
     * @return The gRPC status.
     */
    grpc::Status Unsubscribe(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                             vedam::v1::Message *resp) override;
    /**
     * @brief Reject Notify. This reply is a stream.
     *
     * @param[in] ctx    Call context.
     * @param[in] req    Request message.
     * @param[in] writer Reply stream.
     * @return The gRPC status unimplemented.
     */
    grpc::Status Notify(grpc::ServerContext *ctx, const vedam::v1::Message *req,
                        grpc::ServerWriter<vedam::v1::Message> *writer) override;

  private:
    GrpcListen *ln_;
};

/**
 * @brief One service object per class, constructed with the listener.
 */
struct GrpcServices {
    /**
     * @brief Construct every service on @p ln.
     *
     * @param[in] ln Listener that serves the calls.
     */
    explicit GrpcServices(GrpcListen *ln)
        : contract(ln), identity(ln), plugin(ln), security(ln), storage(ln), system(ln)
    {
    }
    ContractServiceImpl contract;
    IdentityServiceImpl identity;
    PluginServiceImpl plugin;
    SecurityServiceImpl security;
    StorageServiceImpl storage;
    SystemServiceImpl system;
};

/**
 * @brief Register every service on @p builder.
 *
 * @param[in,out] builder  Server being built.
 * @param[in]     services Services bound to the listener.
 */
void grpc_register_services(grpc::ServerBuilder *builder, GrpcServices *services);

#endif /* VTA_GRPC_SERVICES_TABLE_H */
