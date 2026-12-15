/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "connect.h"

#include <errno.h>
#include <poll.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Header block, not counting the body. */
enum { H1_HDR_MAX = 8192 };

/* Largest Content-Length this reader will discard. */
enum { H1_DRAIN_MAX = 65536 };

struct h1_buf {
    uint8_t *data;
    size_t cap;
    size_t len;
    size_t off;
};

/**
 * @brief True when the worker should stop.
 *
 * @param[in] w Worker
 * @return Non-zero when stop was signaled.
 */
static int stopping(const struct connect_worker *w)
{
    return atomic_load_explicit(&w->pool->stop, memory_order_acquire) != 0;
}

/**
 * @brief Wait until the socket is readable, or stop is signaled.
 *
 * @param[in] w Worker
 * @return 1 when the socket is readable, 0 on stop or a closed wait, -1 on error.
 */
static int wait_read(struct connect_worker *w)
{
    for (;;) {
        struct pollfd pfd[2];
        int pr;

        if (stopping(w) != 0) {
            return 0;
        }
        pfd[0].fd = w->fd;
        pfd[0].events = POLLIN;
        pfd[0].revents = 0;
        pfd[1].fd = vplatform_wake_fd(w->pool->wake);
        pfd[1].events = POLLIN;
        pfd[1].revents = 0;
        pr = poll(pfd, 2, -1);
        if (stopping(w) != 0 || (pfd[1].revents & POLLIN) != 0) {
            return 0;
        }
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if ((pfd[0].revents & (POLLERR | POLLHUP | POLLNVAL)) != 0 &&
            (pfd[0].revents & POLLIN) == 0) {
            return 0;
        }
        if ((pfd[0].revents & POLLIN) != 0) {
            return 1;
        }
    }
}

/**
 * @brief Append one socket read to @p buf.
 *
 * @param[in,out] w   Worker
 * @param[in,out] buf Buffer
 * @return 1 when bytes were added, 0 on a clean close, -1 on error.
 */
static int fill_buf(struct connect_worker *w, struct h1_buf *buf)
{
    ssize_t n;
    int ready;

    if (buf->len >= buf->cap) {
        return -1;
    }
    ready = wait_read(w);
    if (ready <= 0) {
        return ready;
    }
    n = connect_read_some(w, buf->data + buf->len, buf->cap - buf->len);
    if (n < 0) {
        return -1;
    }
    if (n == 0) {
        return 0;
    }
    buf->len += (size_t)n;
    return 1;
}

/**
 * @brief Compare bytes without regard to case.
 *
 * @param[in] got  Bytes from the request
 * @param[in] n    Length of @p got
 * @param[in] text Expected lowercase text
 * @return Non-zero when the texts match.
 */
static int text_is(const char *got, size_t n, const char *text)
{
    size_t i;
    size_t tlen;

    tlen = strlen(text);
    if (n != tlen) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        char c = got[i];

        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        if (c != text[i]) {
            return 0;
        }
    }
    return 1;
}

/**
 * @brief Parse a decimal Content-Length.
 *
 * @param[in]  text Value
 * @param[in]  n    Length of @p text
 * @param[out] out  Parsed length
 * @return 0 on success, -1 when the text is not a decimal length.
 */
static int parse_length(const char *text, size_t n, size_t *out)
{
    size_t i;
    size_t value = 0;

    if (n == 0) {
        return -1;
    }
    for (i = 0; i < n; i++) {
        unsigned digit;

        if (text[i] < '0' || text[i] > '9') {
            return -1;
        }
        digit = (unsigned)(text[i] - '0');
        if (value > (SIZE_MAX - digit) / 10) {
            return -1;
        }
        value = value * 10 + digit;
    }
    *out = value;
    return 0;
}

/**
 * @brief Skip spaces and tabs at both ends of a header value.
 *
 * @param[in,out] value Start of the value
 * @param[in,out] vlen  Length of the value
 */
static void trim_value(const char **value, size_t *vlen)
{
    while (*vlen > 0 && ((*value)[0] == ' ' || (*value)[0] == '\t')) {
        *value += 1;
        *vlen -= 1;
    }
    while (*vlen > 0 && ((*value)[*vlen - 1] == ' ' || (*value)[*vlen - 1] == '\t')) {
        *vlen -= 1;
    }
}

