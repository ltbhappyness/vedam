/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "connect.h"

#include "platform/memory.h"
#include "vti/codec.h"

#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/**
 * @brief Worker waits for a connection, serves it, then waits again.
 *
 * @param[in] raw Worker
 * @return NULL.
 */
static void *worker_main(void *raw)
{
    struct connect_worker *worker = raw;
    struct connect_pool *pool = worker->pool;

    for (;;) {
        struct pollfd pfd;
        int wake;
        int pr;

        if (atomic_load_explicit(&pool->stop, memory_order_acquire) != 0) {
            break;
        }
        wake = vplatform_wake_fd(pool->wake);
        pfd.fd = wake;
        pfd.events = POLLIN;
        pr = poll(&pfd, 1, 50);
        if (pr < 0 && errno == EINTR) {
            continue;
        }
        if (atomic_load_explicit(&pool->stop, memory_order_acquire) != 0) {
            break;
        }
        if (worker->fd >= 0) {
            connect_h2_run(worker);
            if (worker->fd >= 0) {
                close(worker->fd);
                worker->fd = -1;
            }
            atomic_store_explicit(&worker->busy, 0, memory_order_release);
        }
    }
    return NULL;
}

/**
 * @brief Accept connections and hand each one to a free worker.
 *
 * A full pool closes the new connection at once.
 *
 * @param[in] raw Pool
 * @return NULL.
 */
static void *listen_main(void *raw)
{
    struct connect_pool *pool = raw;

    for (;;) {
        struct pollfd pfd[2];
        vuint32_t i;
        int nfd;
        int pr;
        int cfd;
        int claimed;

        if (atomic_load_explicit(&pool->stop, memory_order_acquire) != 0) {
            break;
        }
        nfd = 0;
        pfd[nfd].fd = pool->listen_fd;
        pfd[nfd].events = POLLIN;
        nfd++;
        pfd[nfd].fd = vplatform_wake_fd(pool->wake);
        pfd[nfd].events = POLLIN;
        nfd++;
        pr = poll(pfd, (nfds_t)nfd, 1000);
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
            vplatform_wake_clear(pool->wake);
        }
        if ((pfd[0].revents & POLLIN) == 0) {
            continue;
        }
        cfd = accept(pool->listen_fd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR || errno == EAGAIN) {
                continue;
            }
            break;
        }
        claimed = 0;
        for (i = 0; i < pool->worker_n; i++) {
            int idle = 0;

            if (atomic_compare_exchange_strong_explicit(
                    &pool->worker[i].busy, &idle, 1, memory_order_acq_rel, memory_order_acquire)) {
                pool->worker[i].fd = cfd;
                vplatform_wake_signal(pool->wake);
                claimed = 1;
                break;
            }
        }
        if (claimed == 0) {
            close(cfd);
        }
    }
    return NULL;
}

/**
 * @brief Bind @p address with getaddrinfo and write the chosen host:port.
 *
 * @param[in]  address  Host and port. An IPv6 host is in brackets.
 * @param[out] bound    Bound address
 * @param[in]  bound_cap Size of @p bound
 * @return Listening descriptor, or -1.
 */
