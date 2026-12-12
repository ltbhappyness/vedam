/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "connect.h"

#include <nghttp2/nghttp2.h>
#include <openssl/ssl.h>

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

/**
 * @brief True when @p name equals @p text.
 *
 * @param[in] name Header name bytes
 * @param[in] nlen Length of @p name
 * @param[in] text Expected name
 * @return Non-zero when the bytes match.
 */
static int name_is(const uint8_t *name, size_t nlen, const char *text)
{
    size_t len;

    len = strlen(text);
    return nlen == len && memcmp(name, text, len) == 0;
}

/**
 * @brief Write @p len bytes. A TLS connection uses SSL_write.
 *
 * @param[in] w   Worker
 * @param[in] buf Bytes
 * @param[in] len Count
 * @return 0 on success, -1 on failure.
 */
static int write_all(struct connect_worker *w, const uint8_t *buf, size_t len)
{
    size_t off;

    off = 0;
    while (off < len) {
        ssize_t n;

        if (w->tls != NULL) {
            n = SSL_write((SSL *)w->tls, buf + off, (int)(len - off));
            if (n <= 0) {
                return -1;
            }
        } else {
            n = send(w->fd, buf + off, len - off, 0);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return -1;
            }
            if (n == 0) {
                return -1;
            }
        }
        off += (size_t)n;
    }
    return 0;
}

/**
 * @brief Read up to @p cap bytes.
 *
 * @param[in]  w   Worker
 * @param[out] buf Destination
 * @param[in]  cap Capacity
 * @return Byte count, 0 on close, or -1 on error.
 */
static ssize_t read_some(struct connect_worker *w, uint8_t *buf, size_t cap)
{
    ssize_t n;

    if (w->tls != NULL) {
        n = SSL_read((SSL *)w->tls, buf, (int)cap);
        if (n < 0) {
            return -1;
        }
        return n;
    }
    n = recv(w->fd, buf, cap, 0);
    if (n < 0 && errno == EINTR) {
        return recv(w->fd, buf, cap, 0);
    }
    return n;
}

/**
 * @brief Find the stream nghttp2 stored on @p id.
 *
 * @param[in] w  Worker
 * @param[in] id Stream id
 * @return Stream, or NULL.
 */
static struct connect_stream *stream_by_id(struct connect_worker *w, int32_t id)
{
    vuint32_t i;

    for (i = 0; i < w->stream_n; i++) {
        if (w->stream[i].used != 0 && w->stream[i].id == id) {
            return &w->stream[i];
        }
    }
    return NULL;
}

/**
 * @brief Claim an unused stream for @p id.
 *
 * @param[in,out] w  Worker
 * @param[in]     id Stream id
 * @return Stream, or NULL when none are free.
 */
static struct connect_stream *claim_stream(struct connect_worker *w, int32_t id)
{
    vuint32_t i;

    for (i = 0; i < w->stream_n; i++) {
        if (w->stream[i].used == 0) {
            memset(&w->stream[i], 0, sizeof(w->stream[i]));
            w->stream[i].used = 1;
            w->stream[i].id = id;
            return &w->stream[i];
        }
    }
    return NULL;
}

/**
 * @brief Copy the response body into the HTTP/2 DATA frame.
 */
static ssize_t data_read(nghttp2_session *session, int32_t stream_id, uint8_t *buf, size_t length,
                         uint32_t *data_flags, nghttp2_data_source *source, void *user_data)
{
    struct connect_stream *st;
    size_t left;
    size_t n;

    (void)session;
    (void)stream_id;
    (void)user_data;
    st = source->ptr;
    if (st->resp.out_off >= st->resp.out_len) {
        *data_flags |= NGHTTP2_DATA_FLAG_EOF;
        return 0;
    }
    left = st->resp.out_len - st->resp.out_off;
    n = left < length ? left : length;
    memcpy(buf, st->resp.out + st->resp.out_off, n);
    st->resp.out_off += n;
    if (st->resp.out_off >= st->resp.out_len) {
        *data_flags |= NGHTTP2_DATA_FLAG_EOF;
    }
    return (ssize_t)n;
}