/**
 * @brief Apply one header to @p req.
 *
 * @param[in,out] req     Request being built
 * @param[in]     name    Header name
 * @param[in]     nlen    Length of @p name
 * @param[in]     value   Header value
 * @param[in]     vlen    Length of @p value
 * @param[in,out] keep    Cleared on Connection: close
 * @param[in,out] has_len Non-zero after Content-Length is seen
 * @param[out]    body_n  Content-Length
 * @param[out]    chunked Non-zero when Transfer-Encoding is present
 * @return 0, or -1 when Content-Length is not a number or is repeated.
 */
static int apply_header(struct connect_req *req, const char *name, size_t nlen, const char *value,
                        size_t vlen, int *keep, int *has_len, size_t *body_n, int *chunked)
{
    trim_value(&value, &vlen);
    if (text_is(name, nlen, "content-type") != 0 &&
        text_is(value, vlen, "application/proto") != 0) {
        req->ct_proto = 1;
    } else if (text_is(name, nlen, "connect-protocol-version") != 0 &&
               text_is(value, vlen, "1") == 0) {
        req->bad_version = 1;
    } else if (text_is(name, nlen, "content-encoding") != 0 &&
               text_is(value, vlen, "identity") == 0) {
        req->bad_encoding = 1;
    } else if (text_is(name, nlen, "transfer-encoding") != 0) {
        *chunked = 1;
    } else if (text_is(name, nlen, "connection") != 0) {
        if (text_is(value, vlen, "close") != 0) {
            *keep = 0;
        } else if (text_is(value, vlen, "keep-alive") != 0) {
            *keep = 1;
        }
    } else if (text_is(name, nlen, "content-length") != 0) {
        size_t n;

        if (*has_len != 0 || parse_length(value, vlen, &n) != 0) {
            return -1;
        }
        *has_len = 1;
        *body_n = n;
        if (n > sizeof(req->body)) {
            req->too_large = 1;
        }
    }
    return 0;
}

/**
 * @brief Find the end of the header block.
 *
 * @param[in] data Bytes
 * @param[in] n    Count
 * @return Index of the byte after CRLF CRLF, or 0 when the block is incomplete.
 */
static size_t header_end(const uint8_t *data, size_t n)
{
    size_t i;

    if (n < 4) {
        return 0;
    }
    for (i = 0; i + 3 < n; i++) {
        if (data[i] == '\r' && data[i + 1] == '\n' && data[i + 2] == '\r' && data[i + 3] == '\n') {
            return i + 4;
        }
    }
    return 0;
}

/**
 * @brief Parse one request line and its headers.
 *
 * @param[in]  data    Header bytes, including the blank line
 * @param[in]  n       Count of @p data
 * @param[out] req     Request
 * @param[out] keep    Non-zero when another request may follow
 * @param[out] body_n  Content-Length, or 0 when the header is absent
 * @param[out] http11  Non-zero when the request line is HTTP/1.1
 * @param[out] chunked Non-zero when Transfer-Encoding is present
 * @return 0 on success, -1 when the request line or a header is malformed.
 */
static int parse_headers(const uint8_t *data, size_t n, struct connect_req *req, int *keep,
                         size_t *body_n, int *http11, int *chunked)
{
    const char *text = (const char *)data;
    const char *end;
    const char *sp1;
    const char *sp2;
    size_t line_n;
    size_t path_n;
    int has_len = 0;

    *keep = 1;
    *body_n = 0;
    *http11 = 0;
    *chunked = 0;
    memset(req, 0, sizeof(*req));
    end = memchr(text, '\n', n);
    if (end == NULL || end == text || end[-1] != '\r') {
        return -1;
    }
    line_n = (size_t)(end - 1 - text);
    sp1 = memchr(text, ' ', line_n);
    if (sp1 == NULL) {
        return -1;
    }
    sp2 = memchr(sp1 + 1, ' ', (size_t)(text + line_n - (sp1 + 1)));
    if (sp2 == NULL) {
        return -1;
    }
    if ((size_t)(sp1 - text) == 4 && memcmp(text, "POST", 4) == 0) {
        req->is_post = 1;
    }
    path_n = (size_t)(sp2 - (sp1 + 1));
    if (path_n > 0 && path_n < sizeof(req->path)) {
        memcpy(req->path, sp1 + 1, path_n);
        req->path[path_n] = '\0';
    }
    if ((size_t)(text + line_n - (sp2 + 1)) == 8 && memcmp(sp2 + 1, "HTTP/1.1", 8) == 0) {
        *http11 = 1;
    }
    text = end + 1;
    n -= (size_t)(text - (const char *)data);
    while (n >= 2 && !(text[0] == '\r' && text[1] == '\n')) {
        const char *colon;
        const char *nl;
        const char *value;
        size_t nlen;
        size_t vlen;

        nl = memchr(text, '\n', n);
        if (nl == NULL || nl == text || nl[-1] != '\r') {
            return -1;
        }
        colon = memchr(text, ':', (size_t)(nl - text));
        if (colon == NULL) {
            return -1;
        }
        nlen = (size_t)(colon - text);
        value = colon + 1;
        vlen = (size_t)(nl - 1 - value);
        if (apply_header(req, text, nlen, value, vlen, keep, &has_len, body_n, chunked) != 0) {
            return -1;
        }
        n -= (size_t)(nl + 1 - text);
        text = nl + 1;
    }
    return 0;
}

