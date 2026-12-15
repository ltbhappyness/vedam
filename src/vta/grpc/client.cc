/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "services.h"

#include "core/node.h"
#include "util/log.h"
#include "vti/addr.h"
#include "vti/uds.h"

#include <grpcpp/grpcpp.h>
#include <grpcpp/security/credentials.h>

#include <chrono>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

enum { TARGET_MAX = 160 };

/**
 * @brief Return one configured PEM path, or NULL when it is empty.
 *
 * @param[in] which 0 is the certificate, 1 is the key, and 2 is the CA.
 * @return Path, or NULL.
 */
static const char *tls_path(int which)
{
    const vedam_t *node;
    const char *text;

    node = vedam_node();
    if (node == nullptr) {
        return nullptr;
    }
    if (which == 0) {
        text = node->init_params.tls.cert;
    } else if (which == 1) {
        text = node->init_params.tls.key;
    } else {
        text = node->init_params.tls.ca;
    }
    if (text == nullptr || text[0] == '\0') {
        return nullptr;
    }
    return text;
}

/**
 * @brief Clear the busy flag when the call returns.
 */
struct BusyFlag {
    std::atomic<int> *flag;
    explicit BusyFlag(std::atomic<int> *held) : flag(held)
    {
    }
    ~BusyFlag()
    {
        flag->store(0);
    }
};

/**
 * @brief Read a PEM file into @p out.
 *
 * @param[in]  path File path
 * @param[out] out  File bytes
 * @return 1 when the file was read, 0 otherwise.
 */
static int read_pem(const char *path, std::string *out)
{
    std::ifstream in;
    std::ostringstream body;

    if (path == nullptr || out == nullptr) {
        return 0;
    }
    in.open(path);
    if (!in) {
        return 0;
    }
    body << in.rdbuf();
    *out = body.str();
    return out->empty() ? 0 : 1;
}

/**
 * @brief Build the dial target and credentials.
 *
 * @param[in]  desc    Client descriptor. kind selects TCP or Unix.
 * @param[in]  address Caller address, or NULL for the default Unix socket
 * @param[out] target  Dial string
 * @param[in]  cap     Size of @p target
 * @param[out] creds   Channel credentials
 * @return V_STATUS_SUCCESS, V_STATUS_CAPABILITY_DENIED, or V_STATUS_FAILURE.
 */