static int on_begin_headers(nghttp2_session *session, const nghttp2_frame *frame, void *user_data)
{
    struct connect_worker *w = user_data;
    struct connect_stream *st;

    if (frame->hd.type != NGHTTP2_HEADERS || frame->headers.cat != NGHTTP2_HCAT_REQUEST) {
        return 0;
    }
    st = claim_stream(w, frame->hd.stream_id);
    if (st == NULL) {
        nghttp2_submit_rst_stream(session, NGHTTP2_FLAG_NONE, frame->hd.stream_id,
                                  NGHTTP2_REFUSED_STREAM);
        return 0;
    }
    nghttp2_session_set_stream_user_data(session, frame->hd.stream_id, st);
    return 0;
}

static int on_header(nghttp2_session *session, const nghttp2_frame *frame, const uint8_t *name,
                     size_t namelen, const uint8_t *value, size_t valuelen, uint8_t flags,
                     void *user_data)
{
    struct connect_stream *st;

    (void)flags;
    (void)user_data;
    if (frame->hd.type != NGHTTP2_HEADERS) {
        return 0;
    }
    st = nghttp2_session_get_stream_user_data(session, frame->hd.stream_id);
    if (st == NULL) {
        return 0;
    }
    if (name_is(name, namelen, ":method") != 0 && name_is(value, valuelen, "POST") != 0) {
        st->req.is_post = 1;
    } else if (name_is(name, namelen, ":path") != 0) {
        if (valuelen == 0 || valuelen >= sizeof(st->req.path)) {
            st->req.path[0] = '\0';
        } else {
            memcpy(st->req.path, value, valuelen);
            st->req.path[valuelen] = '\0';
        }
    } else if (name_is(name, namelen, "content-type") != 0 &&
               name_is(value, valuelen, "application/proto") != 0) {
        st->req.ct_proto = 1;
    } else if (name_is(name, namelen, "connect-protocol-version") != 0 &&
               name_is(value, valuelen, "1") == 0) {
        st->req.bad_version = 1;
    } else if (name_is(name, namelen, "content-encoding") != 0 &&
               name_is(value, valuelen, "identity") == 0) {
        st->req.bad_encoding = 1;
    }
    return 0;
}

static int on_data(nghttp2_session *session, uint8_t flags, int32_t stream_id, const uint8_t *data,
                   size_t len, void *user_data)
{
    struct connect_stream *st;

    (void)flags;
    (void)user_data;
    st = nghttp2_session_get_stream_user_data(session, stream_id);
    if (st == NULL || st->req.too_large != 0) {
        return 0;
    }
    if (st->req.body_len + len > sizeof(st->req.body)) {
        st->req.too_large = 1;
        return 0;
    }
    memcpy(st->req.body + st->req.body_len, data, len);
    st->req.body_len += len;
    return 0;
}