/**
 * @brief Reason phrase for a status this carrier writes.
 *
 * @param[in] status HTTP status
 * @return A static phrase.
 */
static const char *reason_for(int status)
{
    if (status == 200) {
        return "OK";
    }
    if (status == 400) {
        return "Bad Request";
    }
    if (status == 405) {
        return "Method Not Allowed";
    }
    if (status == 415) {
        return "Unsupported Media Type";
    }
    if (status == 429) {
        return "Too Many Requests";
    }
    if (status == 501) {
        return "Not Implemented";
    }
    if (status == 505) {
        return "HTTP Version Not Supported";
    }
    return "Internal Server Error";
}

/**
 * @brief Write one HTTP/1.1 response.
 *
 * @param[in,out] w    Worker
 * @param[in]     resp Response
 * @param[in]     keep Non-zero when Connection is keep-alive
 * @return 0 on success, -1 on a write error.
 */
static int write_response(struct connect_worker *w, const struct connect_resp *resp, int keep)
{
    char hdr[512];
    int n;

    n = snprintf(hdr, sizeof(hdr), "HTTP/1.1 %d %s\r\ncontent-length: %zu\r\nconnection: %s\r\n",
                 resp->http_status, reason_for(resp->http_status), resp->out_len,
                 keep != 0 ? "keep-alive" : "close");
    if (n < 0 || (size_t)n >= sizeof(hdr)) {
        return -1;
    }
    if (connect_write_all(w, (const uint8_t *)hdr, (size_t)n) != 0) {
        return -1;
    }
    if (resp->content_type != NULL) {
        n = snprintf(hdr, sizeof(hdr), "content-type: %s\r\n", resp->content_type);
        if (n < 0 || (size_t)n >= sizeof(hdr) ||
            connect_write_all(w, (const uint8_t *)hdr, (size_t)n) != 0) {
            return -1;
        }
    }
    if (resp->extra_name != NULL && resp->extra_value != NULL) {
        n = snprintf(hdr, sizeof(hdr), "%s: %s\r\n", resp->extra_name, resp->extra_value);
        if (n < 0 || (size_t)n >= sizeof(hdr) ||
            connect_write_all(w, (const uint8_t *)hdr, (size_t)n) != 0) {
            return -1;
        }
    }
    if (connect_write_all(w, (const uint8_t *)"\r\n", 2) != 0) {
        return -1;
    }
    if (resp->out_len == 0) {
        return 0;
    }
    return connect_write_all(w, resp->out, resp->out_len);
}

/**
 * @brief Write a fixed error and ask the peer to close.
 *
 * @param[in,out] w      Worker
 * @param[in]     status HTTP status
 * @return 0 on success, -1 on a write error.
 */
static int write_error(struct connect_worker *w, int status)
{
    struct connect_resp resp;

    memset(&resp, 0, sizeof(resp));
    resp.http_status = status;
    return write_response(w, &resp, 0);
}

/**
 * @brief Drop @p left body bytes, including bytes already in @p buf.
 *
 * @param[in,out] w    Worker
 * @param[in,out] buf  Buffer positioned at the first body byte
 * @param[in]     left Bytes still to drop
 * @return 0 on success, -1 on error.
 */