static v_status_t client_target(vti_desc_t *desc, const char *address, char *target, size_t cap,
                                std::shared_ptr<grpc::ChannelCredentials> *creds)
{
    const char *cert_path;
    const char *key_path;
    const char *ca_path;
    grpc::SslCredentialsOptions opts;
    std::string cert;
    std::string key;
    std::string ca;
    char path[108];
    int is_uds;

    is_uds = desc->kind == VTI_CARRIER_KIND_GRPC_UDS;
    if (is_uds != 0) {
        if (address != nullptr && address[0] != '\0') {
            if (std::strncmp(address, "unix:", 5) == 0) {
                std::snprintf(target, cap, "%s", address);
            } else {
                std::snprintf(target, cap, "unix:%s", address);
            }
        } else {
            if (vti_uds_path(path, sizeof(path)) != 0) {
                return V_STATUS_FAILURE;
            }
            {
                char *slash = std::strrchr(path, '/');
                static const char name[] = "vedamd-grpc.sock";

                if (slash == nullptr) {
                    return V_STATUS_FAILURE;
                }
                if (std::strlen(name) + 1 > sizeof(path) - static_cast<size_t>(slash + 1 - path)) {
                    return V_STATUS_FAILURE;
                }
                std::memcpy(slash + 1, name, sizeof(name));
            }
            std::snprintf(target, cap, "unix:%s", path);
        }
        *creds = grpc::InsecureChannelCredentials();
        return V_STATUS_SUCCESS;
    }
    if (address == nullptr || address[0] == '\0') {
        return V_STATUS_INVALID_PARAMETER;
    }
    std::snprintf(target, cap, "%s", address);
    ca_path = tls_path(2);
    if (ca_path == nullptr) {
        if (vti_addr_loopback(address) == 0) {
            vlog_error("grpc dial refused without tls");
            return V_STATUS_CAPABILITY_DENIED;
        }
        *creds = grpc::InsecureChannelCredentials();
        return V_STATUS_SUCCESS;
    }
    if (read_pem(ca_path, &ca) == 0) {
        vlog_error("grpc tls ca is unreadable");
        return V_STATUS_FAILURE;
    }
    opts.pem_root_certs = ca;
    cert_path = tls_path(0);
    key_path = tls_path(1);
    if (cert_path != nullptr || key_path != nullptr) {
        if (cert_path == nullptr || key_path == nullptr || read_pem(cert_path, &cert) == 0 ||
            read_pem(key_path, &key) == 0) {
            vlog_error("grpc tls certificate or key is unreadable");
            return V_STATUS_FAILURE;
        }
        opts.pem_cert_chain = cert;
        opts.pem_private_key = key;
    }
    *creds = grpc::SslCredentials(opts);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Map a failed gRPC status onto a Vedam status.
 *
 * @param[in] st gRPC status
 * @return Vedam status from the section 3 table.
 */
static v_status_t from_grpc(const grpc::Status &st)
{
    switch (st.error_code()) {
    case grpc::StatusCode::UNIMPLEMENTED:
        return V_STATUS_NOT_IMPLEMENTED;
    case grpc::StatusCode::INVALID_ARGUMENT:
        return V_STATUS_INVALID_PARAMETER;
    case grpc::StatusCode::RESOURCE_EXHAUSTED:
        return V_STATUS_TRY_AGAIN;
    case grpc::StatusCode::UNAVAILABLE:
    case grpc::StatusCode::DEADLINE_EXCEEDED:
        return V_STATUS_OFFLINE;
    default:
        return V_STATUS_FAILURE;
    }
}

/**
 * @brief Dial @p address and build one stub per proto service.
 *
 * @param[in,out] desc    Client descriptor
 * @param[in]     address TCP host:port, a Unix path, or NULL for the default socket
 * @return V_STATUS_SUCCESS, V_STATUS_OFFLINE when nobody listens, or another failure.
 */
extern "C" v_status_t grpc_client_connect(vti_desc_t *desc, const char *address)
{
    std::unique_ptr<GrpcClient> client;
    std::unique_ptr<GrpcCtx> box;
    std::shared_ptr<grpc::ChannelCredentials> creds;
    grpc::ChannelArguments args;
    char target[TARGET_MAX];
    v_status_t st;

    if (desc == nullptr) {
        return V_STATUS_INVALID_PARAMETER;
    }
    st = client_target(desc, address, target, sizeof(target), &creds);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    args.SetMaxReceiveMessageSize(VTI_CODEC_BUF_SIZE);
    args.SetMaxSendMessageSize(VTI_CODEC_BUF_SIZE);
    /* One descriptor is one connection, so a second descriptor is a new peer. */
    args.SetInt(GRPC_ARG_USE_LOCAL_SUBCHANNEL_POOL, 1);
    client = std::make_unique<GrpcClient>();
    client->channel = grpc::CreateCustomChannel(target, creds, args);
    if (client->channel == nullptr ||
        !client->channel->WaitForConnected(std::chrono::system_clock::now() +
                                           std::chrono::seconds(2))) {
        return V_STATUS_OFFLINE;
    }
    grpc_client_fill_stubs(&client->stubs, client->channel);
    box = std::make_unique<GrpcCtx>();
    box->cl = std::move(client);
    desc->ctx = box.release();
    return V_STATUS_SUCCESS;
}

/**
 * @brief Fill the stub message from @p msg, call one slot, and fill the reply.
 *
 * @param[in]     desc Connected descriptor
 * @param[in,out] msg  Call and reply message
 * @return The decoded overall status, or a local failure.
 */
extern "C" v_status_t grpc_client_call(vti_desc_t *desc, vii_msg_t *msg)
{
    GrpcCtx *box;
    GrpcClient *cl;
    vedam::v1::Message req;
    vedam::v1::Message resp;
    grpc::ClientContext ctx;
    grpc::Status gst;
    v_status_t overall = V_STATUS_FAILURE;
    v_status_t st;
    int idle = 0;

    if (desc == nullptr || desc->ctx == nullptr || msg == nullptr || msg->msg == nullptr) {
        return V_STATUS_INVALID_PARAMETER;
    }
    box = static_cast<GrpcCtx *>(desc->ctx);
    cl = box->cl.get();
    if (cl == nullptr || cl->channel == nullptr) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (msg->msg->attr_count > 0 &&
        (msg->msg->attr_list == nullptr || msg->msg->status_list == nullptr)) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (!cl->busy.compare_exchange_strong(idle, 1)) {
        return V_STATUS_OBJECT_IN_USE;
    }
    BusyFlag held(&cl->busy);
    st = vti_codec_to_message(msg, V_STATUS_SUCCESS, 0, &req);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    ctx.set_deadline(std::chrono::system_clock::now() +
                     std::chrono::milliseconds(VEDAM_GRPC_DEADLINE_MS));
    gst = grpc_client_dispatch(&cl->stubs, msg->class_id, msg->verb, &ctx, req, &resp);
    if (!gst.ok()) {
        return from_grpc(gst);
    }
    st = vti_codec_from_message(&resp, msg, &overall, nullptr);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    return overall;
}
