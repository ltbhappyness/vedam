/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VTA_CONNECT_CONNECT_H
#define VTA_CONNECT_CONNECT_H

#include "platform/thread.h"
#include "platform/wait.h"
#include "vti/codec.h"

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

struct connect_req {
    uint8_t is_post;
    uint8_t ct_proto;
    uint8_t bad_version;
    uint8_t bad_encoding;
    uint8_t too_large;
    char path[VTI_CODEC_PATH_MAX];
    size_t body_len;
    uint8_t body[VTI_CODEC_BUF_SIZE];
};

struct connect_resp {
    int http_status;
    /* Static strings, or NULL when the header is absent. */
    const char *content_type;
    const char *extra_name;
    const char *extra_value;
    size_t out_len;
    size_t out_off;
    uint8_t out[VTI_CODEC_BUF_SIZE];
};

struct connect_stream {
    int32_t id;
    int used;
    struct connect_req req;
    struct connect_resp resp;
    /* Decimal :status and content-length, kept until the response is sent. */
    char status_text[8];
    char length_text[16];
};

struct connect_pool;

struct connect_worker {
    struct connect_pool *pool;
    vplatform_thread_t thread;
    /* Handoff of fd, and stop. Not the pool wake. */
    struct vplatform_wake *wake;
    _Atomic int busy;
    int fd;
    /* TLS connection, or NULL on plaintext. */
    void *tls;
    struct vti_codec_mem mem;
    uint8_t rx[16384];
    vuint32_t stream_n;
    struct connect_stream *stream;
};

struct connect_pool {
    int listen_fd;
    _Atomic int stop;
    struct vplatform_wake *wake;
    vplatform_thread_t listen_thread;
    vuint32_t worker_n;
    struct connect_worker *worker;
    char bound[128];
    /* TLS context for the listener, or NULL on plaintext. */
    void *tls_ctx;
};

void connect_serve(const struct connect_req *req, struct connect_resp *resp,
                   struct vti_codec_mem *mem);
int connect_write_all(struct connect_worker *w, const uint8_t *buf, size_t len);
ssize_t connect_read_some(struct connect_worker *w, uint8_t *buf, size_t cap);
void connect_h2_run(struct connect_worker *w);

/**
 * @brief Serve HTTP/1.1 Connect requests that already started in @p prefix.
 *
 * Keeps the socket open for another request when the client asks to stay.
 * Closes the exchange on Connection: close or on an error. The caller closes
 * the socket.
 *
 * @param[in,out] w          Worker. fd is the accepted socket.
 * @param[in]     prefix     Bytes already read from the socket.
 * @param[in]     prefix_len Count of @p prefix.
 * @return 0 when the exchange finished, -1 on an error.
 */
int connect_h1_run(struct connect_worker *w, const uint8_t *prefix, size_t prefix_len);
int connect_bind_tcp(const char *address, char *bound, size_t bound_cap);
v_status_t connect_pool_start(struct connect_pool *pool, int listen_fd);
void connect_pool_stop(struct connect_pool *pool);

#endif /* VTA_CONNECT_CONNECT_H */
