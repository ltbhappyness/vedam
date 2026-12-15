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
#include "vti/codec.h"
#include "vti/uds.h"

#include <grpcpp/grpcpp.h>
#include <grpcpp/security/server_credentials.h>

#include <chrono>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include <unistd.h>

namespace
{

enum { TARGET_MAX = 160, GRPC_LOG_CAP = 192 };

/**
 * @brief Return one configured PEM path, or NULL when it is empty.
 *
 * @param[in] which 0 is the certificate, 1 is the key, and 2 is the CA.
 * @return Path, or NULL.
 */
const char *tls_path(int which)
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
 * @brief Read a PEM file into @p out.
 *
 * @param[in]  path File path
 * @param[out] out  File bytes
 * @return 1 when the file was read, 0 otherwise.
 */
int read_pem(const char *path, std::string *out)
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
 * @brief Write the host part of @p address, including brackets, into @p host.
 *
 * @param[in]  address Listen address
 * @param[out] host    Host buffer
 * @param[in]  cap     Size of @p host
 * @return 1 when a host was written.
 */
int host_of(const char *address, char *host, size_t cap)
{
    const char *end;
    const char *colon;
    size_t n;

    if (address == nullptr || host == nullptr || cap == 0) {
        return 0;
    }
    if (address[0] == '[') {
        end = std::strchr(address, ']');
        if (end == nullptr) {
            return 0;
        }
        n = static_cast<size_t>(end - address) + 1;
        if (n >= cap) {
            return 0;
        }
        std::memcpy(host, address, n);
        host[n] = '\0';
        return 1;
    }
    colon = std::strrchr(address, ':');
    if (colon == nullptr || std::strchr(address, ':') != colon) {
        n = std::strlen(address);
    } else {
        n = static_cast<size_t>(colon - address);
    }
    if (n >= cap) {
        return 0;
    }
    std::memcpy(host, address, n);
    host[n] = '\0';
    return 1;
}

/**
 * @brief Replace the file name at the end of a record-socket path.
 *
 * @param[in,out] path Buffer from uds_path
 * @param[in]     cap  Size of @p path
 * @return 1 when vedamd-grpc.sock fits.
 */
int grpc_sock_name(char *path, size_t cap)
{
    static const char name[] = "vedamd-grpc.sock";
    char *slash;
    size_t room;

    slash = std::strrchr(path, '/');
    if (slash == nullptr) {
        return 0;
    }
    room = cap - static_cast<size_t>(slash + 1 - path);
    if (std::strlen(name) + 1 > room) {
        return 0;
    }
    std::memcpy(slash + 1, name, sizeof(name));
    return 1;
}

/**
 * @brief Build server credentials. Unix sockets stay plaintext.
 *
 * @param[in]  address Listen address for a TCP socket, ignored for Unix
 * @param[in]  is_uds Non-zero for a Unix socket
 * @param[out] creds  Credentials to pass to the builder
 * @return V_STATUS_SUCCESS, V_STATUS_CAPABILITY_DENIED, or V_STATUS_FAILURE.
 */
v_status_t server_creds(const char *address, int is_uds,
                        std::shared_ptr<grpc::ServerCredentials> *creds)
{
    const char *cert_path;
    const char *key_path;
    const char *ca_path;
    grpc::SslServerCredentialsOptions opts;
    grpc::SslServerCredentialsOptions::PemKeyCertPair pair;
    std::string cert;
    std::string key;
    std::string ca;

    if (is_uds != 0) {
        *creds = grpc::InsecureServerCredentials();
        return V_STATUS_SUCCESS;
    }
    cert_path = tls_path(0);
    key_path = tls_path(1);
    ca_path = tls_path(2);
    if (cert_path == nullptr && key_path == nullptr) {
        if (vti_addr_loopback(address) == 0) {
            vlog_error("grpc listen refused without tls");
            return V_STATUS_CAPABILITY_DENIED;
        }
        *creds = grpc::InsecureServerCredentials();
        return V_STATUS_SUCCESS;
    }
    if (cert_path == nullptr || key_path == nullptr || read_pem(cert_path, &cert) == 0 ||
        read_pem(key_path, &key) == 0) {
        vlog_error("grpc tls certificate or key is unreadable");
        return V_STATUS_FAILURE;
    }
    pair.cert_chain = cert;
    pair.private_key = key;
    opts.pem_key_cert_pairs.push_back(pair);
    if (ca_path != nullptr) {
        if (read_pem(ca_path, &ca) == 0) {
            vlog_error("grpc tls ca is unreadable");
            return V_STATUS_FAILURE;
        }
        opts.pem_root_certs = ca;
        opts.client_certificate_request =
            GRPC_SSL_REQUEST_AND_REQUIRE_CLIENT_CERTIFICATE_AND_VERIFY;
    }
    *creds = grpc::SslServerCredentials(opts);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Free codec workspaces created for @p ln.
 *
 * @param[in,out] ln Listener
 */
void free_slots(GrpcListen *ln)
{
    uint32_t i;

    if (ln == nullptr) {
        return;
    }
    for (i = 0; i < ln->slot_n; i++) {
        if (ln->slot[i].mem.ws != nullptr) {
            vti_codec_ws_destroy(ln->slot[i].mem.ws);
            ln->slot[i].mem.ws = nullptr;
        }
    }
}

/**
 * @brief Bind @p target and start the gRPC server.
 *
 * @param[in,out] desc   Listen descriptor
 * @param[in]     target TCP address, or NULL when @p is_uds is set
 * @param[in]     is_uds Non-zero for the Unix socket carrier
 * @return V_STATUS_SUCCESS, or a failure status. The descriptor is unchanged on failure.
 */
v_status_t listen_common(vti_desc_t *desc, const char *target, int is_uds)
{
    std::unique_ptr<GrpcListen> ln;
    std::unique_ptr<GrpcCtx> box;
    std::shared_ptr<grpc::ServerCredentials> creds;
    grpc::ServerBuilder builder;
    char unix_target[TARGET_MAX];
    char host[96];
    char line[GRPC_LOG_CAP];
    v_status_t st;
    uint32_t i;
    int port = 0;

    if (desc == nullptr) {
        return V_STATUS_INVALID_PARAMETER;
    }
    ln = std::make_unique<GrpcListen>(VEDAM_GRPC_SLOTS);
    for (i = 0; i < ln->slot_n; i++) {
        ln->slot[i].mem.ws = vti_codec_ws_create();
        if (ln->slot[i].mem.ws == nullptr) {
            free_slots(ln.get());
            return V_STATUS_NO_MEMORY;
        }
    }
    if (is_uds != 0) {
        if (target != nullptr && target[0] != '\0') {
            if (std::strlen(target) >= sizeof(ln->uds_path)) {
                free_slots(ln.get());
                return V_STATUS_FAILURE;
            }
            std::snprintf(ln->uds_path, sizeof(ln->uds_path), "%s", target);
        } else if (vti_uds_path(ln->uds_path, sizeof(ln->uds_path)) != 0 ||
                   grpc_sock_name(ln->uds_path, sizeof(ln->uds_path)) == 0) {
            free_slots(ln.get());
            return V_STATUS_FAILURE;
        }
        unlink(ln->uds_path);
        std::snprintf(unix_target, sizeof(unix_target), "unix:%s", ln->uds_path);
        target = unix_target;
    } else if (target == nullptr || target[0] == '\0') {
        free_slots(ln.get());
        return V_STATUS_INVALID_PARAMETER;
    }
    st = server_creds(target, is_uds, &creds);
    if (st != V_STATUS_SUCCESS) {
        free_slots(ln.get());
        return st;
    }
    builder.AddListeningPort(target, creds, is_uds != 0 ? nullptr : &port);
    grpc_register_services(&builder, &ln->services);
    builder.SetMaxReceiveMessageSize(VTI_CODEC_BUF_SIZE);
    builder.SetMaxSendMessageSize(VTI_CODEC_BUF_SIZE);
    ln->server = builder.BuildAndStart();
    if (ln->server == nullptr || (is_uds == 0 && port == 0)) {
        free_slots(ln.get());
        return V_STATUS_FAILURE;
    }
    if (is_uds != 0) {
        std::snprintf(ln->bound, sizeof(ln->bound), "%s", ln->uds_path);
    } else if (host_of(target, host, sizeof(host)) == 0 ||
               std::snprintf(ln->bound, sizeof(ln->bound), "%s:%d", host, port) >=
                   static_cast<int>(sizeof(ln->bound))) {
        ln->server->Shutdown();
        ln->server->Wait();
        free_slots(ln.get());
        return V_STATUS_FAILURE;
    }
    box = std::make_unique<GrpcCtx>();
    box->ln = std::move(ln);
    desc->ctx = box.release();
    std::snprintf(line, sizeof(line), "grpc listen %s",
                  static_cast<GrpcCtx *>(desc->ctx)->ln->bound);
    vlog_info("%s", line);
    return V_STATUS_SUCCESS;
}

} // namespace

/**
 * @brief Stop the server, or drop a client, and free the descriptor context.
 *
 * @param[in,out] desc Listen or client descriptor
 * @return V_STATUS_SUCCESS.
 */
extern "C" v_status_t grpc_ops_close(vti_desc_t *desc)
{
    std::unique_ptr<GrpcCtx> box;

    if (desc == nullptr || desc->ctx == nullptr) {
        return V_STATUS_SUCCESS;
    }
    box.reset(static_cast<GrpcCtx *>(desc->ctx));
    desc->ctx = nullptr;
    if (box->ln != nullptr) {
        uint32_t i;

        if (box->ln->server != nullptr) {
            box->ln->server->Shutdown(std::chrono::system_clock::now() + std::chrono::seconds(1));
            box->ln->server->Wait();
        }
        for (i = 0; i < box->ln->slot_n; i++) {
            if (box->ln->slot[i].mem.ws != nullptr) {
                vti_codec_ws_destroy(box->ln->slot[i].mem.ws);
                box->ln->slot[i].mem.ws = nullptr;
            }
        }
        if (box->ln->uds_path[0] != '\0') {
            unlink(box->ln->uds_path);
        }
    }
    if (box->cl != nullptr) {
        grpc_client_clear_stubs(&box->cl->stubs);
        box->cl->channel.reset();
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Accept is owned by the gRPC library.
 *
 * @param[in]  desc   Listen descriptor
 * @param[out] client Unused
 * @return V_STATUS_NOT_IMPLEMENTED.
 */
extern "C" v_status_t grpc_ops_accept(vti_desc_t *desc, vti_desc_t **client)
{
    (void)desc;
    (void)client;
    return V_STATUS_NOT_IMPLEMENTED;
}

/**
 * @brief Listen on TCP.
 *
 * @param[in,out] desc    Listen descriptor
 * @param[in]     address Host and port
 * @return Listen status.
 */
extern "C" v_status_t grpc_ops_listen_tcp(vti_desc_t *desc, const char *address)
{
    return listen_common(desc, address, 0);
}

/**
 * @brief Listen on the Unix socket beside the record socket.
 *
 * @param[in,out] desc    Listen descriptor
 * @param[in]     address Ignored
 * @return Listen status.
 */
extern "C" v_status_t grpc_ops_listen_uds(vti_desc_t *desc, const char *address)
{
    return listen_common(desc, address, 1);
}

/**
 * @brief Bound address of a listen descriptor.
 *
 * @param[in] desc Listen descriptor
 * @return Bound string, or NULL.
 */
extern "C" const char *vti_grpc_bound(vti_desc_t *desc)
{
    GrpcCtx *box;

    if (desc == nullptr || desc->ctx == nullptr) {
        return nullptr;
    }
    box = static_cast<GrpcCtx *>(desc->ctx);
    if (box->ln == nullptr || box->ln->bound[0] == '\0') {
        return nullptr;
    }
    return box->ln->bound;
}

/**
 * @brief Copy the peer of the last call on a listen descriptor.
 *
 * @param[in]  desc Listen descriptor
 * @param[out] buf  Destination
 * @param[in]  cap  Size of @p buf
 * @return V_STATUS_SUCCESS, or V_STATUS_NOT_SUPPORTED when @p desc is not listening.
 */
extern "C" v_status_t vti_grpc_last_peer(vti_desc_t *desc, char *buf, size_t cap)
{
    GrpcCtx *box;

    if (desc == nullptr || desc->ctx == nullptr || buf == nullptr || cap == 0) {
        return V_STATUS_INVALID_PARAMETER;
    }
    box = static_cast<GrpcCtx *>(desc->ctx);
    if (box->ln == nullptr) {
        return V_STATUS_NOT_SUPPORTED;
    }
    std::lock_guard<std::mutex> lock(box->ln->peer_mu);
    std::snprintf(buf, cap, "%s", box->ln->peer);
    return V_STATUS_SUCCESS;
}

extern "C" const vti_ops_t vti_grpc_tcp_ops = {
    .close = grpc_ops_close,
    .listen = grpc_ops_listen_tcp,
    .accept = grpc_ops_accept,
    .connect = grpc_client_connect,
    .call = grpc_client_call,
};

extern "C" const vti_ops_t vti_grpc_uds_ops = {
    .close = grpc_ops_close,
    .listen = grpc_ops_listen_uds,
    .accept = grpc_ops_accept,
    .connect = grpc_client_connect,
    .call = grpc_client_call,
};