static int on_frame(nghttp2_session *session, const nghttp2_frame *frame, void *user_data)
{
    struct connect_worker *w = user_data;
    struct connect_stream *st;
    nghttp2_nv hdr[5];
    nghttp2_data_provider provider;
    int n;
    int rc;

    if ((frame->hd.flags & NGHTTP2_FLAG_END_STREAM) == 0) {
        return 0;
    }
    if (frame->hd.type != NGHTTP2_HEADERS && frame->hd.type != NGHTTP2_DATA) {
        return 0;
    }
    st = nghttp2_session_get_stream_user_data(session, frame->hd.stream_id);
    if (st == NULL) {
        return 0;
    }
    connect_serve(&st->req, &st->resp, &w->mem);
    snprintf(st->status_text, sizeof(st->status_text), "%d", st->resp.http_status);
    snprintf(st->length_text, sizeof(st->length_text), "%zu", st->resp.out_len);
    n = 0;
    hdr[n].name = (uint8_t *)":status";
    hdr[n].namelen = 7;
    hdr[n].value = (uint8_t *)st->status_text;
    hdr[n].valuelen = strlen(st->status_text);
    hdr[n].flags = NGHTTP2_NV_FLAG_NONE;
    n++;
    if (st->resp.content_type != NULL) {
        hdr[n].name = (uint8_t *)"content-type";
        hdr[n].namelen = 12;
        hdr[n].value = (uint8_t *)st->resp.content_type;
        hdr[n].valuelen = strlen(st->resp.content_type);
        hdr[n].flags = NGHTTP2_NV_FLAG_NONE;
        n++;
    }
    hdr[n].name = (uint8_t *)"content-length";
    hdr[n].namelen = 14;
    hdr[n].value = (uint8_t *)st->length_text;
    hdr[n].valuelen = strlen(st->length_text);
    hdr[n].flags = NGHTTP2_NV_FLAG_NONE;
    n++;
    if (st->resp.extra_name != NULL && st->resp.extra_value != NULL) {
        hdr[n].name = (uint8_t *)st->resp.extra_name;
        hdr[n].namelen = strlen(st->resp.extra_name);
        hdr[n].value = (uint8_t *)st->resp.extra_value;
        hdr[n].valuelen = strlen(st->resp.extra_value);
        hdr[n].flags = NGHTTP2_NV_FLAG_NONE;
        n++;
    }
    if (st->resp.out_len == 0) {
        rc = nghttp2_submit_response(session, frame->hd.stream_id, hdr, (size_t)n, NULL);
    } else {
        memset(&provider, 0, sizeof(provider));
        provider.source.ptr = st;
        provider.read_callback = data_read;
        rc = nghttp2_submit_response(session, frame->hd.stream_id, hdr, (size_t)n, &provider);
    }
    return rc == 0 ? 0 : NGHTTP2_ERR_CALLBACK_FAILURE;
}

static int on_stream_close(nghttp2_session *session, int32_t stream_id, uint32_t error_code,
                           void *user_data)
{
    struct connect_worker *w = user_data;
    struct connect_stream *st;

    (void)session;
    (void)error_code;
    st = stream_by_id(w, stream_id);
    if (st != NULL) {
        st->used = 0;
    }
    return 0;
}

/**
 * @brief Send every pending HTTP/2 byte.
 *
 * @param[in,out] w       Worker
 * @param[in]     session Session
 * @return 0 on success, -1 on a write error.
 */
static int send_pending(struct connect_worker *w, nghttp2_session *session)
{
    const uint8_t *data;
    ssize_t n;

    for (;;) {
        n = nghttp2_session_mem_send(session, &data);
        if (n == 0) {
            return 0;
        }
        if (n < 0) {
            return -1;
        }
        if (write_all(w, data, (size_t)n) != 0) {
            return -1;
        }
    }
}

/**
 * @brief Accept TLS when the listener has a certificate. Require ALPN h2.
 *
 * @param[in,out] w Worker. fd is the accepted socket.
 * @return 0 when plaintext or h2 is ready, -1 when the handshake failed.
 */
