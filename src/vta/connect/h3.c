/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "connect.h"

#include "core/node.h"
#include "platform/memory.h"
#include "platform/thread.h"
#include "util/log.h"
#include "util/trace.h"
#include "vti/addr.h"
#include "vti/connect.h"

#include <nghttp3/nghttp3.h>
#include <ngtcp2/ngtcp2.h>
#include <ngtcp2/ngtcp2_crypto.h>
#include <ngtcp2/ngtcp2_crypto_gnutls.h>

#include <gnutls/gnutls.h>

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

enum { H3_TX_CAP = 65536, H3_RX_CAP = 65536, H3_CID_CAP = 8, H3_VEC_CAP = 16 };

struct h3_stream {
    int used;
    int served;
    int64_t id;
    struct connect_req req;
    struct connect_resp resp;
    char status_text[8];
    char length_text[16];
};

struct h3_slot {
    int used;
    /* Set when a random read fails. The connection is deleted before a send. */
    int rand_failed;
    ngtcp2_conn *qconn;
    nghttp3_conn *http;
    gnutls_session_t session;
    ngtcp2_crypto_conn_ref conn_ref;
    struct sockaddr_storage remote;
    socklen_t remote_len;
    int handshake_done;
    vuint32_t stream_n;
    struct h3_stream *stream;
    struct vti_codec_mem mem;
};

struct h3_pool {
    int fd;
    _Atomic int stop;
    struct vplatform_wake *wake;
    vplatform_thread_t thread;
    vuint32_t slot_n;
    struct h3_slot *slot;
    char bound[128];
    struct sockaddr_storage local;
    socklen_t local_len;
    gnutls_certificate_credentials_t creds;
    int want_client_cert;
    uint8_t tx[H3_TX_CAP];
};

/**
 * @brief Monotonic timestamp in the unit the QUIC library uses.
 *
 * @return Nanoseconds since an arbitrary epoch.
 */
static ngtcp2_tstamp now_ts(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (ngtcp2_tstamp)ts.tv_sec * NGTCP2_SECONDS + (ngtcp2_tstamp)ts.tv_nsec;
}

/**
 * @brief Fill @p dest with random bytes.
 *
 * @param[out] dest    Buffer
 * @param[in]  destlen Count
 * @return 0 on success, -1 when the kernel does not supply bytes.
 */
