/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#define _GNU_SOURCE

#include "vti/uds.h"

#include "platform/env.h"

#include <stdio.h>
#include <unistd.h>

#if !defined(__EMSCRIPTEN__)

#include "core/node.h"
#include "platform/platform.h"
#include "util/log.h"
#include "util/trace.h"
#include "vti/class_uuid.h"
#include "vti/codec.h"

#include <errno.h>
#include <poll.h>
#include <stdatomic.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

struct uds_listen;

struct uds_io {
    int listening;
    int fd;
    uint8_t *buf;
    vti_codec_ws_t *ws;
    struct vti_codec_mem mem;
    _Atomic vuint32_t busy;
    struct uds_listen *owner;
    vti_desc_t *self;
};

struct uds_listen {
    struct uds_io io;
    int wake_r;
    int wake_w;
    _Atomic int stop;
    _Atomic int live;
    vplatform_thread_t thread;
    int thread_on;
    char path[sizeof(((struct sockaddr_un *)0)->sun_path)];
};

/**
 * @brief Write this process's unix listen path into @p buf.
 *
 * @param[out] buf Buffer for the path
 * @param[in]  cap Size of @p buf, including the NUL
 * @return 0 on success, -1 when @p buf is too small or missing.
 */
int vti_uds_path(char *buf, size_t cap)
{
    const char *xdg;
    int n;

    if (buf == NULL || cap == 0) {
        return -1;
    }
    xdg = vplatform_getenv("XDG_RUNTIME_DIR");
    if (xdg != NULL && xdg[0] != '\0') {
        n = snprintf(buf, cap, "%s/vedam/vedamd.sock", xdg);
    } else {
        n = snprintf(buf, cap, "/tmp/vedam-%lu/vedamd.sock", (unsigned long)getuid());
    }
    if (n < 0 || (size_t)n >= cap) {
        return -1;
    }
    return 0;
}

/**
 * @brief Create the directory that holds @p path.
 *
 * @param[in] path Socket path
 * @return V_STATUS_SUCCESS or V_STATUS_FAILURE.
 */