static int drain_body(struct connect_worker *w, struct h1_buf *buf, size_t left)
{
    while (left > 0) {
        size_t have;
        uint8_t scratch[512];
        ssize_t n;
        int ready;

        have = buf->len - buf->off;
        if (have > 0) {
            if (have > left) {
                have = left;
            }
            buf->off += have;
            left -= have;
            continue;
        }
        ready = wait_read(w);
        if (ready <= 0) {
            return -1;
        }
        have = left < sizeof(scratch) ? left : sizeof(scratch);
        n = connect_read_some(w, scratch, have);
        if (n <= 0) {
            return -1;
        }
        left -= (size_t)n;
    }
    return 0;
}

/**
 * @brief Copy a buffered body into @p req.
 *
 * @param[in,out] req    Request
 * @param[in]     data   Body bytes
 * @param[in]     body_n Content-Length
 */
static void take_body(struct connect_req *req, const uint8_t *data, size_t body_n)
{
    if (body_n > sizeof(req->body)) {
        req->too_large = 1;
        req->body_len = 0;
        return;
    }
    if (body_n > 0) {
        memcpy(req->body, data, body_n);
    }
    req->body_len = body_n;
}

/**
 * @brief Slide consumed bytes off the front of @p buf.
 *
 * @param[in,out] buf Buffer
 */
static void compact_buf(struct h1_buf *buf)
{
    if (buf->off == 0) {
        return;
    }
    if (buf->off < buf->len) {
        memmove(buf->data, buf->data + buf->off, buf->len - buf->off);
        buf->len -= buf->off;
    } else {
        buf->len = 0;
    }
    buf->off = 0;
}

/**
 * @brief Serve HTTP/1.1 Connect requests that already started in @p prefix.
 *
 * @param[in,out] w          Worker. fd is the accepted socket.
 * @param[in]     prefix     Bytes already read from the socket.
 * @param[in]     prefix_len Count of @p prefix.
 * @return 0 when the exchange finished, -1 on an error.
 */
int connect_h1_run(struct connect_worker *w, const uint8_t *prefix, size_t prefix_len)
{
    struct h1_buf buf;

    if (w == NULL || w->fd < 0 || prefix_len > sizeof(w->rx)) {
        return -1;
    }
    buf.data = w->rx;
    buf.cap = sizeof(w->rx);
    buf.len = 0;
    buf.off = 0;
    if (prefix_len > 0) {
        memcpy(buf.data, prefix, prefix_len);
        buf.len = prefix_len;
    }
    for (;;) {
        size_t hdr_n;
        size_t body_n = 0;
        int keep = 1;
        int http11 = 0;
        int chunked = 0;
        struct connect_req req;
        struct connect_resp resp;
        int filled;

        if (stopping(w) != 0) {
            return 0;
        }
        hdr_n = header_end(buf.data + buf.off, buf.len - buf.off);
        if (hdr_n == 0) {
            if (buf.len - buf.off >= H1_HDR_MAX) {
                (void)write_error(w, 400);
                return -1;
            }
            filled = fill_buf(w, &buf);
            if (filled < 0) {
                return -1;
            }
            if (filled == 0) {
                return buf.len == buf.off ? 0 : -1;
            }
            continue;
        }
        if (parse_headers(buf.data + buf.off, hdr_n, &req, &keep, &body_n, &http11, &chunked) !=
            0) {
            (void)write_error(w, 400);
            return -1;
        }
        if (http11 == 0) {
            (void)write_error(w, 505);
            return -1;
        }
        if (chunked != 0 || body_n > H1_DRAIN_MAX) {
            (void)write_error(w, chunked != 0 ? 501 : 429);
            return -1;
        }
        buf.off += hdr_n;
        if (body_n > sizeof(req.body)) {
            req.too_large = 1;
            if (drain_body(w, &buf, body_n) != 0) {
                return -1;
            }
        } else {
            while (buf.len - buf.off < body_n) {
                filled = fill_buf(w, &buf);
                if (filled <= 0) {
                    return -1;
                }
            }
            take_body(&req, buf.data + buf.off, body_n);
            buf.off += body_n;
        }
        connect_serve(&req, &resp, &w->mem);
        if (write_response(w, &resp, keep) != 0) {
            return -1;
        }
        compact_buf(&buf);
        if (keep == 0) {
            return 0;
        }
    }
}