int connect_bind_tcp(const char *address, char *bound, size_t bound_cap)
{
    struct addrinfo hints;
    struct addrinfo *list;
    struct addrinfo *it;
    char host[128];
    char port[16];
    const char *colon;
    const char *end;
    size_t host_len;
    int fd;
    int rc;
    int one;

    if (address == NULL || bound == NULL || bound_cap < 8) {
        return -1;
    }
    if (address[0] == '[') {
        end = strchr(address, ']');
        if (end == NULL || end[1] != ':') {
            return -1;
        }
        host_len = (size_t)(end - (address + 1));
        colon = end + 1;
    } else {
        colon = strrchr(address, ':');
        if (colon == NULL || colon == address) {
            return -1;
        }
        host_len = (size_t)(colon - address);
    }
    if (host_len == 0 || host_len >= sizeof(host) || colon[1] == '\0') {
        return -1;
    }
    memcpy(host, address[0] == '[' ? address + 1 : address, host_len);
    host[host_len] = '\0';
    if (strlen(colon + 1) >= sizeof(port)) {
        return -1;
    }
    memcpy(port, colon + 1, strlen(colon + 1) + 1);

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    rc = getaddrinfo(host, port, &hints, &list);
    if (rc != 0) {
        return -1;
    }
    fd = -1;
    for (it = list; it != NULL; it = it->ai_next) {
        fd = socket(it->ai_family, it->ai_socktype, it->ai_protocol);
        if (fd < 0) {
            continue;
        }
        one = 1;
        (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        if (bind(fd, it->ai_addr, it->ai_addrlen) == 0 && listen(fd, 16) == 0) {
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(list);
    if (fd < 0) {
        return -1;
    }
    {
        struct sockaddr_storage got;
        socklen_t got_len = sizeof(got);
        char num[NI_MAXSERV];
        char name[NI_MAXHOST];

        if (getsockname(fd, (struct sockaddr *)&got, &got_len) != 0) {
            close(fd);
            return -1;
        }
        rc = getnameinfo((struct sockaddr *)&got, got_len, name, sizeof(name), num, sizeof(num),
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
    return fd;
}

/**
 * @brief Allocate workers and streams, then start the listen thread.
 *
 * @param[in,out] pool      Pool. listen_fd is stored here.
 * @param[in]     listen_fd Listening socket
 * @return V_STATUS_SUCCESS, or V_STATUS_NO_MEMORY, or V_STATUS_FAILURE.
 */
v_status_t connect_pool_start(struct connect_pool *pool, int listen_fd)
{
    vuint32_t i;
    v_status_t st;

    if (pool == NULL || listen_fd < 0) {
        return V_STATUS_INVALID_PARAMETER;
    }
    pool->listen_fd = listen_fd;
    pool->worker_n = VEDAM_CONNECT_WORKERS;
    if (vplatform_wake_open(&pool->wake) != 0) {
        return V_STATUS_FAILURE;
    }
    pool->worker = vplatform_calloc(pool->worker_n, sizeof(*pool->worker));
    if (pool->worker == NULL) {
        st = V_STATUS_NO_MEMORY;
        goto out_wake;
    }
    for (i = 0; i < pool->worker_n; i++) {
        pool->worker[i].pool = pool;
        pool->worker[i].fd = -1;
        pool->worker[i].stream_n = VEDAM_CONNECT_STREAMS;
        pool->worker[i].stream =
            vplatform_calloc(pool->worker[i].stream_n, sizeof(*pool->worker[i].stream));
        pool->worker[i].mem.ws = vti_codec_ws_create();
        if (pool->worker[i].stream == NULL || pool->worker[i].mem.ws == NULL) {
            st = V_STATUS_NO_MEMORY;
            goto out_workers;
        }
        if (vplatform_thread_create(&pool->worker[i].thread, worker_main, &pool->worker[i]) != 0) {
            st = V_STATUS_FAILURE;
            goto out_workers;
        }
    }
    if (vplatform_thread_create(&pool->listen_thread, listen_main, pool) != 0) {
        st = V_STATUS_FAILURE;
        goto out_workers;
    }
    return V_STATUS_SUCCESS;

out_workers:
    atomic_store_explicit(&pool->stop, 1, memory_order_release);
    vplatform_wake_signal(pool->wake);
    for (i = 0; i < pool->worker_n; i++) {
        if (pool->worker[i].thread.handle != NULL) {
            (void)vplatform_thread_join(&pool->worker[i].thread);
        }
        vti_codec_ws_destroy(pool->worker[i].mem.ws);
        vplatform_free(pool->worker[i].stream);
    }
    vplatform_free(pool->worker);
    pool->worker = NULL;
out_wake:
    vplatform_wake_close(pool->wake);
    pool->wake = NULL;
    return st;
}

/**
 * @brief Stop the threads and free the workers. The listen socket stays open.
 *
 * @param[in,out] pool Pool from connect_pool_start
 */
void connect_pool_stop(struct connect_pool *pool)
{
    vuint32_t i;

    if (pool == NULL) {
        return;
    }
    atomic_store_explicit(&pool->stop, 1, memory_order_release);
    if (pool->wake != NULL) {
        vplatform_wake_signal(pool->wake);
    }
    if (pool->listen_thread.handle != NULL) {
        (void)vplatform_thread_join(&pool->listen_thread);
    }
    for (i = 0; pool->worker != NULL && i < pool->worker_n; i++) {
        if (pool->worker[i].fd >= 0) {
            close(pool->worker[i].fd);
            pool->worker[i].fd = -1;
        }
        if (pool->worker[i].thread.handle != NULL) {
            (void)vplatform_thread_join(&pool->worker[i].thread);
        }
        vti_codec_ws_destroy(pool->worker[i].mem.ws);
        vplatform_free(pool->worker[i].stream);
    }
    vplatform_free(pool->worker);
    pool->worker = NULL;
    vplatform_wake_close(pool->wake);
    pool->wake = NULL;
}
