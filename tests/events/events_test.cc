/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
extern "C" {
#include "events/events.h"
}

#include <gtest/gtest.h>

#include <atomic>
#include <cstring>
#include <poll.h>
#include <thread>
#include <unistd.h>

namespace
{

struct seen {
    std::atomic<int> calls;
    int order;
    vuint32_t id;
    vuint32_t len;
    char bytes[32];
    vevent_t *ev;
    v_status_t status;
};

extern "C" void on_event(vuint32_t id, const void *msg, vuint32_t len, void *user)
{
    auto *box = static_cast<seen *>(user);

    box->id = id;
    box->len = len;
    if (len > 0 && len < sizeof(box->bytes) && msg != nullptr) {
        std::memcpy(box->bytes, msg, len);
        box->bytes[len] = '\0';
    }
    box->calls.fetch_add(1);
}

extern "C" void on_first(vuint32_t id, const void *msg, vuint32_t len, void *user)
{
    auto *box = static_cast<seen *>(user);

    (void)id;
    (void)msg;
    (void)len;
    box->order = 1;
    box->calls.fetch_add(1);
}

extern "C" void on_second(vuint32_t id, const void *msg, vuint32_t len, void *user)
{
    auto *box = static_cast<seen *>(user);

    (void)id;
    (void)msg;
    (void)len;
    if (box->order == 1) {
        box->order = 2;
    }
    box->calls.fetch_add(1);
}

extern "C" void on_unregister(vuint32_t id, const void *msg, vuint32_t len, void *user)
{
    auto *box = static_cast<seen *>(user);

    (void)msg;
    (void)len;
    box->calls.fetch_add(1);
    (void)vevent_unregister(box->ev, id, on_unregister);
}

extern "C" void on_post(vuint32_t id, const void *msg, vuint32_t len, void *user)
{
    auto *box = static_cast<seen *>(user);

    (void)id;
    (void)msg;
    (void)len;
    box->status = vevent_post(box->ev, 1, "x", 1);
    box->calls.fetch_add(1);
}

extern "C" void on_hold(vuint32_t id, const void *msg, vuint32_t len, void *user)
{
    auto *gate = static_cast<std::atomic<int> *>(user);

    (void)id;
    (void)msg;
    (void)len;
    gate->store(1);
    while (gate->load() == 1) {
    }
}

vevent_cfg_t caller_cfg(vuint32_t depth, vuint32_t msg_size)
{
    vevent_cfg_t cfg = {};

    cfg.queue_depth = depth;
    cfg.msg_size = msg_size;
    cfg.id_cap = 8;
    cfg.wake = VEVENT_WAKE_CALLER;
    cfg.wake_gap_us = 0;
    return cfg;
}

TEST(Events, EmptyOtherQueueStaysEmpty)
{
    vevent_cfg_t cfg = caller_cfg(8, 32);
    vevent_t *one = nullptr;
    vevent_t *two = nullptr;
    seen box = {};

    ASSERT_EQ(vevent_open(&cfg, &one), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_open(&cfg, &two), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_register(one, 3, on_event, &box), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_post(one, 3, "ab", 2), V_STATUS_SUCCESS);
    EXPECT_EQ(vevent_count(one), 1u);
    EXPECT_EQ(vevent_count(two), 0u);
    EXPECT_EQ(vevent_dispatch(two), V_STATUS_SUCCESS);
    EXPECT_EQ(box.calls.load(), 0);
    ASSERT_EQ(vevent_dispatch(one), V_STATUS_SUCCESS);
    EXPECT_EQ(box.id, 3u);
    EXPECT_EQ(box.len, 2u);
    EXPECT_EQ(std::memcmp(box.bytes, "ab", 2), 0);
    vevent_close(one);
    vevent_close(two);
}

TEST(Events, BoundsIdCap)
{
    vevent_cfg_t cfg = caller_cfg(8, 16);
    vevent_t *ev = nullptr;

    cfg.id_cap = 2;
    ASSERT_EQ(vevent_open(&cfg, &ev), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_register(ev, 0, on_event, nullptr), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_register(ev, 1, on_event, nullptr), V_STATUS_SUCCESS);
    EXPECT_EQ(vevent_register(ev, 2, on_event, nullptr), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vevent_post(ev, 2, "a", 1), V_STATUS_INVALID_PARAMETER);
    vevent_close(ev);
}

TEST(Events, BoundsFull)
{
    vevent_cfg_t cfg = caller_cfg(2, 8);
    vevent_t *ev = nullptr;

    ASSERT_EQ(vevent_open(&cfg, &ev), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_post(ev, 1, "a", 1), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_post(ev, 1, "b", 1), V_STATUS_SUCCESS);
    EXPECT_EQ(vevent_post(ev, 1, "c", 1), V_STATUS_BUFFER_FULL);
    EXPECT_EQ(vevent_count(ev), 2u);
    vevent_close(ev);
}

TEST(Events, BasicTwoCallbacksInOrder)
{
    vevent_cfg_t cfg = caller_cfg(8, 16);
    vevent_t *ev = nullptr;
    seen box = {};

    ASSERT_EQ(vevent_open(&cfg, &ev), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_register(ev, 7, on_first, &box), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_register(ev, 7, on_second, &box), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_post(ev, 7, "z", 1), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_dispatch(ev), V_STATUS_SUCCESS);
    EXPECT_EQ(box.calls.load(), 2);
    EXPECT_EQ(box.order, 2);
    vevent_close(ev);
}

TEST(Events, NegativeNullAndLength)
{
    vevent_cfg_t cfg = caller_cfg(8, 4);
    vevent_t *ev = nullptr;

    EXPECT_EQ(vevent_open(nullptr, &ev), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vevent_open(&cfg, nullptr), V_STATUS_INVALID_PARAMETER);
    cfg.id_cap = 0;
    EXPECT_EQ(vevent_open(&cfg, &ev), V_STATUS_INVALID_PARAMETER);
    cfg = caller_cfg(8, 4);
    cfg.wake = VEVENT_WAKE_TIMER;
    cfg.timer_us = 0;
    EXPECT_EQ(vevent_open(&cfg, &ev), V_STATUS_INVALID_PARAMETER);
    cfg = caller_cfg(8, 4);
    ASSERT_EQ(vevent_open(&cfg, &ev), V_STATUS_SUCCESS);
    EXPECT_EQ(vevent_register(ev, 1, nullptr, nullptr), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vevent_post(ev, 0, nullptr, 1), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vevent_post(ev, 0, "abcd", 5), V_STATUS_INVALID_PARAMETER);
    ASSERT_EQ(vevent_post(ev, 0, "abcd", 4), V_STATUS_SUCCESS);
    EXPECT_EQ(vevent_post(nullptr, 0, "a", 1), V_STATUS_INVALID_PARAMETER);
    EXPECT_GE(vevent_fd(ev), 0);
    EXPECT_EQ(vevent_wait(ev, 0), V_STATUS_SUCCESS);
    vevent_close(ev);
    vevent_close(nullptr);
}

TEST(Events, CornerUnregisterDuringDispatch)
{
    vevent_cfg_t cfg = caller_cfg(8, 16);
    vevent_t *ev = nullptr;
    seen box = {};

    ASSERT_EQ(vevent_open(&cfg, &ev), V_STATUS_SUCCESS);
    box.ev = ev;
    ASSERT_EQ(vevent_register(ev, 4, on_unregister, &box), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_register(ev, 4, on_second, &box), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_post(ev, 4, "q", 1), V_STATUS_SUCCESS);
    EXPECT_EQ(vevent_dispatch(ev), V_STATUS_TRY_AGAIN);
    EXPECT_EQ(box.calls.load(), 1);
    vevent_close(ev);
}

TEST(Events, CornerCallbackCannotPost)
{
    vevent_cfg_t cfg = caller_cfg(8, 16);
    vevent_t *ev = nullptr;
    seen box = {};

    box.status = V_STATUS_SUCCESS;
    ASSERT_EQ(vevent_open(&cfg, &ev), V_STATUS_SUCCESS);
    box.ev = ev;
    ASSERT_EQ(vevent_register(ev, 4, on_post, &box), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_post(ev, 4, "q", 1), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_dispatch(ev), V_STATUS_SUCCESS);
    EXPECT_EQ(box.status, V_STATUS_INVALID_PARAMETER);
    vevent_close(ev);
}

TEST(Events, CornerSecondDispatch)
{
    vevent_cfg_t cfg = caller_cfg(8, 16);
    vevent_t *ev = nullptr;
    std::atomic<int> gate{0};
    v_status_t first = V_STATUS_FAILURE;

    ASSERT_EQ(vevent_open(&cfg, &ev), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_register(ev, 4, on_hold, &gate), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_post(ev, 4, "q", 1), V_STATUS_SUCCESS);
    std::thread worker([&] { first = vevent_dispatch(ev); });
    for (int i = 0; i < 1000 && gate.load() == 0; i++) {
        poll(nullptr, 0, 1);
    }
    ASSERT_EQ(gate.load(), 1);
    EXPECT_EQ(vevent_dispatch(ev), V_STATUS_TRY_AGAIN);
    gate.store(2);
    worker.join();
    EXPECT_EQ(first, V_STATUS_SUCCESS);
    vevent_close(ev);
}

TEST(Events, BasicCallerFd)
{
    vevent_cfg_t cfg = caller_cfg(8, 32);
    vevent_t *ev = nullptr;
    struct pollfd pfd;
    seen box = {};
    int fd;

    cfg.wake = VEVENT_WAKE_CALLER;
    ASSERT_EQ(vevent_open(&cfg, &ev), V_STATUS_SUCCESS);
    fd = vevent_fd(ev);
    ASSERT_GE(fd, 0);
    pfd.fd = fd;
    pfd.events = POLLIN;
    ASSERT_EQ(poll(&pfd, 1, 0), 0);
    ASSERT_EQ(vevent_register(ev, 4, on_event, &box), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_post(ev, 4, "p", 1), V_STATUS_SUCCESS);
    ASSERT_EQ(poll(&pfd, 1, 1000), 1);
    EXPECT_NE(pfd.revents & POLLIN, 0);
    ASSERT_EQ(vevent_dispatch(ev), V_STATUS_SUCCESS);
    EXPECT_EQ(box.id, 4u);
    EXPECT_STREQ(box.bytes, "p");
    pfd.revents = 0;
    EXPECT_EQ(poll(&pfd, 1, 0), 0);
    vevent_close(ev);
}

TEST(Events, BasicWakeCoalesce)
{
    vevent_cfg_t cfg = caller_cfg(8, 16);
    vevent_t *ev = nullptr;
    uint64_t count = 0;
    int fd;

    cfg.wake_gap_us = 1000000;
    ASSERT_EQ(vevent_open(&cfg, &ev), V_STATUS_SUCCESS);
    fd = vevent_fd(ev);
    ASSERT_GE(fd, 0);
    ASSERT_EQ(vevent_post(ev, 1, "a", 1), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_post(ev, 1, "b", 1), V_STATUS_SUCCESS);
    ASSERT_EQ(read(fd, &count, sizeof(count)), static_cast<ssize_t>(sizeof(count)));
    EXPECT_EQ(count, 1u);
    vevent_close(ev);
}

TEST(Events, BasicThreadWakesCallback)
{
    vevent_cfg_t cfg = caller_cfg(8, 32);
    vevent_t *ev = nullptr;
    seen box = {};
    int i;

    cfg.wake = VEVENT_WAKE_THREAD;
    ASSERT_EQ(vevent_open(&cfg, &ev), V_STATUS_SUCCESS);
    EXPECT_EQ(vevent_fd(ev), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vevent_wait(ev, 0), V_STATUS_INVALID_PARAMETER);
    ASSERT_EQ(vevent_register(ev, 1, on_event, &box), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_post(ev, 1, "th", 2), V_STATUS_SUCCESS);
    for (i = 0; i < 100 && box.calls.load() == 0; i++) {
        poll(nullptr, 0, 10);
    }
    EXPECT_GE(box.calls.load(), 1);
    EXPECT_STREQ(box.bytes, "th");
    vevent_close(ev);
}

TEST(Events, BasicTimerFdReadable)
{
    vevent_cfg_t cfg = caller_cfg(8, 16);
    vevent_t *ev = nullptr;
    struct pollfd pfd;
    int fd;

    cfg.wake = VEVENT_WAKE_TIMER;
    cfg.timer_us = 20000;
    ASSERT_EQ(vevent_open(&cfg, &ev), V_STATUS_SUCCESS);
    fd = vevent_fd(ev);
    ASSERT_GE(fd, 0);
    pfd.fd = fd;
    pfd.events = POLLIN;
    ASSERT_EQ(poll(&pfd, 1, 1000), 1);
    EXPECT_NE(pfd.revents & POLLIN, 0);
    vevent_close(ev);
}

TEST(Events, CornerRegisterDuringWake)
{
    vevent_cfg_t cfg = caller_cfg(8, 16);
    vevent_t *ev = nullptr;
    std::atomic<int> gate{0};

    cfg.wake = VEVENT_WAKE_THREAD;
    ASSERT_EQ(vevent_open(&cfg, &ev), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_register(ev, 1, on_hold, &gate), V_STATUS_SUCCESS);
    ASSERT_EQ(vevent_post(ev, 1, "q", 1), V_STATUS_SUCCESS);
    for (int i = 0; i < 1000 && gate.load() == 0; i++) {
        poll(nullptr, 0, 1);
    }
    ASSERT_EQ(gate.load(), 1);
    EXPECT_EQ(vevent_register(ev, 1, on_event, nullptr), V_STATUS_SUCCESS);
    gate.store(2);
    vevent_close(ev);
}

} // namespace