static v_status_t ensure_dir(const char *path)
{
    char dir[sizeof(((struct sockaddr_un *)0)->sun_path)];
    char *slash;
    size_t len;

    len = strlen(path);
    if (len == 0 || len >= sizeof(dir)) {
        return V_STATUS_FAILURE;
    }
    vplatform_memcpy(dir, path, len + 1u);
    slash = strrchr(dir, '/');
    if (slash == NULL || slash == dir) {
        return V_STATUS_FAILURE;
    }
    *slash = '\0';
    if (mkdir(dir, 0700) != 0 && errno != EEXIST) {
        return V_STATUS_FAILURE;
    }
    if (chmod(dir, 0700) != 0) {
        return V_STATUS_FAILURE;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Read @p need bytes, or stop when @p stop is set.
 *
 * @param[in]  fd   Socket
 * @param[in]  wake Wake descriptor, or -1
 * @param[in]  stop Stop flag, or NULL
 * @param[out] dst  Destination
 * @param[in]  need Byte count
 * @return 1 when the bytes arrived, 0 when the peer closed, -1 on error.
 */
static int read_full(int fd, int wake, _Atomic int *stop, uint8_t *dst, size_t need)
{
    size_t got;

    got = 0;
    while (got < need) {
        struct pollfd pfd[2];
        ssize_t n;
        int nfd;
        int pr;

        if (stop != NULL && atomic_load_explicit(stop, memory_order_acquire) != 0) {
            return -1;
        }
        nfd = 1;
        pfd[0].fd = fd;
        pfd[0].events = POLLIN;
        pfd[0].revents = 0;
        if (wake >= 0) {
            pfd[1].fd = wake;
            pfd[1].events = POLLIN;
            pfd[1].revents = 0;
            nfd = 2;
        }
        pr = poll(pfd, (nfds_t)nfd, -1);
        if (stop != NULL && atomic_load_explicit(stop, memory_order_acquire) != 0) {
            return -1;
        }
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (wake >= 0 && (pfd[1].revents & POLLIN) != 0) {
            return -1;
        }
        if ((pfd[0].revents & (POLLERR | POLLNVAL)) != 0) {
            return -1;
        }
        if ((pfd[0].revents & (POLLIN | POLLHUP)) == 0) {
            continue;
        }
        n = read(fd, dst + got, need - got);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return got == 0 ? 0 : -1;
        }
        got += (size_t)n;
    }
    return 1;
}

/**
 * @brief Write @p need bytes.
 *
 * @param[in] fd   Socket
 * @param[in] src  Bytes
 * @param[in] need Byte count
 * @return 0 on success, -1 on error.
 */
static int write_full(int fd, const uint8_t *src, size_t need)
{
    size_t off;

    off = 0;
    while (off < need) {
        ssize_t n;

        n = send(fd, src + off, need - off, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
}

/**
 * @brief Read a class UUID, a verb id, and one gRPC message.
 *
 * @param[in]  fd      Socket
 * @param[in]  wake    Wake descriptor, or -1
 * @param[in]  stop    Stop flag, or NULL
 * @param[out] buf     Connection buffer
 * @param[in]  cap     Capacity of @p buf
 * @param[out] msg_off Offset of the Message inside @p buf
 * @param[out] msg_len Message length
 * @return 1 when the record arrived, 0 on close, -1 on error.
 */
static int read_record(int fd, int wake, _Atomic int *stop, uint8_t *buf, size_t cap,
                       size_t *msg_off, size_t *msg_len)
{
    vuint32_t len;
    int n;
    size_t prefix;

    prefix = (size_t)VTI_CODEC_RECORD_PREFIX + (size_t)VTI_CODEC_GRPC_HDR;
    if (cap < prefix) {
        return -1;
    }
    n = read_full(fd, wake, stop, buf, prefix);
    if (n <= 0) {
        return n;
    }
    if (buf[VTI_CODEC_RECORD_PREFIX] != 0) {
        return -1;
    }
    len = ((vuint32_t)buf[VTI_CODEC_RECORD_PREFIX + 1] << 24) |
          ((vuint32_t)buf[VTI_CODEC_RECORD_PREFIX + 2] << 16) |
          ((vuint32_t)buf[VTI_CODEC_RECORD_PREFIX + 3] << 8) |
          (vuint32_t)buf[VTI_CODEC_RECORD_PREFIX + 4];
    if (prefix + (size_t)len > cap) {
        return -1;
    }
    if (len > 0) {
        n = read_full(fd, wake, stop, buf + prefix, len);
        if (n <= 0) {
            return -1;
        }
    }
    *msg_off = prefix;
    *msg_len = len;
    return 1;
}

/**
 * @brief Write the class UUID, the verb id, and one gRPC message.
 *
 * @param[in]     fd    Socket
 * @param[in,out] buf   Connection buffer. The Message already sits at offset 22.
 * @param[in]     cap   Capacity of @p buf
 * @param[in]     uuid  Sixteen class bytes
 * @param[in]     verb  Verb id
 * @param[in]     body  Message length
 * @return 0 on success, -1 on error.
 */
static int write_record(int fd, uint8_t *buf, size_t cap, const uint8_t *uuid, v_verb_t verb,
                        size_t body)
{
    size_t framed;
    v_status_t st;

    if (uuid == NULL || cap < (size_t)VTI_CODEC_RECORD_PREFIX + (size_t)VTI_CODEC_GRPC_HDR + body) {
        return -1;
    }
    vplatform_memcpy(buf, uuid, VTI_CODEC_UUID_LEN);
    buf[VTI_CODEC_UUID_LEN] = (uint8_t)verb;
    st = vti_codec_grpc_frame(buf + VTI_CODEC_RECORD_PREFIX, cap - VTI_CODEC_RECORD_PREFIX, body,
                              &framed);
    if (st != V_STATUS_SUCCESS) {
        return -1;
    }
    return write_full(fd, buf, (size_t)VTI_CODEC_RECORD_PREFIX + framed);
}

/**
 * @brief Decode one record, dispatch it, and write the reply record.
 *
 * @param[in,out] io Connection context
 * @return V_STATUS_SUCCESS, or the serve status.
 */
static v_status_t serve_request(struct uds_io *io)
{
    uint8_t uuid[VTI_CODEC_UUID_LEN];
    size_t msg_off;
    size_t msg_len;
    size_t payload;
    v_verb_t verb;
    v_status_t st;
    v_status_t overall;
    int n;

    n = read_record(io->fd, io->owner->wake_r, &io->owner->stop, io->buf, VTI_CODEC_BUF_SIZE,
                    &msg_off, &msg_len);
    if (n <= 0) {
        return V_STATUS_FAILURE;
    }
    vplatform_memcpy(uuid, io->buf, VTI_CODEC_UUID_LEN);
    verb = (v_verb_t)io->buf[VTI_CODEC_UUID_LEN];
    st = vti_codec_serve(uuid, verb, io->buf + msg_off, msg_len,
                         io->buf + VTI_CODEC_RECORD_PREFIX + VTI_CODEC_GRPC_HDR,
                         VTI_CODEC_BUF_SIZE - VTI_CODEC_RECORD_PREFIX - VTI_CODEC_GRPC_HDR,
                         &payload, &overall, &io->mem);
    if (st != V_STATUS_SUCCESS) {
        vlog_error("uds serve %d", (int)st);
        return st;
    }
    if (write_record(io->fd, io->buf, VTI_CODEC_BUF_SIZE, uuid, verb, payload) != 0) {
        return V_STATUS_FAILURE;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Serve requests on one accepted connection until it closes.
 *
 * @param[in,out] io Connection context
 */
static void serve_conn(struct uds_io *io)
{
    while (atomic_load_explicit(&io->owner->stop, memory_order_acquire) == 0) {
        if (serve_request(io) != V_STATUS_SUCCESS) {
            return;
        }
    }
}

/**
 * @brief Free a connection after its slot is cleared.
 *
 * @param[in,out] io Connection context
 */
static void conn_release(struct uds_io *io)
{
    vedam_t *node;
    struct uds_listen *ln;
    vti_desc_t *desc;

    ln = io->owner;
    desc = io->self;
    node = vedam_node();
    if (node != NULL && desc != NULL) {
        vti_link_clear_conn(&node->link[VTI_LINK_IPC], desc);
    }
    if (io->fd >= 0) {
        close(io->fd);
        io->fd = -1;
    }
    vti_codec_ws_destroy(io->ws);
    vplatform_free(io->buf);
    vplatform_free(io);
    vplatform_free(desc);
    if (ln != NULL) {
        atomic_fetch_sub_explicit(&ln->live, 1, memory_order_acq_rel);
    }
}

/**
 * @brief Serve one accepted socket, then release it.
 *
 * @param[in] arg Connection context
 * @return NULL
 */
static void *conn_main(void *arg)
{
    struct uds_io *io;

    io = (struct uds_io *)arg;
    serve_conn(io);
    conn_release(io);
    return NULL;
}

/**
 * @brief Give an accepted socket its own buffer and serve it on another thread.
 *
 * @param[in,out] ln Listen context
 * @param[in]     fd Accepted socket. Closed when this returns an error.
 * @return V_STATUS_SUCCESS, or the append or allocation status.
 */
static v_status_t start_conn(struct uds_listen *ln, int fd)
{
    struct uds_io *io;
    vti_desc_t *desc;
    vedam_t *node;
    vplatform_thread_t thread;
    v_status_t st;
    int rc;

    node = vedam_node();
    if (node == NULL) {
        close(fd);
        return V_STATUS_UNINITIALIZED;
    }
    io = vplatform_calloc(1, sizeof(*io));
    desc = vplatform_calloc(1, sizeof(*desc));
    if (io == NULL || desc == NULL) {
        vplatform_free(io);
        vplatform_free(desc);
        close(fd);
        return V_STATUS_NO_MEMORY;
    }
    io->fd = fd;
    io->owner = ln;
    io->self = desc;
    io->buf = vplatform_calloc(1, VTI_CODEC_BUF_SIZE);
    io->ws = vti_codec_ws_create();
    io->mem.ws = io->ws;
    if (io->buf == NULL || io->ws == NULL) {
        vti_codec_ws_destroy(io->ws);
        vplatform_free(io->buf);
        vplatform_free(io);
        vplatform_free(desc);
        close(fd);
        return V_STATUS_NO_MEMORY;
    }
    desc->ops = &vti_uds_ops;
    desc->ctx = io;
    desc->link = VTI_LINK_IPC;
    desc->kind = VTI_CARRIER_KIND_UDS;
    st = vti_link_add_conn(&node->link[VTI_LINK_IPC], desc, 1);
    if (st != V_STATUS_SUCCESS) {
        vlog_error("uds accept append %d", (int)st);
        vti_codec_ws_destroy(io->ws);
        vplatform_free(io->buf);
        vplatform_free(io);
        vplatform_free(desc);
        close(fd);
        return st;
    }
    atomic_fetch_add_explicit(&ln->live, 1, memory_order_acq_rel);
    rc = vplatform_thread_create(&thread, conn_main, io);
    if (rc != 0) {
        atomic_fetch_sub_explicit(&ln->live, 1, memory_order_acq_rel);
        vti_link_clear_conn(&node->link[VTI_LINK_IPC], desc);
        vti_codec_ws_destroy(io->ws);
        vplatform_free(io->buf);
        vplatform_free(io);
        vplatform_free(desc);
        close(fd);
        return V_STATUS_FAILURE;
    }
    if (vplatform_thread_detach(&thread) != 0) {
        vlog_error("uds accept detach");
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Accept one connection, or -1 when the listener is stopping.
 *
 * @param[in,out] ln Listen context
 * @return An accepted socket, or -1.
 */
static int accept_one(struct uds_listen *ln)
{
    for (;;) {
        struct pollfd pfd[2];
        int fd;
        int pr;

        if (atomic_load_explicit(&ln->stop, memory_order_acquire) != 0) {
            return -1;
        }
        pfd[0].fd = ln->io.fd;
        pfd[0].events = POLLIN;
        pfd[0].revents = 0;
        pfd[1].fd = ln->wake_r;
        pfd[1].events = POLLIN;
        pfd[1].revents = 0;
        pr = poll(pfd, 2, -1);
        if (atomic_load_explicit(&ln->stop, memory_order_acquire) != 0) {
            return -1;
        }
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if ((pfd[1].revents & POLLIN) != 0) {
            return -1;
        }
        if ((pfd[0].revents & POLLIN) == 0) {
            continue;
        }
        fd = accept4(ln->io.fd, NULL, NULL, SOCK_CLOEXEC);
        if (fd < 0) {
            if (errno == EINTR || errno == EAGAIN) {
                continue;
            }
            return -1;
        }
        return fd;
    }
}

/**
 * @brief Accept and hand each connection to its own thread.
 *
 * @param[in] arg Listen context
 * @return NULL
 */
static void *uds_worker(void *arg)
{
    struct uds_listen *ln;

    ln = (struct uds_listen *)arg;
    while (atomic_load_explicit(&ln->stop, memory_order_acquire) == 0) {
        int conn;
        v_status_t st;

        conn = accept_one(ln);
        if (conn < 0) {
            break;
        }
        st = start_conn(ln, conn);
        if (st != V_STATUS_SUCCESS) {
            vlog_error("uds accept %d", (int)st);
        }
    }
    return NULL;
}

/**
 * @brief Stop the listen thread, unlink the socket, and free the context.
 *
 * @param[in,out] desc Transport descriptor
 * @return V_STATUS_SUCCESS.
 */
static v_status_t uds_close(vti_desc_t *desc)
{
    struct uds_io *io;
    struct uds_listen *ln;
    char bit;

    if (desc == NULL || desc->ctx == NULL) {
        return V_STATUS_SUCCESS;
    }
    io = (struct uds_io *)desc->ctx;
    if (io->listening) {
        ln = (struct uds_listen *)desc->ctx;
        if (ln->thread_on) {
            atomic_store_explicit(&ln->stop, 1, memory_order_release);
            bit = 1;
            if (ln->wake_w >= 0) {
                (void)write(ln->wake_w, &bit, 1);
            }
            (void)vplatform_thread_join(&ln->thread);
            ln->thread_on = 0;
        }
        while (atomic_load_explicit(&ln->live, memory_order_acquire) != 0) {
            struct pollfd idle;

            idle.fd = ln->wake_r;
            idle.events = 0;
            idle.revents = 0;
            (void)poll(&idle, 1, 10);
        }
        if (ln->path[0] != '\0') {
            (void)unlink(ln->path);
        }
        if (ln->wake_r >= 0) {
            close(ln->wake_r);
        }
        if (ln->wake_w >= 0) {
            close(ln->wake_w);
        }
    }
    if (io->fd >= 0) {
        close(io->fd);
    }
    vti_codec_ws_destroy(io->ws);
    vplatform_free(io->buf);
    vplatform_free(io);
    desc->ctx = NULL;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Bind the fixed vedamd socket and start the accept thread.
 *
 * @param[in,out] desc    Transport descriptor
 * @param[in]     address Ignored. The path is vti_uds_path.
 * @return V_STATUS_SUCCESS, V_STATUS_NO_MEMORY, or V_STATUS_FAILURE.
 */
static v_status_t uds_listen(vti_desc_t *desc, const char *address)
{
    struct uds_listen *ln;
    struct sockaddr_un addr;
    int fds[2];
    int rc;

    (void)address;
    if (desc == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    ln = vplatform_calloc(1, sizeof(*ln));
    if (ln == NULL) {
        return V_STATUS_NO_MEMORY;
    }
    ln->io.fd = -1;
    ln->wake_r = -1;
    ln->wake_w = -1;
    ln->io.listening = 1;
    desc->ctx = ln;

    if (vti_uds_path(ln->path, sizeof(ln->path)) != 0) {
        uds_close(desc);
        return V_STATUS_FAILURE;
    }
    if (ensure_dir(ln->path) != V_STATUS_SUCCESS) {
        uds_close(desc);
        return V_STATUS_FAILURE;
    }
    (void)unlink(ln->path);

    ln->io.fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (ln->io.fd < 0) {
        uds_close(desc);
        return V_STATUS_FAILURE;
    }
    vplatform_memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    vplatform_strlcpy(addr.sun_path, ln->path, sizeof(addr.sun_path));
    if (bind(ln->io.fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        uds_close(desc);
        return V_STATUS_FAILURE;
    }
    if (listen(ln->io.fd, 16) != 0) {
        uds_close(desc);
        return V_STATUS_FAILURE;
    }
    if (chmod(ln->path, 0600) != 0) {
        uds_close(desc);
        return V_STATUS_FAILURE;
    }

    if (pipe(fds) != 0) {
        uds_close(desc);
        return V_STATUS_FAILURE;
    }
    ln->wake_r = fds[0];
    ln->wake_w = fds[1];

    rc = vplatform_thread_create(&ln->thread, uds_worker, ln);
    if (rc != 0) {
        uds_close(desc);
        return V_STATUS_FAILURE;
    }
    ln->thread_on = 1;
    vlog_info("uds listen %s", ln->path);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Accept stays on the listen thread.
 *
 * @param[in]  desc   Listen descriptor
 * @param[out] client Unused
 * @return V_STATUS_NOT_IMPLEMENTED.
 */
static v_status_t uds_accept(vti_desc_t *desc, vti_desc_t **client)
{
    (void)desc;
    (void)client;
    return V_STATUS_NOT_IMPLEMENTED;
}

/**
 * @brief Connect to @p address, or to vti_uds_path when @p address is empty.
 *
 * @param[in,out] desc    Transport descriptor
 * @param[in]     address Socket path, or NULL
 * @return V_STATUS_SUCCESS, V_STATUS_NO_MEMORY, or V_STATUS_FAILURE.
 */
static v_status_t uds_connect(vti_desc_t *desc, const char *address)
{
    struct uds_io *io;
    struct sockaddr_un addr;
    char path[sizeof(addr.sun_path)];
    const char *use;

    if (desc == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (address != NULL && address[0] != '\0') {
        use = address;
    } else if (vti_uds_path(path, sizeof(path)) != 0) {
        return V_STATUS_FAILURE;
    } else {
        use = path;
    }
    if (strlen(use) >= sizeof(addr.sun_path)) {
        return V_STATUS_FAILURE;
    }

    io = vplatform_calloc(1, sizeof(*io));
    if (io == NULL) {
        return V_STATUS_NO_MEMORY;
    }
    io->fd = -1;
    io->buf = vplatform_calloc(1, VTI_CODEC_BUF_SIZE);
    io->ws = vti_codec_ws_create();
    if (io->buf == NULL || io->ws == NULL) {
        vti_codec_ws_destroy(io->ws);
        vplatform_free(io->buf);
        vplatform_free(io);
        return V_STATUS_NO_MEMORY;
    }
    io->fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (io->fd < 0) {
        vti_codec_ws_destroy(io->ws);
        vplatform_free(io->buf);
        vplatform_free(io);
        return V_STATUS_FAILURE;
    }
    vplatform_memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    vplatform_strlcpy(addr.sun_path, use, sizeof(addr.sun_path));
    if (connect(io->fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(io->fd);
        vti_codec_ws_destroy(io->ws);
        vplatform_free(io->buf);
        vplatform_free(io);
        return V_STATUS_FAILURE;
    }
    desc->ctx = io;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Send one codec frame and decode the reply into @p msg.
 *
 * @param[in]     desc Connected descriptor
 * @param[in,out] msg  Call and reply message
 * @return The peer status, or a local failure.
 */
static v_status_t uds_call(vti_desc_t *desc, vii_msg_t *msg)
{
    struct uds_io *io;
    const uint8_t *uuid;
    size_t body;
    size_t msg_off;
    size_t msg_len;
    vuint32_t zero;
    v_status_t st;
    v_status_t overall;
    int held;
    int n;

    vtrace_enter();
    held = 0;
    io = NULL;
    if (desc == NULL || desc->ctx == NULL || msg == NULL || msg->msg == NULL) {
        vlog_error("uds call arguments");
        st = V_STATUS_INVALID_PARAMETER;
        goto out;
    }
    io = (struct uds_io *)desc->ctx;
    if (io->listening || io->fd < 0 || io->buf == NULL || io->ws == NULL) {
        vlog_error("uds call descriptor");
        st = V_STATUS_INVALID_PARAMETER;
        goto out;
    }
    zero = 0;
    if (!atomic_compare_exchange_strong_explicit(&io->busy, &zero, 1u, memory_order_acq_rel,
                                                 memory_order_acquire)) {
        vlog_error("uds call overlapped");
        st = V_STATUS_TRY_AGAIN;
        goto out;
    }
    held = 1;
    uuid = vti_class_uuid_bytes(msg->class_id);
    if (uuid == NULL) {
        st = V_STATUS_NOT_IMPLEMENTED;
        goto out;
    }
    st = vti_codec_encode(
        msg, V_STATUS_SUCCESS, 0, io->buf + VTI_CODEC_RECORD_PREFIX + VTI_CODEC_GRPC_HDR,
        VTI_CODEC_BUF_SIZE - VTI_CODEC_RECORD_PREFIX - VTI_CODEC_GRPC_HDR, &body, io->ws);
    if (st != V_STATUS_SUCCESS) {
        vlog_error("uds call encode %d", (int)st);
        goto out;
    }
    if (write_record(io->fd, io->buf, VTI_CODEC_BUF_SIZE, uuid, msg->verb, body) != 0) {
        vlog_error("uds call write");
        st = V_STATUS_FAILURE;
        goto out;
    }
    n = read_record(io->fd, -1, NULL, io->buf, VTI_CODEC_BUF_SIZE, &msg_off, &msg_len);
    if (n <= 0) {
        vlog_error("uds call read");
        st = V_STATUS_FAILURE;
        goto out;
    }
    st = vti_codec_decode(io->buf + msg_off, msg_len, msg, &overall, io->ws, NULL);
    if (st != V_STATUS_SUCCESS) {
        vlog_error("uds call decode %d", (int)st);
        goto out;
    }
    st = overall;

out:
    if (held) {
        atomic_store_explicit(&io->busy, 0u, memory_order_release);
    }
    vtrace_exit();
    return st;
}

const vti_ops_t vti_uds_ops = {
    .close = uds_close,
    .listen = uds_listen,
    .accept = uds_accept,
    .connect = uds_connect,
    .call = uds_call,
};

#else /* __EMSCRIPTEN__ */

/**
 * @brief Write this process's unix listen path into @p buf.
 *
 * @param[out] buf Buffer for the path
 * @param[in]  cap Size of @p buf, including the NUL
 * @return 0 on success, -1 when @p buf is too small or missing.
 */
int vti_uds_path(char *buf, size_t cap)
{
    const char *xdg;
    int n;

    if (buf == NULL || cap == 0) {
        return -1;
    }
    xdg = vplatform_getenv("XDG_RUNTIME_DIR");
    if (xdg != NULL && xdg[0] != '\0') {
        n = snprintf(buf, cap, "%s/vedam/vedamd.sock", xdg);
    } else {
        n = snprintf(buf, cap, "/tmp/vedam-%lu/vedamd.sock", (unsigned long)getuid());
    }
    if (n < 0 || (size_t)n >= cap) {
        return -1;
    }
    return 0;
}

/**
 * @brief Close is a no-op in this module.
 *
 * @param[in] desc Transport descriptor
 * @return V_STATUS_SUCCESS.
 */
static v_status_t uds_close(vti_desc_t *desc)
{
    (void)desc;
    return V_STATUS_SUCCESS;
}

/**
 * @brief This module does not open a unix socket.
 *
 * @param[in] desc    Transport descriptor
 * @param[in] address Unused
 * @return V_STATUS_NOT_SUPPORTED.
 */
static v_status_t uds_unsupported(vti_desc_t *desc, const char *address)
{
    (void)desc;
    (void)address;
    return V_STATUS_NOT_SUPPORTED;
}

/**
 * @brief This module does not accept a unix socket.
 *
 * @param[in]  desc   Transport descriptor
 * @param[out] client Unused
 * @return V_STATUS_NOT_SUPPORTED.
 */
static v_status_t uds_no_accept(vti_desc_t *desc, vti_desc_t **client)
{
    (void)desc;
    (void)client;
    return V_STATUS_NOT_SUPPORTED;
}

/**
 * @brief This module does not call over a unix socket.
 *
 * @param[in]     desc Transport descriptor
 * @param[in,out] msg  Call message
 * @return V_STATUS_NOT_SUPPORTED.
 */
static v_status_t uds_no_call(vti_desc_t *desc, vii_msg_t *msg)
{
    (void)desc;
    (void)msg;
    return V_STATUS_NOT_SUPPORTED;
}

const vti_ops_t vti_uds_ops = {
    .close = uds_close,
    .listen = uds_unsupported,
    .accept = uds_no_accept,
    .connect = uds_unsupported,
    .call = uds_no_call,
};

#endif /* __EMSCRIPTEN__ */