static int tls_accept(struct connect_worker *w)
{
    SSL *ssl;
    const unsigned char *proto;
    unsigned int proto_len;
    int rc;

    if (w->pool->tls_ctx == NULL) {
        return 0;
    }
    ssl = SSL_new((SSL_CTX *)w->pool->tls_ctx);
    if (ssl == NULL) {
        return -1;
    }
    {
        struct timeval tv;

        tv.tv_sec = 5;
        tv.tv_usec = 0;
        (void)setsockopt(w->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        (void)setsockopt(w->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    }
    SSL_set_fd(ssl, w->fd);
    rc = SSL_accept(ssl);
    if (rc != 1) {
        SSL_free(ssl);
        return -1;
    }
    SSL_get0_alpn_selected(ssl, &proto, &proto_len);
    if (proto_len != 2 || memcmp(proto, "h2", 2) != 0) {
        SSL_free(ssl);
        return -1;
    }
    w->tls = ssl;
    return 0;
}

/**
 * @brief Serve one accepted connection as HTTP/2, then close it.
 *
 * @param[in,out] w Worker. fd is the connection.
 */
void connect_h2_run(struct connect_worker *w)
{
    nghttp2_session_callbacks *cbs;
    nghttp2_session *session;
    nghttp2_settings_entry iv;
    uint8_t magic[NGHTTP2_CLIENT_MAGIC_LEN];
    size_t got;
    vuint32_t i;
    static const char gone[] =
        "HTTP/1.1 505 HTTP Version Not Supported\r\ncontent-length: 0\r\nconnection: close\r\n\r\n";

    if (w == NULL || w->fd < 0) {
        return;
    }
    if (tls_accept(w) != 0) {
        goto out_close;
    }
    got = 0;
    while (got < sizeof(magic)) {
        struct pollfd pfd;
        ssize_t n;
        int pr;

        pfd.fd = w->fd;
        pfd.events = POLLIN;
        pr = poll(&pfd, 1, 5000);
        if (pr <= 0) {
            goto out_close;
        }
        n = read_some(w, magic + got, sizeof(magic) - got);
        if (n <= 0) {
            goto out_close;
        }
        got += (size_t)n;
    }
    if (memcmp(magic, NGHTTP2_CLIENT_MAGIC, sizeof(magic)) != 0) {
        (void)write_all(w, (const uint8_t *)gone, sizeof(gone) - 1);
        goto out_close;
    }
    if (nghttp2_session_callbacks_new(&cbs) != 0) {
        goto out_close;
    }
    nghttp2_session_callbacks_set_on_begin_headers_callback(cbs, on_begin_headers);
    nghttp2_session_callbacks_set_on_header_callback(cbs, on_header);
    nghttp2_session_callbacks_set_on_data_chunk_recv_callback(cbs, on_data);
    nghttp2_session_callbacks_set_on_frame_recv_callback(cbs, on_frame);
    nghttp2_session_callbacks_set_on_stream_close_callback(cbs, on_stream_close);
    if (nghttp2_session_server_new(&session, cbs, w) != 0) {
        nghttp2_session_callbacks_del(cbs);
        goto out_close;
    }
    nghttp2_session_callbacks_del(cbs);
    if (nghttp2_session_mem_recv(session, magic, sizeof(magic)) < 0) {
        nghttp2_session_del(session);
        goto out_close;
    }
    iv.settings_id = NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS;
    iv.value = w->stream_n;
    nghttp2_submit_settings(session, NGHTTP2_FLAG_NONE, &iv, 1);
    for (;;) {
        struct pollfd pfd[2];
        ssize_t n;
        int pr;

        if (send_pending(w, session) != 0) {
            break;
        }
        if (nghttp2_session_want_read(session) == 0 && nghttp2_session_want_write(session) == 0) {
            break;
        }
        if (atomic_load_explicit(&w->pool->stop, memory_order_acquire) != 0) {
            break;
        }
        pfd[0].fd = w->fd;
        pfd[0].events = POLLIN;
        pfd[1].fd = vplatform_wake_fd(w->pool->wake);
        pfd[1].events = POLLIN;
        pr = poll(pfd, 2, 1000);
        if (atomic_load_explicit(&w->pool->stop, memory_order_acquire) != 0) {
            break;
        }
        if ((pfd[1].revents & POLLIN) != 0) {
            break;
        }
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if ((pfd[0].revents & POLLIN) == 0) {
            continue;
        }
        n = read_some(w, w->rx, sizeof(w->rx));
        if (n <= 0) {
            break;
        }
        if (nghttp2_session_mem_recv(session, w->rx, (size_t)n) < 0) {
            break;
        }
    }
    nghttp2_session_del(session);

out_close:
    for (i = 0; i < w->stream_n; i++) {
        w->stream[i].used = 0;
    }
    if (w->tls != NULL) {
        SSL_free((SSL *)w->tls);
        w->tls = NULL;
    }
    if (w->fd >= 0) {
        close(w->fd);
        w->fd = -1;
    }
}