static int fill_random(uint8_t *dest, size_t destlen)
{
    while (destlen > 0) {
        ssize_t n;

        n = getrandom(dest, destlen, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        dest += n;
        destlen -= (size_t)n;
    }
    return 0;
}

/**
 * @brief Fill @p dest from the kernel, or mark the connection failed.
 *
 * A failed read does not invent bytes. The caller deletes the connection
 * before a packet is sent.
 *
 * @param[out] dest    Buffer
 * @param[in]  destlen Count
 * @param[in]  ctx     Holds the connection slot
 */
static void on_rand(uint8_t *dest, size_t destlen, const ngtcp2_rand_ctx *ctx)
{
    struct h3_slot *slot;

    if (ctx == NULL || ctx->native_handle == NULL) {
        return;
    }
    slot = ctx->native_handle;
    if (fill_random(dest, destlen) != 0) {
        slot->rand_failed = 1;
    }
}

/**
 * @brief Supply a new source connection id.
 *
 * @param[in]  conn    Connection
 * @param[out] cid     New id
 * @param[out] token   Stateless reset token
 * @param[in]  cidlen  Required id length
 * @param[in]  user_data Unused
 * @return 0, or NGTCP2_ERR_CALLBACK_FAILURE.
 */
static int on_get_cid(ngtcp2_conn *conn, ngtcp2_cid *cid, uint8_t *token, size_t cidlen,
                      void *user_data)
{
    struct h3_slot *slot = user_data;

    (void)conn;
    if (slot == NULL || cidlen > NGTCP2_MAX_CIDLEN || fill_random(cid->data, cidlen) != 0 ||
        fill_random(token, NGTCP2_STATELESS_RESET_TOKENLEN) != 0) {
        if (slot != NULL) {
            slot->rand_failed = 1;
        }
        return NGTCP2_ERR_CALLBACK_FAILURE;
    }
    cid->datalen = cidlen;
    return 0;
}

/**
 * @brief Return the QUIC connection stored on the TLS handle.
 *
 * @param[in] ref Reference installed on the TLS session
 * @return The connection.
 */
static ngtcp2_conn *slot_get_conn(ngtcp2_crypto_conn_ref *ref)
{
    struct h3_slot *slot = ref->user_data;

    return slot->qconn;
}

/**
 * @brief True when @p got equals @p text.
 *
 * @param[in] got  Bytes
 * @param[in] n    Length of @p got
 * @param[in] text Expected text
 * @return Non-zero when the bytes match.
 */
static int text_is(const uint8_t *got, size_t n, const char *text)
{
    size_t tlen;

    tlen = strlen(text);
    return n == tlen && memcmp(got, text, tlen) == 0;
}

/**
 * @brief Find the stream @p id on @p slot.
 *
 * @param[in] slot Connection
 * @param[in] id   Stream id
 * @return Stream, or NULL.
 */
static struct h3_stream *stream_by_id(struct h3_slot *slot, int64_t id)
{
    vuint32_t i;

    for (i = 0; i < slot->stream_n; i++) {
        if (slot->stream[i].used != 0 && slot->stream[i].id == id) {
            return &slot->stream[i];
        }
    }
    return NULL;
}

/**
 * @brief Claim an unused stream for @p id.
 *
 * @param[in,out] slot Connection
 * @param[in]     id   Stream id
 * @return Stream, or NULL when none are free.
 */
static struct h3_stream *claim_stream(struct h3_slot *slot, int64_t id)
{
    vuint32_t i;
    struct h3_stream *st;

    st = stream_by_id(slot, id);
    if (st != NULL) {
        return st;
    }
    for (i = 0; i < slot->stream_n; i++) {
        if (slot->stream[i].used == 0) {
            memset(&slot->stream[i], 0, sizeof(slot->stream[i]));
            slot->stream[i].used = 1;
            slot->stream[i].id = id;
            return &slot->stream[i];
        }
    }
    return NULL;
}

/**
 * @brief Record one request header.
 *
 * @param[in] conn             HTTP connection
 * @param[in] stream_id        Stream
 * @param[in] token            Unused token
 * @param[in] name             Header name
 * @param[in] value            Header value
 * @param[in] flags            Unused
 * @param[in] conn_user_data   Unused
 * @param[in] stream_user_data Stream
 * @return 0.
 */
static int on_recv_header(nghttp3_conn *conn, int64_t stream_id, int32_t token, nghttp3_rcbuf *name,
                          nghttp3_rcbuf *value, uint8_t flags, void *conn_user_data,
                          void *stream_user_data)
{
    struct h3_stream *st = stream_user_data;
    nghttp3_vec n;
    nghttp3_vec v;

    (void)conn;
    (void)stream_id;
    (void)token;
    (void)flags;
    (void)conn_user_data;
    if (st == NULL) {
        return 0;
    }
    n = nghttp3_rcbuf_get_buf(name);
    v = nghttp3_rcbuf_get_buf(value);
    if (text_is(n.base, n.len, ":method") != 0 && text_is(v.base, v.len, "POST") != 0) {
        st->req.is_post = 1;
    } else if (text_is(n.base, n.len, ":path") != 0) {
        if (v.len > 0 && v.len < sizeof(st->req.path)) {
            memcpy(st->req.path, v.base, v.len);
            st->req.path[v.len] = '\0';
        }
    } else if (text_is(n.base, n.len, "content-type") != 0 &&
               text_is(v.base, v.len, "application/proto") != 0) {
        st->req.ct_proto = 1;
    } else if (text_is(n.base, n.len, "connect-protocol-version") != 0 &&
               text_is(v.base, v.len, "1") == 0) {
        st->req.bad_version = 1;
    } else if (text_is(n.base, n.len, "content-encoding") != 0 &&
               text_is(v.base, v.len, "identity") == 0) {
        st->req.bad_encoding = 1;
    }
    return 0;
}

/**
 * @brief Append request body bytes.
 *
 * @param[in] conn             HTTP connection
 * @param[in] stream_id        Stream
 * @param[in] data             Body bytes
 * @param[in] datalen          Count
 * @param[in] conn_user_data   Connection
 * @param[in] stream_user_data Stream
 * @return 0.
 */
static int on_recv_data(nghttp3_conn *conn, int64_t stream_id, const uint8_t *data, size_t datalen,
                        void *conn_user_data, void *stream_user_data)
{
    struct h3_slot *slot = conn_user_data;
    struct h3_stream *st = stream_user_data;

    (void)conn;
    if (st == NULL || st->req.too_large != 0) {
        return 0;
    }
    if (st->req.body_len + datalen > sizeof(st->req.body)) {
        st->req.too_large = 1;
    } else if (datalen > 0) {
        memcpy(st->req.body + st->req.body_len, data, datalen);
        st->req.body_len += datalen;
    }
    ngtcp2_conn_extend_max_stream_offset(slot->qconn, stream_id, datalen);
    ngtcp2_conn_extend_max_offset(slot->qconn, datalen);
    return 0;
}

/**
 * @brief Extend flow control for bytes the HTTP library consumed.
 *
 * @param[in] conn           HTTP connection
 * @param[in] stream_id      Stream
 * @param[in] consumed       Byte count
 * @param[in] conn_user_data Connection
 * @param[in] stream_user_data Unused
 * @return 0.
 */
static int on_deferred(nghttp3_conn *conn, int64_t stream_id, size_t consumed, void *conn_user_data,
                       void *stream_user_data)
{
    struct h3_slot *slot = conn_user_data;

    (void)conn;
    (void)stream_user_data;
    ngtcp2_conn_extend_max_stream_offset(slot->qconn, stream_id, consumed);
    ngtcp2_conn_extend_max_offset(slot->qconn, consumed);
    return 0;
}

/**
 * @brief Provide the response body.
 *
 * @param[in]  conn             HTTP connection
 * @param[in]  stream_id        Stream
 * @param[out] vec              Destination
 * @param[in]  veccnt           Capacity of @p vec
 * @param[out] pflags           Set to end the stream
 * @param[in]  conn_user_data   Unused
 * @param[in]  stream_user_data Stream
 * @return The number of vectors filled.
 */
static nghttp3_ssize read_body(nghttp3_conn *conn, int64_t stream_id, nghttp3_vec *vec,
                               size_t veccnt, uint32_t *pflags, void *conn_user_data,
                               void *stream_user_data)
{
    struct h3_stream *st = stream_user_data;
    size_t left;

    (void)conn;
    (void)stream_id;
    (void)conn_user_data;
    if (st == NULL || veccnt == 0) {
        *pflags |= NGHTTP3_DATA_FLAG_EOF;
        return 0;
    }
    left = st->resp.out_len - st->resp.out_off;
    if (left == 0) {
        *pflags |= NGHTTP3_DATA_FLAG_EOF;
        return 0;
    }
    vec[0].base = st->resp.out + st->resp.out_off;
    vec[0].len = left;
    st->resp.out_off = st->resp.out_len;
    *pflags |= NGHTTP3_DATA_FLAG_EOF;
    return 1;
}

/**
 * @brief Serve the request once and submit the response.
 *
 * @param[in,out] slot Connection
 * @param[in,out] st   Stream
 * @return 0, or NGHTTP3_ERR_CALLBACK_FAILURE.
 */
static int finish_req(struct h3_slot *slot, struct h3_stream *st)
{
    nghttp3_nv hdr[5];
    nghttp3_data_reader reader;
    size_t n = 0;

    if (st == NULL || st->served != 0) {
        return 0;
    }
    st->served = 1;
    connect_serve(&st->req, &st->resp, &slot->mem);
    snprintf(st->status_text, sizeof(st->status_text), "%d", st->resp.http_status);
    snprintf(st->length_text, sizeof(st->length_text), "%zu", st->resp.out_len);
    hdr[n].name = (uint8_t *)":status";
    hdr[n].namelen = 7;
    hdr[n].value = (uint8_t *)st->status_text;
    hdr[n].valuelen = strlen(st->status_text);
    hdr[n].flags = NGHTTP3_NV_FLAG_NONE;
    n++;
    if (st->resp.content_type != NULL) {
        hdr[n].name = (uint8_t *)"content-type";
        hdr[n].namelen = 12;
        hdr[n].value = (uint8_t *)st->resp.content_type;
        hdr[n].valuelen = strlen(st->resp.content_type);
        hdr[n].flags = NGHTTP3_NV_FLAG_NONE;
        n++;
    }
    hdr[n].name = (uint8_t *)"content-length";
    hdr[n].namelen = 14;
    hdr[n].value = (uint8_t *)st->length_text;
    hdr[n].valuelen = strlen(st->length_text);
    hdr[n].flags = NGHTTP3_NV_FLAG_NONE;
    n++;
    if (st->resp.extra_name != NULL && st->resp.extra_value != NULL) {
        hdr[n].name = (uint8_t *)st->resp.extra_name;
        hdr[n].namelen = strlen(st->resp.extra_name);
        hdr[n].value = (uint8_t *)st->resp.extra_value;
        hdr[n].valuelen = strlen(st->resp.extra_value);
        hdr[n].flags = NGHTTP3_NV_FLAG_NONE;
        n++;
    }
    if (st->resp.out_len == 0) {
        if (nghttp3_conn_submit_response(slot->http, st->id, hdr, n, NULL) != 0) {
            return NGHTTP3_ERR_CALLBACK_FAILURE;
        }
        return 0;
    }
    reader.read_data = read_body;
    if (nghttp3_conn_submit_response(slot->http, st->id, hdr, n, &reader) != 0) {
        return NGHTTP3_ERR_CALLBACK_FAILURE;
    }
    return 0;
}

/**
 * @brief Claim a stream when a header block starts.
 *
 * @param[in] conn           HTTP connection
 * @param[in] stream_id      Stream
 * @param[in] conn_user_data Connection
 * @param[in] stream_user_data Unused
 * @return 0, or NGHTTP3_ERR_CALLBACK_FAILURE when no stream is free.
 */
static int on_begin_headers(nghttp3_conn *conn, int64_t stream_id, void *conn_user_data,
                            void *stream_user_data)
{
    struct h3_slot *slot = conn_user_data;
    struct h3_stream *st;

    (void)stream_user_data;
    st = claim_stream(slot, stream_id);
    if (st == NULL) {
        return NGHTTP3_ERR_CALLBACK_FAILURE;
    }
    if (nghttp3_conn_set_stream_user_data(conn, stream_id, st) != 0) {
        return NGHTTP3_ERR_CALLBACK_FAILURE;
    }
    return 0;
}

/**
 * @brief Serve the request when the header block ends the stream.
 *
 * @param[in] conn             HTTP connection
 * @param[in] stream_id        Stream
 * @param[in] fin              Non-zero when the stream ends here
 * @param[in] conn_user_data   Connection
 * @param[in] stream_user_data Stream
 * @return The serve status.
 */
static int on_end_headers(nghttp3_conn *conn, int64_t stream_id, int fin, void *conn_user_data,
                          void *stream_user_data)
{
    (void)conn;
    (void)stream_id;
    if (fin == 0) {
        return 0;
    }
    return finish_req(conn_user_data, stream_user_data);
}

/**
 * @brief Serve the request when the body ends.
 *
 * @param[in] conn             HTTP connection
 * @param[in] stream_id        Stream
 * @param[in] conn_user_data   Connection
 * @param[in] stream_user_data Stream
 * @return The serve status.
 */
static int on_end_stream(nghttp3_conn *conn, int64_t stream_id, void *conn_user_data,
                         void *stream_user_data)
{
    (void)conn;
    (void)stream_id;
    return finish_req(conn_user_data, stream_user_data);
}

/**
 * @brief Release a stream after it closes.
 *
 * @param[in] conn             HTTP connection
 * @param[in] stream_id        Stream
 * @param[in] app_error_code   Unused
 * @param[in] conn_user_data   Connection
 * @param[in] stream_user_data Unused
 * @return 0.
 */
static int on_stream_close(nghttp3_conn *conn, int64_t stream_id, uint64_t app_error_code,
                           void *conn_user_data, void *stream_user_data)
{
    struct h3_slot *slot = conn_user_data;
    struct h3_stream *st;

    (void)conn;
    (void)app_error_code;
    (void)stream_user_data;
    st = stream_by_id(slot, stream_id);
    if (st != NULL) {
        st->used = 0;
    }
    return 0;
}

/**
 * @brief Pass acknowledged HTTP bytes back to the HTTP library.
 *
 * @param[in] conn      QUIC connection
 * @param[in] stream_id Stream
 * @param[in] offset    Unused
 * @param[in] datalen   Acknowledged count
 * @param[in] user_data Connection
 * @param[in] stream_user_data Unused
 * @return 0, or NGTCP2_ERR_CALLBACK_FAILURE.
 */
static int on_acked(ngtcp2_conn *conn, int64_t stream_id, uint64_t offset, uint64_t datalen,
                    void *user_data, void *stream_user_data)
{
    struct h3_slot *slot = user_data;

    (void)conn;
    (void)offset;
    (void)stream_user_data;
    if (slot->http == NULL) {
        return 0;
    }
    if (nghttp3_conn_add_ack_offset(slot->http, stream_id, datalen) != 0) {
        return NGTCP2_ERR_CALLBACK_FAILURE;
    }
    return 0;
}

/**
 * @brief Feed a QUIC stream into the HTTP library.
 *
 * @param[in] conn      QUIC connection
 * @param[in] flags     Stream flags
 * @param[in] stream_id Stream
 * @param[in] offset    Unused
 * @param[in] data      Bytes
 * @param[in] datalen   Count
 * @param[in] user_data Connection
 * @param[in] stream_user_data Unused
 * @return 0, or NGTCP2_ERR_CALLBACK_FAILURE.
 */
static int on_stream_data(ngtcp2_conn *conn, uint32_t flags, int64_t stream_id, uint64_t offset,
                          const uint8_t *data, size_t datalen, void *user_data,
                          void *stream_user_data)
{
    struct h3_slot *slot = user_data;
    nghttp3_ssize nread;
    int fin;

    (void)offset;
    (void)stream_user_data;
    if (slot->http == NULL) {
        return 0;
    }
    fin = (flags & NGTCP2_STREAM_DATA_FLAG_FIN) != 0 ? 1 : 0;
    nread = nghttp3_conn_read_stream(slot->http, stream_id, data, datalen, fin);
    if (nread < 0) {
        return NGTCP2_ERR_CALLBACK_FAILURE;
    }
    ngtcp2_conn_extend_max_stream_offset(conn, stream_id, (uint64_t)nread);
    ngtcp2_conn_extend_max_offset(conn, (uint64_t)nread);
    return 0;
}

/**
 * @brief Open the HTTP control streams after the handshake.
 *
 * @param[in] conn      QUIC connection
 * @param[in] user_data Connection
 * @return 0, or NGTCP2_ERR_CALLBACK_FAILURE.
 */
static int on_handshake(ngtcp2_conn *conn, void *user_data)
{
    struct h3_slot *slot = user_data;
    int64_t ctrl;
    int64_t enc;
    int64_t dec;

    if (ngtcp2_conn_open_uni_stream(conn, &ctrl, NULL) != 0 ||
        ngtcp2_conn_open_uni_stream(conn, &enc, NULL) != 0 ||
        ngtcp2_conn_open_uni_stream(conn, &dec, NULL) != 0) {
        return NGTCP2_ERR_CALLBACK_FAILURE;
    }
    if (nghttp3_conn_bind_control_stream(slot->http, ctrl) != 0 ||
        nghttp3_conn_bind_qpack_streams(slot->http, enc, dec) != 0) {
        return NGTCP2_ERR_CALLBACK_FAILURE;
    }
    slot->handshake_done = 1;
    return 0;
}

/**
 * @brief Fill the QUIC callback table.
 *
 * @param[out] cb Callbacks
 */
static void fill_quic_cb(ngtcp2_callbacks *cb)
{
    memset(cb, 0, sizeof(*cb));
    cb->recv_client_initial = ngtcp2_crypto_recv_client_initial_cb;
    cb->recv_crypto_data = ngtcp2_crypto_recv_crypto_data_cb;
    cb->handshake_completed = on_handshake;
    cb->encrypt = ngtcp2_crypto_encrypt_cb;
    cb->decrypt = ngtcp2_crypto_decrypt_cb;
    cb->hp_mask = ngtcp2_crypto_hp_mask_cb;
    cb->recv_stream_data = on_stream_data;
    cb->acked_stream_data_offset = on_acked;
    cb->rand = on_rand;
    cb->get_new_connection_id = on_get_cid;
    cb->update_key = ngtcp2_crypto_update_key_cb;
    cb->delete_crypto_aead_ctx = ngtcp2_crypto_delete_crypto_aead_ctx_cb;
    cb->delete_crypto_cipher_ctx = ngtcp2_crypto_delete_crypto_cipher_ctx_cb;
    cb->get_path_challenge_data = ngtcp2_crypto_get_path_challenge_data_cb;
    cb->version_negotiation = ngtcp2_crypto_version_negotiation_cb;
}

/**
 * @brief Fill the HTTP callback table.
 *
 * @param[out] cb Callbacks
 */
static void fill_http_cb(nghttp3_callbacks *cb)
{
    memset(cb, 0, sizeof(*cb));
    cb->stream_close = on_stream_close;
    cb->recv_data = on_recv_data;
    cb->deferred_consume = on_deferred;
    cb->begin_headers = on_begin_headers;
    cb->recv_header = on_recv_header;
    cb->end_headers = on_end_headers;
    cb->end_stream = on_end_stream;
}

/**
 * @brief Free one QUIC connection and its TLS session.
 *
 * @param[in,out] slot Connection
 */
static void slot_clear(struct h3_slot *slot)
{
    vuint32_t i;

    if (slot->http != NULL) {
        nghttp3_conn_del(slot->http);
        slot->http = NULL;
    }
    if (slot->qconn != NULL) {
        ngtcp2_conn_del(slot->qconn);
        slot->qconn = NULL;
    }
    if (slot->session != NULL) {
        gnutls_deinit(slot->session);
        slot->session = NULL;
    }
    for (i = 0; i < slot->stream_n; i++) {
        slot->stream[i].used = 0;
    }
    slot->handshake_done = 0;
    slot->rand_failed = 0;
    slot->used = 0;
}

/**
 * @brief Build a server TLS session on @p slot.
 *
 * @param[in,out] slot Connection
 * @param[in]     pool Listener credentials
 * @return 0 on success, -1 on failure.
 */
static int slot_tls(struct h3_slot *slot, struct h3_pool *pool)
{
    static unsigned char alpn_name[] = {'h', '3'};
    gnutls_datum_t alpn;
    const char *prio = "NORMAL:-VERS-ALL:+VERS-TLS1.3";

    if (gnutls_init(&slot->session, GNUTLS_SERVER | GNUTLS_NO_AUTO_SEND_TICKET) != 0) {
        return -1;
    }
    if (gnutls_priority_set_direct(slot->session, prio, NULL) != 0) {
        return -1;
    }
    if (gnutls_credentials_set(slot->session, GNUTLS_CRD_CERTIFICATE, pool->creds) != 0) {
        return -1;
    }
    alpn.data = alpn_name;
    alpn.size = sizeof(alpn_name);
    if (gnutls_alpn_set_protocols(slot->session, &alpn, 1, GNUTLS_ALPN_MANDATORY) != 0) {
        return -1;
    }
    if (pool->want_client_cert != 0) {
        gnutls_certificate_server_set_request(slot->session, GNUTLS_CERT_REQUIRE);
    }
    slot->conn_ref.get_conn = slot_get_conn;
    slot->conn_ref.user_data = slot;
    gnutls_session_set_ptr(slot->session, &slot->conn_ref);
    if (ngtcp2_crypto_gnutls_configure_server_session(slot->session) != 0) {
        return -1;
    }
    ngtcp2_conn_set_tls_native_handle(slot->qconn, slot->session);
    return 0;
}

/**
 * @brief True when @p dcid is one of @p slot's source ids.
 *
 * @param[in] slot   Connection
 * @param[in] dcid   Destination id from the packet
 * @param[in] dcidlen Length of @p dcid
 * @return Non-zero when the packet belongs to @p slot.
 */
static int slot_matches(struct h3_slot *slot, const uint8_t *dcid, size_t dcidlen)
{
    ngtcp2_cid ids[H3_CID_CAP];
    size_t n;
    size_t i;

    if (slot->used == 0 || slot->qconn == NULL) {
        return 0;
    }
    n = ngtcp2_conn_get_num_scid(slot->qconn);
    if (n == 0 || n > H3_CID_CAP) {
        return 0;
    }
    n = ngtcp2_conn_get_scid(slot->qconn, ids);
    for (i = 0; i < n && i < H3_CID_CAP; i++) {
        if (ids[i].datalen == dcidlen && memcmp(ids[i].data, dcid, dcidlen) == 0) {
            return 1;
        }
    }
    return 0;
}

/**
 * @brief Accept one new QUIC connection into a free slot.
 *
 * @param[in,out] pool   Listener
 * @param[in]     pkt    First packet
 * @param[in]     pktlen Count
 * @param[in]     peer   Peer address
 * @param[in]     peer_len Length of @p peer
 * @return The slot, or NULL.
 */
static struct h3_slot *slot_accept(struct h3_pool *pool, const uint8_t *pkt, size_t pktlen,
                                   const struct sockaddr *peer, socklen_t peer_len)
{
    ngtcp2_pkt_hd hd;
    ngtcp2_path path;
    ngtcp2_callbacks qcb;
    nghttp3_callbacks hcb;
    ngtcp2_settings settings;
    ngtcp2_transport_params params;
    nghttp3_settings hsettings;
    struct h3_slot *slot = NULL;
    vuint32_t i;

    if (ngtcp2_accept(&hd, pkt, pktlen) != 0) {
        return NULL;
    }
    for (i = 0; i < pool->slot_n; i++) {
        if (pool->slot[i].used == 0) {
            slot = &pool->slot[i];
            break;
        }
    }
    if (slot == NULL) {
        return NULL;
    }
    slot->used = 1;
    memcpy(&slot->remote, peer, peer_len);
    slot->remote_len = peer_len;
    path.local.addr = (ngtcp2_sockaddr *)&pool->local;
    path.local.addrlen = pool->local_len;
    path.remote.addr = (ngtcp2_sockaddr *)&slot->remote;
    path.remote.addrlen = slot->remote_len;
    path.user_data = NULL;
    fill_quic_cb(&qcb);
    ngtcp2_settings_default(&settings);
    settings.initial_ts = now_ts();
    settings.max_tx_udp_payload_size = 1400;
    settings.no_pmtud = 1;
    ngtcp2_transport_params_default(&params);
    params.original_dcid = hd.dcid;
    params.initial_max_stream_data_bidi_local = 1048576;
    params.initial_max_stream_data_bidi_remote = 1048576;
    params.initial_max_stream_data_uni = 1048576;
    params.initial_max_data = 1048576;
    params.initial_max_streams_bidi = 8;
    params.initial_max_streams_uni = 8;
    params.max_idle_timeout = 30 * NGTCP2_SECONDS;
    params.active_connection_id_limit = 4;
    slot->rand_failed = 0;
    settings.rand_ctx.native_handle = slot;
    if (ngtcp2_conn_server_new(&slot->qconn, &hd.scid, &hd.dcid, &path, hd.version, &qcb, &settings,
                               &params, NULL, slot) != 0 ||
        slot->rand_failed != 0) {
        slot_clear(slot);
        return NULL;
    }
    if (slot_tls(slot, pool) != 0) {
        slot_clear(slot);
        return NULL;
    }
    fill_http_cb(&hcb);
    nghttp3_settings_default(&hsettings);
    if (nghttp3_conn_server_new(&slot->http, &hcb, &hsettings, nghttp3_mem_default(), slot) != 0) {
        slot_clear(slot);
        return NULL;
    }
    return slot;
}

/**
 * @brief Write every pending packet for @p slot.
 *
 * @param[in,out] slot Connection
 * @param[in,out] pool Listener
 * @return 0 on success, -1 on a write or protocol error.
 */
static int write_slot(struct h3_slot *slot, struct h3_pool *pool)
{
    int spins = 0;

    while (spins < 32) {
        nghttp3_vec hvec[H3_VEC_CAP];
        ngtcp2_vec tvec[H3_VEC_CAP];
        ngtcp2_path_storage ps;
        ngtcp2_pkt_info pi;
        ngtcp2_ssize nwrite;
        ngtcp2_ssize pdatalen;
        nghttp3_ssize nv;
        int64_t stream_id = -1;
        int fin = 0;
        uint32_t flags;
        size_t i;
        ngtcp2_tstamp ts;
        ssize_t sent;

        nv = 0;
        if (slot->handshake_done != 0 && slot->http != NULL) {
            nv = nghttp3_conn_writev_stream(slot->http, &stream_id, &fin, hvec, H3_VEC_CAP);
            if (nv < 0) {
                return -1;
            }
        }
        for (i = 0; i < (size_t)nv; i++) {
            tvec[i].base = hvec[i].base;
            tvec[i].len = hvec[i].len;
        }
        flags = NGTCP2_WRITE_STREAM_FLAG_MORE;
        if (fin != 0) {
            flags |= NGTCP2_WRITE_STREAM_FLAG_FIN;
        }
        if (nv == 0) {
            flags = NGTCP2_WRITE_STREAM_FLAG_NONE;
            stream_id = -1;
        }
        memset(&pi, 0, sizeof(pi));
        ngtcp2_path_storage_zero(&ps);
        ts = now_ts();
        pdatalen = -1;
        nwrite = ngtcp2_conn_writev_stream(slot->qconn, &ps.path, &pi, pool->tx, sizeof(pool->tx),
                                           &pdatalen, flags, stream_id, nv > 0 ? tvec : NULL,
                                           nv > 0 ? (size_t)nv : 0, ts);
        if (slot->rand_failed != 0) {
            return -1;
        }
        if (nwrite == NGTCP2_ERR_WRITE_MORE) {
            if (pdatalen >= 0 && slot->http != NULL && stream_id >= 0) {
                nghttp3_conn_add_write_offset(slot->http, stream_id, (size_t)pdatalen);
            }
            spins++;
            continue;
        }
        if (nwrite == NGTCP2_ERR_STREAM_DATA_BLOCKED) {
            if (slot->http != NULL && stream_id >= 0) {
                nghttp3_conn_block_stream(slot->http, stream_id);
            }
            spins++;
            continue;
        }
        if (nwrite == NGTCP2_ERR_STREAM_SHUT_WR) {
            if (slot->http != NULL && stream_id >= 0) {
                nghttp3_conn_shutdown_stream_write(slot->http, stream_id);
            }
            spins++;
            continue;
        }
        if (nwrite < 0) {
            return -1;
        }
        ngtcp2_conn_update_pkt_tx_time(slot->qconn, ts);
        if (pdatalen >= 0 && slot->http != NULL && stream_id >= 0) {
            nghttp3_conn_add_write_offset(slot->http, stream_id, (size_t)pdatalen);
        }
        if (nwrite == 0) {
            return 0;
        }
        sent = sendto(pool->fd, pool->tx, (size_t)nwrite, 0, (struct sockaddr *)ps.path.remote.addr,
                      ps.path.remote.addrlen);
        if (sent < 0) {
            return -1;
        }
        spins = 0;
    }
    return 0;
}

/**
 * @brief Read one datagram into the matching connection.
 *
 * @param[in,out] pool Listener
 * @param[in]     pkt  Datagram
 * @param[in]     pktlen Count
 * @param[in]     peer Peer address
 * @param[in]     peer_len Length of @p peer
 */
static void read_datagram(struct h3_pool *pool, const uint8_t *pkt, size_t pktlen,
                          const struct sockaddr *peer, socklen_t peer_len)
{
    ngtcp2_version_cid vc;
    ngtcp2_path path;
    ngtcp2_pkt_info pi;
    struct h3_slot *slot = NULL;
    vuint32_t i;
    int rv;

    if (ngtcp2_pkt_decode_version_cid(&vc, pkt, pktlen, NGTCP2_MAX_CIDLEN) != 0) {
        return;
    }
    for (i = 0; i < pool->slot_n; i++) {
        if (slot_matches(&pool->slot[i], vc.dcid, vc.dcidlen) != 0) {
            slot = &pool->slot[i];
            break;
        }
    }
    if (slot == NULL) {
        slot = slot_accept(pool, pkt, pktlen, peer, peer_len);
        if (slot == NULL) {
            return;
        }
    } else {
        memcpy(&slot->remote, peer, peer_len);
        slot->remote_len = peer_len;
    }
    path.local.addr = (ngtcp2_sockaddr *)&pool->local;
    path.local.addrlen = pool->local_len;
    path.remote.addr = (ngtcp2_sockaddr *)&slot->remote;
    path.remote.addrlen = slot->remote_len;
    path.user_data = NULL;
    memset(&pi, 0, sizeof(pi));
    rv = ngtcp2_conn_read_pkt(slot->qconn, &path, &pi, pkt, pktlen, now_ts());
    if (rv != 0 || slot->rand_failed != 0) {
        slot_clear(slot);
        return;
    }
    if (write_slot(slot, pool) != 0) {
        slot_clear(slot);
    }
}

/**
 * @brief Block on the UDP socket and the stop wake.
 *
 * @param[in] raw Pool
 * @return NULL.
 */
static void *h3_main(void *raw)
{
    struct h3_pool *pool = raw;
    uint8_t rx[H3_RX_CAP];

    while (atomic_load_explicit(&pool->stop, memory_order_acquire) == 0) {
        struct pollfd pfd[2];
        int timeout = 1000;
        int pr;
        vuint32_t i;
        ngtcp2_tstamp now;

        now = now_ts();
        for (i = 0; i < pool->slot_n; i++) {
            ngtcp2_tstamp exp;
            uint64_t wait_ms;

            if (pool->slot[i].used == 0 || pool->slot[i].qconn == NULL) {
                continue;
            }
            exp = ngtcp2_conn_get_expiry(pool->slot[i].qconn);
            if (exp <= now) {
                if (ngtcp2_conn_handle_expiry(pool->slot[i].qconn, now) != 0 ||
                    pool->slot[i].rand_failed != 0 || write_slot(&pool->slot[i], pool) != 0) {
                    slot_clear(&pool->slot[i]);
                }
                continue;
            }
            wait_ms = (exp - now) / 1000000ULL;
            if (wait_ms == 0) {
                wait_ms = 1;
            }
            if ((int)wait_ms < timeout) {
                timeout = (int)wait_ms;
            }
        }
        pfd[0].fd = pool->fd;
        pfd[0].events = POLLIN;
        pfd[0].revents = 0;
        pfd[1].fd = vplatform_wake_fd(pool->wake);
        pfd[1].events = POLLIN;
        pfd[1].revents = 0;
        pr = poll(pfd, 2, timeout);
        if (atomic_load_explicit(&pool->stop, memory_order_acquire) != 0) {
            break;
        }
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if ((pfd[1].revents & POLLIN) != 0) {
            break;
        }
        if ((pfd[0].revents & POLLIN) == 0) {
            continue;
        }
        for (;;) {
            struct sockaddr_storage peer;
            socklen_t peer_len = sizeof(peer);
            ssize_t n;

            n = recvfrom(pool->fd, rx, sizeof(rx), MSG_DONTWAIT, (struct sockaddr *)&peer,
                         &peer_len);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if (n == 0) {
                break;
            }
            read_datagram(pool, rx, (size_t)n, (struct sockaddr *)&peer, peer_len);
        }
    }
    return NULL;
}

/**
 * @brief Bind a UDP socket and write the numeric address into @p bound.
 *
 * @param[in]  address  Host and port
 * @param[out] bound    Numeric host and port
 * @param[in]  bound_cap Size of @p bound
 * @param[out] local    Bound address
 * @param[out] local_len Length of @p local
 * @return The socket, or -1.
 */
static int bind_udp(const char *address, char *bound, size_t bound_cap,
                    struct sockaddr_storage *local, socklen_t *local_len)
{
    const char *colon;
    char host[128];
    char port[8];
    struct addrinfo hints;
    struct addrinfo *list;
    struct addrinfo *it;
    size_t host_len;
    int fd = -1;
    int rc;

    colon = strrchr(address, ':');
    if (colon == NULL || colon == address) {
        return -1;
    }
    host_len = (size_t)(colon - address);
    if (address[0] == '[') {
        if (host_len < 3 || address[host_len - 1] != ']') {
            return -1;
        }
        host_len -= 2;
        if (host_len >= sizeof(host)) {
            return -1;
        }
        memcpy(host, address + 1, host_len);
    } else {
        if (host_len >= sizeof(host)) {
            return -1;
        }
        memcpy(host, address, host_len);
    }
    host[host_len] = '\0';
    if (strlen(colon + 1) >= sizeof(port)) {
        return -1;
    }
    memcpy(port, colon + 1, strlen(colon + 1) + 1);
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, port, &hints, &list) != 0) {
        return -1;
    }
    for (it = list; it != NULL; it = it->ai_next) {
        fd = socket(it->ai_family, it->ai_socktype, it->ai_protocol);
        if (fd < 0) {
            continue;
        }
        if (bind(fd, it->ai_addr, it->ai_addrlen) == 0) {
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(list);
    if (fd < 0) {
        return -1;
    }
    *local_len = sizeof(*local);
    if (getsockname(fd, (struct sockaddr *)local, local_len) != 0) {
        close(fd);
        return -1;
    }
    {
        char name[NI_MAXHOST];
        char num[NI_MAXSERV];

        rc = getnameinfo((struct sockaddr *)local, *local_len, name, sizeof(name), num, sizeof(num),
                         NI_NUMERICHOST | NI_NUMERICSERV);
        if (rc != 0) {
            close(fd);
            return -1;
        }
        if (strchr(name, ':') != NULL) {
            rc = snprintf(bound, bound_cap, "[%s]:%s", name, num);
        } else {
            rc = snprintf(bound, bound_cap, "%s:%s", name, num);
        }
        if (rc < 0 || (size_t)rc >= bound_cap) {
            close(fd);
            return -1;
        }
    }
    if (fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/**
 * @brief Load the listener certificate, or refuse when it is absent.
 *
 * @param[in,out] pool    Listener
 * @param[in]     address Listen address, used to choose the log line
 * @return V_STATUS_SUCCESS, V_STATUS_CAPABILITY_DENIED, or V_STATUS_FAILURE.
 */
static v_status_t load_creds(struct h3_pool *pool, const char *address)
{
    const vedam_t *node;
    const char *cert;
    const char *key;
    const char *ca;

    node = vedam_node();
    if (node == NULL) {
        return V_STATUS_FAILURE;
    }
    cert = node->init_params.tls.cert;
    key = node->init_params.tls.key;
    ca = node->init_params.tls.ca;
    if (cert[0] == '\0' || key[0] == '\0') {
        if (vti_addr_loopback(address) == 0) {
            vlog_error("h3 listen refused without tls");
        } else {
            vlog_error("h3 listen needs a certificate");
        }
        return V_STATUS_CAPABILITY_DENIED;
    }
    if (gnutls_certificate_allocate_credentials(&pool->creds) != 0) {
        return V_STATUS_FAILURE;
    }
    if (gnutls_certificate_set_x509_key_file(pool->creds, cert, key, GNUTLS_X509_FMT_PEM) != 0) {
        vlog_error("h3 tls certificate or key is unreadable");
        gnutls_certificate_free_credentials(pool->creds);
        pool->creds = NULL;
        return V_STATUS_FAILURE;
    }
    if (ca[0] != '\0') {
        if (gnutls_certificate_set_x509_trust_file(pool->creds, ca, GNUTLS_X509_FMT_PEM) < 0) {
            vlog_error("h3 tls ca is unreadable");
            gnutls_certificate_free_credentials(pool->creds);
            pool->creds = NULL;
            return V_STATUS_FAILURE;
        }
        pool->want_client_cert = 1;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Free slots allocated for @p pool.
 *
 * @param[in,out] pool Listener
 */
static void free_slots(struct h3_pool *pool)
{
    vuint32_t i;

    if (pool->slot == NULL) {
        return;
    }
    for (i = 0; i < pool->slot_n; i++) {
        slot_clear(&pool->slot[i]);
        vti_codec_ws_destroy(pool->slot[i].mem.ws);
        vplatform_free(pool->slot[i].stream);
    }
    vplatform_free(pool->slot);
    pool->slot = NULL;
}

/**
 * @brief Close an HTTP/3 listener and free its connections.
 *
 * @param[in,out] desc Listen descriptor
 * @return V_STATUS_SUCCESS.
 */
static v_status_t h3_close(vti_desc_t *desc)
{
    struct h3_pool *pool;

    if (desc == NULL || desc->ctx == NULL) {
        return V_STATUS_SUCCESS;
    }
    pool = desc->ctx;
    atomic_store_explicit(&pool->stop, 1, memory_order_release);
    if (pool->wake != NULL) {
        vplatform_wake_signal(pool->wake);
    }
    if (pool->thread.handle != NULL) {
        (void)vplatform_thread_join(&pool->thread);
    }
    free_slots(pool);
    if (pool->fd >= 0) {
        close(pool->fd);
    }
    if (pool->creds != NULL) {
        gnutls_certificate_free_credentials(pool->creds);
    }
    vplatform_wake_close(pool->wake);
    vplatform_free(pool);
    desc->ctx = NULL;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Bind @p address and serve Connect on HTTP/3.
 *
 * A missing certificate does not open the socket. A failed bind leaves the
 * carrier closed.
 *
 * @param[in,out] desc    Listen descriptor
 * @param[in]     address Host and port
 * @return V_STATUS_SUCCESS, V_STATUS_CAPABILITY_DENIED, or another failure.
 */
static v_status_t h3_listen(vti_desc_t *desc, const char *address)
{
    struct h3_pool *pool;
    v_status_t st;
    vuint32_t i;
    int fd;

    vtrace_enter();
    if (desc == NULL || address == NULL || address[0] == '\0') {
        vtrace_exit();
        return V_STATUS_INVALID_PARAMETER;
    }
    gnutls_global_init();
    pool = vplatform_calloc(1, sizeof(*pool));
    if (pool == NULL) {
        vtrace_exit();
        return V_STATUS_NO_MEMORY;
    }
    pool->fd = -1;
    st = load_creds(pool, address);
    if (st != V_STATUS_SUCCESS) {
        vplatform_free(pool);
        vtrace_exit();
        return st;
    }
    fd = bind_udp(address, pool->bound, sizeof(pool->bound), &pool->local, &pool->local_len);
    if (fd < 0) {
        gnutls_certificate_free_credentials(pool->creds);
        vplatform_free(pool);
        vtrace_exit();
        return V_STATUS_FAILURE;
    }
    pool->fd = fd;
    pool->slot_n = VEDAM_CONNECT_WORKERS;
    pool->slot = vplatform_calloc(pool->slot_n, sizeof(*pool->slot));
    if (pool->slot == NULL || vplatform_wake_open(&pool->wake) != 0) {
        st = V_STATUS_NO_MEMORY;
        goto out_fail;
    }
    for (i = 0; i < pool->slot_n; i++) {
        pool->slot[i].stream_n = VEDAM_CONNECT_STREAMS;
        pool->slot[i].stream =
            vplatform_calloc(pool->slot[i].stream_n, sizeof(*pool->slot[i].stream));
        pool->slot[i].mem.ws = vti_codec_ws_create();
        if (pool->slot[i].stream == NULL || pool->slot[i].mem.ws == NULL) {
            st = V_STATUS_NO_MEMORY;
            goto out_fail;
        }
    }
    if (vplatform_thread_create(&pool->thread, h3_main, pool) != 0) {
        st = V_STATUS_FAILURE;
        goto out_fail;
    }
    desc->ctx = pool;
    vlog_info("h3 listen %s", pool->bound);
    vtrace_exit();
    return V_STATUS_SUCCESS;

out_fail:
    if (pool->thread.handle != NULL) {
        atomic_store_explicit(&pool->stop, 1, memory_order_release);
        vplatform_wake_signal(pool->wake);
        (void)vplatform_thread_join(&pool->thread);
    }
    free_slots(pool);
    close(pool->fd);
    gnutls_certificate_free_credentials(pool->creds);
    vplatform_wake_close(pool->wake);
    vplatform_free(pool);
    vtrace_exit();
    return st;
}

/**
 * @brief Accept is owned by the listen thread.
 *
 * @param[in]  desc   Listen descriptor
 * @param[out] client Unused
 * @return V_STATUS_NOT_IMPLEMENTED.
 */
static v_status_t h3_accept(vti_desc_t *desc, vti_desc_t **client)
{
    (void)desc;
    (void)client;
    return V_STATUS_NOT_IMPLEMENTED;
}

/**
 * @brief An HTTP/3 client is not part of this step.
 *
 * @param[in] desc    Descriptor
 * @param[in] address Address
 * @return V_STATUS_NOT_SUPPORTED.
 */
static v_status_t h3_connect(vti_desc_t *desc, const char *address)
{
    (void)desc;
    (void)address;
    return V_STATUS_NOT_SUPPORTED;
}

/**
 * @brief An HTTP/3 client call is not part of this step.
 *
 * @param[in]     desc Descriptor
 * @param[in,out] msg  Message
 * @return V_STATUS_NOT_SUPPORTED.
 */
static v_status_t h3_call(vti_desc_t *desc, vii_msg_t *msg)
{
    (void)desc;
    (void)msg;
    return V_STATUS_NOT_SUPPORTED;
}

const vti_ops_t vti_h3_ops = {
    .close = h3_close,
    .listen = h3_listen,
    .accept = h3_accept,
    .connect = h3_connect,
    .call = h3_call,
};

/**
 * @brief Bound address of an HTTP/3 listen descriptor.
 *
 * @param[in] desc Listen descriptor
 * @return Host and port, or NULL.
 */
const char *vti_h3_bound(vti_desc_t *desc)
{
    struct h3_pool *pool;

    if (desc == NULL || desc->ctx == NULL) {
        return NULL;
    }
    pool = desc->ctx;
    if (pool->bound[0] == '\0') {
        return NULL;
    }
    return pool->bound;
}
