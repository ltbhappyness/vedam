/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "vti/connect.h"

#include "connect.h"

#include "core/node.h"
#include "platform/memory.h"
#include "util/log.h"
#include "util/trace.h"
#include "vti/addr.h"

#include <openssl/ssl.h>

#include <stdio.h>
#include <string.h>
#include <unistd.h>

/**
 * @brief ALPN selects h2 and nothing else.
 */
static int alpn_select(SSL *ssl, const unsigned char **out, unsigned char *outlen,
                       const unsigned char *in, unsigned int inlen, void *arg)
{
    static const unsigned char h2[] = {2, 'h', '2'};
    unsigned char *selected;

    (void)ssl;
    (void)arg;
    selected = NULL;
    if (SSL_select_next_proto(&selected, outlen, h2, sizeof(h2), in, inlen) !=
        OPENSSL_NPN_NEGOTIATED) {
        return SSL_TLSEXT_ERR_ALERT_FATAL;
    }
    *out = selected;
    return SSL_TLSEXT_ERR_OK;
}

/**
 * @brief Return @p text when it names a file, or NULL when it is empty.
 *
 * @param[in] text Path, or NULL
 * @return @p text, or NULL.
 */
static const char *path_or_null(const char *text)
{
    if (text == NULL || text[0] == '\0') {
        return NULL;
    }
    return text;
}

/**
 * @brief Build a server TLS context when the certificate and key are set.
 *
 * @param[out] bad Set when a configured file cannot be read
 * @return Context, or NULL when plaintext is required. A bad file also returns NULL.
 */
static SSL_CTX *load_tls(int *bad)
{
    const vedam_t *node;
    const char *cert;
    const char *key;
    const char *ca;
    SSL_CTX *ctx;

    *bad = 0;
    node = vedam_node();
    if (node == NULL) {
        return NULL;
    }
    cert = path_or_null(node->init_params.tls.cert);
    key = path_or_null(node->init_params.tls.key);
    ca = path_or_null(node->init_params.tls.ca);
    if (cert == NULL && key == NULL) {
        return NULL;
    }
    if (cert == NULL || key == NULL) {
        *bad = 1;
        return NULL;
    }
    ctx = SSL_CTX_new(TLS_server_method());
    if (ctx == NULL) {
        *bad = 1;
        return NULL;
    }
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
    if (SSL_CTX_use_certificate_file(ctx, cert, SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_use_PrivateKey_file(ctx, key, SSL_FILETYPE_PEM) != 1) {
        SSL_CTX_free(ctx);
        *bad = 1;
        return NULL;
    }
    if (ca != NULL) {
        if (SSL_CTX_load_verify_locations(ctx, ca, NULL) != 1) {
            SSL_CTX_free(ctx);
            *bad = 1;
            return NULL;
        }
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, NULL);
    }
    SSL_CTX_set_alpn_select_cb(ctx, alpn_select, NULL);
    return ctx;
}

/**
 * @brief Close a Connect listener and free its pool.
 *
 * @param[in,out] desc Listen descriptor
 * @return V_STATUS_SUCCESS.
 */
static v_status_t conn_close(vti_desc_t *desc)
{
    struct connect_pool *pool;

    if (desc == NULL || desc->ctx == NULL) {
        return V_STATUS_SUCCESS;
    }
    pool = desc->ctx;
    connect_pool_stop(pool);
    if (pool->listen_fd >= 0) {
        close(pool->listen_fd);
    }
    if (pool->tls_ctx != NULL) {
        SSL_CTX_free(pool->tls_ctx);
    }
    vplatform_free(pool);
    desc->ctx = NULL;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Bind @p address and start the HTTP/2 worker pool.
 *
 * A non-loopback address without a certificate is refused.
 *
 * @param[in,out] desc    Listen descriptor
 * @param[in]     address Host and port
 * @return V_STATUS_SUCCESS, V_STATUS_CAPABILITY_DENIED, or another failure.
 */
static v_status_t conn_listen(vti_desc_t *desc, const char *address)
{
    struct connect_pool *pool;
    SSL_CTX *ctx;
    int bad;
    int fd;
    v_status_t st;

    vtrace_enter();
    if (desc == NULL || address == NULL || address[0] == '\0') {
        vtrace_exit();
        return V_STATUS_INVALID_PARAMETER;
    }
    bad = 0;
    ctx = load_tls(&bad);
    if (bad != 0) {
        vlog_error("connect tls certificate or key is unreadable");
        vtrace_exit();
        return V_STATUS_FAILURE;
    }
    if (ctx == NULL && vti_addr_loopback(address) == 0) {
        vlog_error("connect listen refused without tls");
        vtrace_exit();
        return V_STATUS_CAPABILITY_DENIED;
    }
    pool = vplatform_calloc(1, sizeof(*pool));
    if (pool == NULL) {
        SSL_CTX_free(ctx);
        vtrace_exit();
        return V_STATUS_NO_MEMORY;
    }
    pool->listen_fd = -1;
    pool->tls_ctx = ctx;
    fd = connect_bind_tcp(address, pool->bound, sizeof(pool->bound));
    if (fd < 0) {
        SSL_CTX_free(ctx);
        vplatform_free(pool);
        vtrace_exit();
        return V_STATUS_FAILURE;
    }
    st = connect_pool_start(pool, fd);
    if (st != V_STATUS_SUCCESS) {
        close(fd);
        SSL_CTX_free(ctx);
        vplatform_free(pool);
        vtrace_exit();
        return st;
    }
    desc->ctx = pool;
    vlog_info("connect listen %s", pool->bound);
    vtrace_exit();
    return V_STATUS_SUCCESS;
}

/**
 * @brief Accept is owned by the worker pool.
 *
 * @param[in]  desc   Listen descriptor
 * @param[out] client Unused
 * @return V_STATUS_NOT_IMPLEMENTED.
 */
static v_status_t conn_accept(vti_desc_t *desc, vti_desc_t **client)
{
    (void)desc;
    (void)client;
    return V_STATUS_NOT_IMPLEMENTED;
}

/**
 * @brief A Connect client is not part of this step.
 *
 * @param[in] desc    Descriptor
 * @param[in] address Address
 * @return V_STATUS_NOT_SUPPORTED.
 */
static v_status_t conn_connect(vti_desc_t *desc, const char *address)
{
    (void)desc;
    (void)address;
    return V_STATUS_NOT_SUPPORTED;
}

/**
 * @brief A Connect client call is not part of this step.
 *
 * @param[in]     desc Descriptor
 * @param[in,out] msg  Message
 * @return V_STATUS_NOT_SUPPORTED.
 */
static v_status_t conn_call(vti_desc_t *desc, vii_msg_t *msg)
{
    (void)desc;
    (void)msg;
    return V_STATUS_NOT_SUPPORTED;
}

const vti_ops_t vti_connect_ops = {
    .close = conn_close,
    .listen = conn_listen,
    .accept = conn_accept,
    .connect = conn_connect,
    .call = conn_call,
};

/**
 * @brief Bound address of a Connect listen descriptor.
 *
 * @param[in] desc Listen descriptor
 * @return Host and port, or NULL.
 */
const char *vti_connect_bound(vti_desc_t *desc)
{
    struct connect_pool *pool;

    if (desc == NULL || desc->ctx == NULL) {
        return NULL;
    }
    pool = desc->ctx;
    if (pool->bound[0] == '\0') {
        return NULL;
    }
    return pool->bound;
}
