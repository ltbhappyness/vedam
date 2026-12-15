/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "h3_client.h"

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

enum { H3_TX = 65536, H3_RX = 65536, H3_OUT = 8192, H3_VEC = 16 };

struct h3_post_state {
    ngtcp2_conn *qconn;
    nghttp3_conn *http;
    gnutls_session_t session;
    ngtcp2_crypto_conn_ref conn_ref;
    const unsigned char *body;
    size_t body_len;
    size_t body_off;
    int handshake_done;
    int request_sent;
    int done;
    int status;
    unsigned char out[H3_OUT];
    size_t out_len;
    char authority[160];
    const char *path;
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
 * @return 0 on success, -1 on failure.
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
 * @brief Random callback for the QUIC library.
 *
 * @param[out] dest    Buffer
 * @param[in]  destlen Count
 * @param[in]  ctx     Unused
 */
static void on_rand(uint8_t *dest, size_t destlen, const ngtcp2_rand_ctx *ctx)
{
    (void)ctx;
    if (fill_random(dest, destlen) != 0) {
        memset(dest, 0, destlen);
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
    (void)conn;
    (void)user_data;
    if (cidlen > NGTCP2_MAX_CIDLEN || fill_random(cid->data, cidlen) != 0 ||
        fill_random(token, NGTCP2_STATELESS_RESET_TOKENLEN) != 0) {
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
static ngtcp2_conn *state_get_conn(ngtcp2_crypto_conn_ref *ref)
{
    struct h3_post_state *st = ref->user_data;

    return st->qconn;
}

/**
 * @brief True when @p got equals @p text.
 *
 * @param[in] got  Bytes
 * @param[in] n    Length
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
 * @brief Provide the request body.
 *
 * @param[in]  conn             HTTP connection
 * @param[in]  stream_id        Stream
 * @param[out] vec              Destination
 * @param[in]  veccnt           Capacity
 * @param[out] pflags           Set when the body ends
 * @param[in]  conn_user_data   State
 * @param[in]  stream_user_data Unused
 * @return The number of vectors filled.
 */
static nghttp3_ssize read_body(nghttp3_conn *conn, int64_t stream_id, nghttp3_vec *vec,
                               size_t veccnt, uint32_t *pflags, void *conn_user_data,
                               void *stream_user_data)
{
    struct h3_post_state *st = conn_user_data;
    size_t left;

    (void)conn;
    (void)stream_id;
    (void)stream_user_data;
    if (veccnt == 0) {
        return 0;
    }
    left = st->body_len - st->body_off;
    if (left == 0) {
        *pflags |= NGHTTP3_DATA_FLAG_EOF;
        return 0;
    }
    vec[0].base = (uint8_t *)st->body + st->body_off;
    vec[0].len = left;
    st->body_off = st->body_len;
    *pflags |= NGHTTP3_DATA_FLAG_EOF;
    return 1;
}

/**
 * @brief Record the response status and ignore other headers.
 *
 * @param[in] conn             HTTP connection
 * @param[in] stream_id        Stream
 * @param[in] token            Unused
 * @param[in] name             Header name
 * @param[in] value            Header value
 * @param[in] flags            Unused
 * @param[in] conn_user_data   State
 * @param[in] stream_user_data Unused
 * @return 0.
 */
static int on_header(nghttp3_conn *conn, int64_t stream_id, int32_t token, nghttp3_rcbuf *name,
                     nghttp3_rcbuf *value, uint8_t flags, void *conn_user_data,
                     void *stream_user_data)
{
    struct h3_post_state *st = conn_user_data;
    nghttp3_vec n;
    nghttp3_vec v;
    char text[16];
    size_t i;

    (void)conn;
    (void)stream_id;
    (void)token;
    (void)flags;
    (void)stream_user_data;
    n = nghttp3_rcbuf_get_buf(name);
    v = nghttp3_rcbuf_get_buf(value);
    if (text_is(n.base, n.len, ":status") == 0 || v.len >= sizeof(text)) {
        return 0;
    }
    memcpy(text, v.base, v.len);
    text[v.len] = '\0';
    st->status = 0;
    for (i = 0; i < v.len; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return 0;
        }
        st->status = st->status * 10 + (text[i] - '0');
    }
    return 0;
}

/**
 * @brief Copy response body bytes.
 *
 * @param[in] conn             HTTP connection
 * @param[in] stream_id        Stream
 * @param[in] data             Bytes
 * @param[in] datalen          Count
 * @param[in] conn_user_data   State
 * @param[in] stream_user_data Unused
 * @return 0.
 */
static int on_data(nghttp3_conn *conn, int64_t stream_id, const uint8_t *data, size_t datalen,
                   void *conn_user_data, void *stream_user_data)
{
    struct h3_post_state *st = conn_user_data;

    (void)conn;
    (void)stream_id;
    (void)stream_user_data;
    if (st->out_len + datalen > sizeof(st->out)) {
        return NGHTTP3_ERR_CALLBACK_FAILURE;
    }
    if (datalen > 0) {
        memcpy(st->out + st->out_len, data, datalen);
        st->out_len += datalen;
    }
    ngtcp2_conn_extend_max_stream_offset(st->qconn, stream_id, datalen);
    ngtcp2_conn_extend_max_offset(st->qconn, datalen);
    return 0;
}

/**
 * @brief Mark the response complete.
 *
 * @param[in] conn             HTTP connection
 * @param[in] stream_id        Stream
 * @param[in] conn_user_data   State
 * @param[in] stream_user_data Unused
 * @return 0.
 */
static int on_end(nghttp3_conn *conn, int64_t stream_id, void *conn_user_data,
                  void *stream_user_data)
{
    struct h3_post_state *st = conn_user_data;

    (void)conn;
    (void)stream_id;
    (void)stream_user_data;
    st->done = 1;
    return 0;
}

/**
 * @brief Extend flow control for consumed control bytes.
 *
 * @param[in] conn           HTTP connection
 * @param[in] stream_id      Stream
 * @param[in] consumed       Byte count
 * @param[in] conn_user_data State
 * @param[in] stream_user_data Unused
 * @return 0.
 */
static int on_deferred(nghttp3_conn *conn, int64_t stream_id, size_t consumed, void *conn_user_data,
                       void *stream_user_data)
{
    struct h3_post_state *st = conn_user_data;

    (void)conn;
    (void)stream_user_data;
    ngtcp2_conn_extend_max_stream_offset(st->qconn, stream_id, consumed);
    ngtcp2_conn_extend_max_offset(st->qconn, consumed);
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
 * @param[in] user_data State
 * @param[in] stream_user_data Unused
 * @return 0, or NGTCP2_ERR_CALLBACK_FAILURE.
 */
static int on_stream(ngtcp2_conn *conn, uint32_t flags, int64_t stream_id, uint64_t offset,
                     const uint8_t *data, size_t datalen, void *user_data, void *stream_user_data)
{
    struct h3_post_state *st = user_data;
    nghttp3_ssize nread;
    int fin;

    (void)offset;
    (void)stream_user_data;
    fin = (flags & NGTCP2_STREAM_DATA_FLAG_FIN) != 0 ? 1 : 0;
    nread = nghttp3_conn_read_stream(st->http, stream_id, data, datalen, fin);
    if (nread < 0) {
        return NGTCP2_ERR_CALLBACK_FAILURE;
    }
    ngtcp2_conn_extend_max_stream_offset(conn, stream_id, (uint64_t)nread);
    ngtcp2_conn_extend_max_offset(conn, (uint64_t)nread);
    return 0;
}

/**
 * @brief Tell the HTTP library which bytes were acknowledged.
 *
 * @param[in] conn      QUIC connection
 * @param[in] stream_id Stream
 * @param[in] offset    Unused
 * @param[in] datalen   Count
 * @param[in] user_data State
 * @param[in] stream_user_data Unused
 * @return 0, or NGTCP2_ERR_CALLBACK_FAILURE.
 */
static int on_acked(ngtcp2_conn *conn, int64_t stream_id, uint64_t offset, uint64_t datalen,
                    void *user_data, void *stream_user_data)
{
    struct h3_post_state *st = user_data;

    (void)conn;
    (void)offset;
    (void)stream_user_data;
    if (nghttp3_conn_add_ack_offset(st->http, stream_id, datalen) != 0) {
        return NGTCP2_ERR_CALLBACK_FAILURE;
    }
    return 0;
}

/**
 * @brief Open the HTTP control streams after the handshake.
 *
 * @param[in] conn      QUIC connection
 * @param[in] user_data State
 * @return 0, or NGTCP2_ERR_CALLBACK_FAILURE.
 */
static int on_handshake(ngtcp2_conn *conn, void *user_data)
{
    struct h3_post_state *st = user_data;
    int64_t ctrl;
    int64_t enc;
    int64_t dec;

    if (ngtcp2_conn_open_uni_stream(conn, &ctrl, NULL) != 0 ||
        ngtcp2_conn_open_uni_stream(conn, &enc, NULL) != 0 ||
        ngtcp2_conn_open_uni_stream(conn, &dec, NULL) != 0) {
        return NGTCP2_ERR_CALLBACK_FAILURE;
    }
    if (nghttp3_conn_bind_control_stream(st->http, ctrl) != 0 ||
        nghttp3_conn_bind_qpack_streams(st->http, enc, dec) != 0) {
        return NGTCP2_ERR_CALLBACK_FAILURE;
    }
    st->handshake_done = 1;
    return 0;
}

/**
 * @brief Submit the Connect POST once the handshake has finished.
 *
 * @param[in,out] st State
 * @return 0 on success, -1 on failure.
 */
static int send_request(struct h3_post_state *st)
{
    nghttp3_nv hdr[6];
    nghttp3_data_reader reader;
    int64_t stream_id;
    size_t i;

    if (ngtcp2_conn_open_bidi_stream(st->qconn, &stream_id, NULL) != 0) {
        return -1;
    }
    hdr[0].name = (uint8_t *)":method";
    hdr[0].value = (uint8_t *)"POST";
    hdr[1].name = (uint8_t *)":scheme";
    hdr[1].value = (uint8_t *)"https";
    hdr[2].name = (uint8_t *)":authority";
    hdr[2].value = (uint8_t *)st->authority;
    hdr[3].name = (uint8_t *)":path";
    hdr[3].value = (uint8_t *)st->path;
    hdr[4].name = (uint8_t *)"content-type";
    hdr[4].value = (uint8_t *)"application/proto";
    hdr[5].name = (uint8_t *)"connect-protocol-version";
    hdr[5].value = (uint8_t *)"1";
    for (i = 0; i < 6; i++) {
        hdr[i].namelen = strlen((const char *)hdr[i].name);
        hdr[i].valuelen = strlen((const char *)hdr[i].value);
        hdr[i].flags = NGHTTP3_NV_FLAG_NONE;
    }
    reader.read_data = read_body;
    if (st->body_len == 0) {
        if (nghttp3_conn_submit_request(st->http, stream_id, hdr, 6, NULL, st) != 0) {
            return -1;
        }
    } else if (nghttp3_conn_submit_request(st->http, stream_id, hdr, 6, &reader, st) != 0) {
        return -1;
    }
    st->request_sent = 1;
    return 0;
}

/**
 * @brief Write pending packets on the connected socket.
 *
 * @param[in,out] st State
 * @param[in]     fd Socket
 * @param[in]     tx Scratch buffer
 * @return 0 on success, -1 on failure.
 */
static int write_packets(struct h3_post_state *st, int fd, uint8_t *tx)
{
    int spins = 0;

    if (st->handshake_done != 0 && st->request_sent == 0 && send_request(st) != 0) {
        return -1;
    }
    while (spins < 32) {
        nghttp3_vec hvec[H3_VEC];
        ngtcp2_vec tvec[H3_VEC];
        ngtcp2_path_storage ps;
        ngtcp2_pkt_info pi;
        ngtcp2_ssize nwrite;
        ngtcp2_ssize pdatalen;
        nghttp3_ssize nv = 0;
        int64_t stream_id = -1;
        int fin = 0;
        uint32_t flags;
        size_t i;
        ssize_t sent;

        if (st->handshake_done != 0) {
            nv = nghttp3_conn_writev_stream(st->http, &stream_id, &fin, hvec, H3_VEC);
            if (nv < 0) {
                return -1;
            }
        }
        for (i = 0; i < (size_t)nv; i++) {
            tvec[i].base = hvec[i].base;
            tvec[i].len = hvec[i].len;
        }
        flags = nv == 0 ? NGTCP2_WRITE_STREAM_FLAG_NONE : NGTCP2_WRITE_STREAM_FLAG_MORE;
        if (fin != 0) {
            flags |= NGTCP2_WRITE_STREAM_FLAG_FIN;
        }
        if (nv == 0) {
            stream_id = -1;
        }
        memset(&pi, 0, sizeof(pi));
        ngtcp2_path_storage_zero(&ps);
        pdatalen = -1;
        nwrite = ngtcp2_conn_writev_stream(st->qconn, &ps.path, &pi, tx, H3_TX, &pdatalen, flags,
                                           stream_id, nv > 0 ? tvec : NULL, nv > 0 ? (size_t)nv : 0,
                                           now_ts());
        if (nwrite == NGTCP2_ERR_WRITE_MORE) {
            if (pdatalen >= 0 && stream_id >= 0) {
                nghttp3_conn_add_write_offset(st->http, stream_id, (size_t)pdatalen);
            }
            spins++;
            continue;
        }
        if (nwrite == NGTCP2_ERR_STREAM_DATA_BLOCKED || nwrite == NGTCP2_ERR_STREAM_SHUT_WR) {
            if (stream_id >= 0) {
                if (nwrite == NGTCP2_ERR_STREAM_DATA_BLOCKED) {
                    nghttp3_conn_block_stream(st->http, stream_id);
                } else {
                    nghttp3_conn_shutdown_stream_write(st->http, stream_id);
                }
            }
            spins++;
            continue;
        }
        if (nwrite < 0) {
            return -1;
        }
        ngtcp2_conn_update_pkt_tx_time(st->qconn, now_ts());
        if (pdatalen >= 0 && stream_id >= 0) {
            nghttp3_conn_add_write_offset(st->http, stream_id, (size_t)pdatalen);
        }
        if (nwrite == 0) {
            return 0;
        }
        sent = send(fd, tx, (size_t)nwrite, 0);
        if (sent < 0) {
            return -1;
        }
        spins = 0;
    }
    return 0;
}

/**
 * @brief Post one Connect request over HTTP/3 and read the response.
 *
 * @param[in]  host      Numeric host
 * @param[in]  port      UDP port
 * @param[in]  path      Request path
 * @param[in]  body      Request body
 * @param[in]  body_len  Length of @p body
 * @param[in]  trust_pem PEM file the client trusts
 * @param[out] http_status Response status
 * @param[out] out       Response body
 * @param[in]  out_cap   Size of @p out
 * @param[out] out_len   Bytes written to @p out
 * @return 0 when a response was read, -1 on failure.
 */
int h3_post(const char *host, unsigned port, const char *path, const unsigned char *body,
            size_t body_len, const char *trust_pem, int *http_status, unsigned char *out,
            size_t out_cap, size_t *out_len)
{
    struct h3_post_state st;
    ngtcp2_callbacks qcb;
    nghttp3_callbacks hcb;
    ngtcp2_settings settings;
    ngtcp2_transport_params params;
    nghttp3_settings hsettings;
    ngtcp2_cid dcid;
    ngtcp2_cid scid;
    ngtcp2_path path_addr;
    struct sockaddr_storage local;
    struct sockaddr_storage remote;
    socklen_t local_len = sizeof(local);
    socklen_t remote_len = sizeof(remote);
    gnutls_certificate_credentials_t creds = NULL;
    static unsigned char alpn_name[] = {'h', '3'};
    gnutls_datum_t alpn;
    char numeric_port[8];
    struct addrinfo hints;
    struct addrinfo *list = NULL;
    uint8_t tx[H3_TX];
    uint8_t rx[H3_RX];
    int fd = -1;
    int rc = -1;
    ngtcp2_tstamp deadline;

    if (host == NULL || path == NULL || trust_pem == NULL || http_status == NULL || out == NULL ||
        out_len == NULL) {
        return -1;
    }
    memset(&st, 0, sizeof(st));
    st.body = body;
    st.body_len = body_len;
    st.path = path;
    snprintf(st.authority, sizeof(st.authority), "%s:%u", host, port);
    snprintf(numeric_port, sizeof(numeric_port), "%u", port);
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, numeric_port, &hints, &list) != 0) {
        return -1;
    }
    fd = socket(list->ai_family, list->ai_socktype, list->ai_protocol);
    if (fd < 0 || connect(fd, list->ai_addr, list->ai_addrlen) != 0) {
        goto out;
    }
    freeaddrinfo(list);
    list = NULL;
    if (getsockname(fd, (struct sockaddr *)&local, &local_len) != 0 ||
        getpeername(fd, (struct sockaddr *)&remote, &remote_len) != 0) {
        goto out;
    }
    if (fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK) != 0) {
        goto out;
    }
    gnutls_global_init();
    if (gnutls_certificate_allocate_credentials(&creds) != 0 ||
        gnutls_certificate_set_x509_trust_file(creds, trust_pem, GNUTLS_X509_FMT_PEM) < 1) {
        goto out;
    }
    dcid.datalen = 8;
    scid.datalen = 8;
    if (fill_random(dcid.data, dcid.datalen) != 0 || fill_random(scid.data, scid.datalen) != 0) {
        goto out;
    }
    path_addr.local.addr = (ngtcp2_sockaddr *)&local;
    path_addr.local.addrlen = local_len;
    path_addr.remote.addr = (ngtcp2_sockaddr *)&remote;
    path_addr.remote.addrlen = remote_len;
    path_addr.user_data = NULL;
    memset(&qcb, 0, sizeof(qcb));
    qcb.client_initial = ngtcp2_crypto_client_initial_cb;
    qcb.recv_crypto_data = ngtcp2_crypto_recv_crypto_data_cb;
    qcb.handshake_completed = on_handshake;
    qcb.encrypt = ngtcp2_crypto_encrypt_cb;
    qcb.decrypt = ngtcp2_crypto_decrypt_cb;
    qcb.hp_mask = ngtcp2_crypto_hp_mask_cb;
    qcb.recv_retry = ngtcp2_crypto_recv_retry_cb;
    qcb.recv_stream_data = on_stream;
    qcb.acked_stream_data_offset = on_acked;
    qcb.rand = on_rand;
    qcb.get_new_connection_id = on_get_cid;
    qcb.update_key = ngtcp2_crypto_update_key_cb;
    qcb.delete_crypto_aead_ctx = ngtcp2_crypto_delete_crypto_aead_ctx_cb;
    qcb.delete_crypto_cipher_ctx = ngtcp2_crypto_delete_crypto_cipher_ctx_cb;
    qcb.get_path_challenge_data = ngtcp2_crypto_get_path_challenge_data_cb;
    qcb.version_negotiation = ngtcp2_crypto_version_negotiation_cb;
    ngtcp2_settings_default(&settings);
    settings.initial_ts = now_ts();
    settings.max_tx_udp_payload_size = 1400;
    settings.no_pmtud = 1;
    ngtcp2_transport_params_default(&params);
    params.initial_max_stream_data_bidi_local = 1048576;
    params.initial_max_stream_data_bidi_remote = 1048576;
    params.initial_max_stream_data_uni = 1048576;
    params.initial_max_data = 1048576;
    params.initial_max_streams_bidi = 8;
    params.initial_max_streams_uni = 8;
    params.max_idle_timeout = 30 * NGTCP2_SECONDS;
    params.active_connection_id_limit = 4;
    if (ngtcp2_conn_client_new(&st.qconn, &dcid, &scid, &path_addr, NGTCP2_PROTO_VER_V1, &qcb,
                               &settings, &params, NULL, &st) != 0) {
        goto out;
    }
    if (gnutls_init(&st.session, GNUTLS_CLIENT | GNUTLS_NO_AUTO_SEND_TICKET |
                                     GNUTLS_ENABLE_EARLY_DATA | GNUTLS_NO_END_OF_EARLY_DATA) != 0 ||
        gnutls_priority_set_direct(st.session, "NORMAL:-VERS-ALL:+VERS-TLS1.3", NULL) != 0 ||
        gnutls_credentials_set(st.session, GNUTLS_CRD_CERTIFICATE, creds) != 0) {
        goto out;
    }
    alpn.data = alpn_name;
    alpn.size = sizeof(alpn_name);
    if (gnutls_alpn_set_protocols(st.session, &alpn, 1, GNUTLS_ALPN_MANDATORY) != 0) {
        goto out;
    }
    gnutls_session_set_verify_cert(st.session, host, 0);
    st.conn_ref.get_conn = state_get_conn;
    st.conn_ref.user_data = &st;
    gnutls_session_set_ptr(st.session, &st.conn_ref);
    if (ngtcp2_crypto_gnutls_configure_client_session(st.session) != 0) {
        goto out;
    }
    ngtcp2_conn_set_tls_native_handle(st.qconn, st.session);
    memset(&hcb, 0, sizeof(hcb));
    hcb.recv_data = on_data;
    hcb.deferred_consume = on_deferred;
    hcb.recv_header = on_header;
    hcb.end_stream = on_end;
    nghttp3_settings_default(&hsettings);
    if (nghttp3_conn_client_new(&st.http, &hcb, &hsettings, nghttp3_mem_default(), &st) != 0) {
        goto out;
    }
    deadline = now_ts() + 5 * NGTCP2_SECONDS;
    while (st.done == 0 && now_ts() < deadline) {
        struct pollfd pfd;
        ngtcp2_tstamp exp;
        int timeout = 200;
        ssize_t n;
        ngtcp2_path rpath;
        ngtcp2_pkt_info pi;

        if (write_packets(&st, fd, tx) != 0) {
            goto out;
        }
        if (st.done != 0) {
            break;
        }
        exp = ngtcp2_conn_get_expiry(st.qconn);
        if (exp <= now_ts()) {
            if (ngtcp2_conn_handle_expiry(st.qconn, now_ts()) != 0) {
                goto out;
            }
            continue;
        }
        timeout = (int)((exp - now_ts()) / 1000000ULL);
        if (timeout < 1) {
            timeout = 1;
        }
        if (timeout > 200) {
            timeout = 200;
        }
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        if (poll(&pfd, 1, timeout) < 0) {
            if (errno == EINTR) {
                continue;
            }
            goto out;
        }
        if ((pfd.revents & POLLIN) == 0) {
            continue;
        }
        n = recv(fd, rx, sizeof(rx), 0);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                continue;
            }
            goto out;
        }
        rpath = path_addr;
        memset(&pi, 0, sizeof(pi));
        if (ngtcp2_conn_read_pkt(st.qconn, &rpath, &pi, rx, (size_t)n, now_ts()) != 0) {
            goto out;
        }
    }
    if (st.done == 0 || st.out_len > out_cap) {
        goto out;
    }
    memcpy(out, st.out, st.out_len);
    *out_len = st.out_len;
    *http_status = st.status;
    rc = 0;

out:
    if (list != NULL) {
        freeaddrinfo(list);
    }
    if (st.http != NULL) {
        nghttp3_conn_del(st.http);
    }
    if (st.qconn != NULL) {
        ngtcp2_conn_del(st.qconn);
    }
    if (st.session != NULL) {
        gnutls_deinit(st.session);
    }
    if (creds != NULL) {
        gnutls_certificate_free_credentials(creds);
    }
    if (fd >= 0) {
        close(fd);
    }
    return rc;
}
