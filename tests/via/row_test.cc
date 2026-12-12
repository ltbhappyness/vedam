/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
extern "C" {
#include "api/vi/class/system.h"
#include "api/vi/vedam.h"
#include "core/node.h"
#include "lock/lock.h"
#include "vii/class.h"
#include "vii/class/identity.h"
#include "vii/class/storage.h"
#include "vii/class/system.h"
#include "vii/dispatch.h"
}

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <pthread.h>
#include <sched.h>

std::atomic<int> g_changed_armed{0};
std::atomic<int> g_changed{0};
std::atomic<int> g_changed_in_attempt{0};
std::atomic<int> g_freed{0};
std::atomic<int> g_grew{0};
std::atomic<int> g_blocks_freed{0};

struct age_seen {
    int dies;
    int joined;
};

thread_local struct age_seen *tls_age;
struct age_seen g_age;

namespace
{

std::atomic<int> g_runs{0};
std::atomic<int> g_reentry{0};
std::atomic<int> g_body{0};
std::atomic<int> g_overlap{0};
std::atomic<int> g_set_body{0};
std::atomic<int> g_in_delete{0};
std::atomic<int> g_older_in{0};
std::atomic<int> g_younger_in{0};
std::atomic<int> g_second_started{0};

struct vii_class *g_patched[2];
const struct vii_class_ops *g_saved[2];
struct vii_class_ops g_ops[2];

void restore_all()
{
    for (int i = 0; i < 2; i++) {
        if (g_patched[i] != nullptr && g_saved[i] != nullptr) {
            g_patched[i]->ops = g_saved[i];
        }
        g_patched[i] = nullptr;
        g_saved[i] = nullptr;
    }
}

void install_ops(int slot, v_class_id_t id, vii_body_fn create, vii_body_fn get, vii_body_fn set,
                 vii_body_fn del)
{
    struct vii_class *cls = vii_class_get(vedam_node(), id);

    ASSERT_NE(cls, nullptr);
    ASSERT_NE(cls->ops, nullptr);
    g_patched[slot] = cls;
    g_saved[slot] = cls->ops;
    g_ops[slot] = *cls->ops;
    if (create != nullptr) {
        g_ops[slot].verb[V_VERB_CREATE] = create;
    }
    if (get != nullptr) {
        g_ops[slot].verb[V_VERB_GET] = get;
    }
    if (set != nullptr) {
        g_ops[slot].verb[V_VERB_SET] = set;
    }
    if (del != nullptr) {
        g_ops[slot].verb[V_VERB_DELETE] = del;
    }
    cls->ops = &g_ops[slot];
}

v_status_t dispatch_verb(v_class_id_t id, v_verb_t verb, vuint32_t major, vuint32_t minor,
                         const void *key, vuint32_t key_len, v_attr_t *attrs, vuint32_t attr_count)
{
    v_status_t status[8];
    vi_msg_t vim = {};
    vii_msg_t call = {};

    vim.key = key;
    vim.key_len = key_len;
    vim.attr_count = attr_count;
    vim.attr_list = attrs;
    vim.status_list = attr_count == 0 ? nullptr : status;
    call.class_id = id;
    call.origin = V_ORIGIN_INTERNAL;
    call.verb = verb;
    call.major = major;
    call.minor = minor;
    call.msg = &vim;
    return vii_dispatch(&call);
}

class Row : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    }

    void TearDown() override
    {
        g_changed_armed.store(0);
        tls_age = nullptr;
        restore_all();
        if (vedam_node() != nullptr) {
            vedam_deinit();
        }
    }
};

v_status_t hold_create(vuint32_t major, vuint32_t minor, vi_msg_t *msg, struct vii_row *row)
{
    (void)row;
    (void)major;
    (void)minor;
    g_runs.fetch_add(1);
    g_reentry.store(dispatch_verb(V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR,
                                  VII_IDENTITY_MINOR, msg->key, msg->key_len, nullptr, 0));
    while (g_second_started.load() == 0) {
        sched_yield();
    }
    return V_STATUS_SUCCESS;
}

v_status_t fail_create_hold(vuint32_t major, vuint32_t minor, vi_msg_t *msg, struct vii_row *row)
{
    (void)row;
    (void)major;
    (void)minor;
    (void)msg;
    g_runs.fetch_add(1);
    while (g_second_started.load() == 0) {
        sched_yield();
    }
    for (int i = 0; i < 10000; i++) {
        sched_yield();
    }
    return V_STATUS_FAILURE;
}

struct race_arg {
    const char *key;
    v_status_t status;
};

#if VEDAM_ENABLE_WWLOCK

TEST_F(Row, TwoThreadsCreateTheSameKey)
{
    const char *key = "same";
    pthread_t thread;
    struct race_arg arg = {key, V_STATUS_FAILURE};
    v_status_t st;

    g_runs = 0;
    g_reentry = 0;
    g_second_started = 0;
    install_ops(0, V_CLASS_IDENTITY, hold_create, nullptr, nullptr, nullptr);
    ASSERT_EQ(pthread_create(
                  &thread, nullptr,
                  [](void *raw) -> void * {
                      struct race_arg *got = static_cast<struct race_arg *>(raw);

                      while (g_runs.load() == 0) {
                          sched_yield();
                      }
                      g_second_started.store(1);
                      got->status = dispatch_verb(
                          V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                          got->key, static_cast<vuint32_t>(std::strlen(got->key)), nullptr, 0);
                      return nullptr;
                  },
                  &arg),
              0);
    st = dispatch_verb(V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR, key,
                       static_cast<vuint32_t>(std::strlen(key)), nullptr, 0);
    pthread_join(thread, nullptr);
    EXPECT_EQ(st, V_STATUS_SUCCESS);
    EXPECT_EQ(g_runs.load(), 1);
    EXPECT_EQ(g_reentry.load(), V_STATUS_FAILED_PRECONDITION);
    EXPECT_EQ(arg.status, V_STATUS_ITEM_ALREADY_EXISTS);
}

TEST_F(Row, CreateFailsWhileGetWaits)
{
    const char *key = "gone";
    pthread_t thread;
    struct race_arg arg = {key, V_STATUS_FAILURE};
    vuint32_t len = static_cast<vuint32_t>(std::strlen(key));

    g_runs = 0;
    g_second_started = 0;
    install_ops(0, V_CLASS_IDENTITY, fail_create_hold, nullptr, nullptr, nullptr);
    ASSERT_EQ(pthread_create(
                  &thread, nullptr,
                  [](void *raw) -> void * {
                      struct race_arg *got = static_cast<struct race_arg *>(raw);

                      while (g_runs.load() == 0) {
                          sched_yield();
                      }
                      g_second_started.store(1);
                      got->status = dispatch_verb(
                          V_CLASS_IDENTITY, V_VERB_GET, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                          got->key, static_cast<vuint32_t>(std::strlen(got->key)), nullptr, 0);
                      return nullptr;
                  },
                  &arg),
              0);
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            key, len, nullptr, 0),
              V_STATUS_FAILURE);
    pthread_join(thread, nullptr);
    EXPECT_EQ(arg.status, V_STATUS_ITEM_NOT_FOUND);
    restore_all();
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            key, len, nullptr, 0),
              V_STATUS_SUCCESS);
}

#endif

TEST_F(Row, CreateBodyCallsItsOwnRow)
{
    const char *key = "self";
    vuint32_t len = static_cast<vuint32_t>(std::strlen(key));

    g_runs = 0;
    g_reentry = 0;
    g_second_started = 1;
    install_ops(0, V_CLASS_IDENTITY, hold_create, nullptr, nullptr, nullptr);
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            key, len, nullptr, 0),
              V_STATUS_SUCCESS);
    EXPECT_EQ(g_reentry.load(), V_STATUS_FAILED_PRECONDITION);
    EXPECT_EQ(g_runs.load(), 1);
}

v_status_t delete_body(vuint32_t major, vuint32_t minor, vi_msg_t *msg, struct vii_row *row)
{
    int i;

    (void)row;

    (void)major;
    (void)minor;
    (void)msg;
    g_in_delete.store(1);
    for (i = 0; i < 10000; i++) {
        sched_yield();
    }
    return V_STATUS_SUCCESS;
}

v_status_t set_during_delete(vuint32_t major, vuint32_t minor, vi_msg_t *msg, struct vii_row *row)
{
    (void)row;
    (void)major;
    (void)minor;
    (void)msg;
    g_set_body.store(1);
    return V_STATUS_SUCCESS;
}

#if VEDAM_ENABLE_WWLOCK

TEST_F(Row, GetWaitsWhileDeleteRuns)
{
    const char *key = "del";
    pthread_t thread;
    struct race_arg arg = {key, V_STATUS_FAILURE};
    int freed_before;

    g_freed = 0;
    g_in_delete = 0;
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            key, 3, nullptr, 0),
              V_STATUS_SUCCESS);
    freed_before = g_freed.load();
    install_ops(0, V_CLASS_IDENTITY, nullptr, nullptr, nullptr, delete_body);
    ASSERT_EQ(pthread_create(
                  &thread, nullptr,
                  [](void *raw) -> void * {
                      struct race_arg *got = static_cast<struct race_arg *>(raw);

                      v_attr_t attr = {};

                      while (g_in_delete.load() == 0) {
                          sched_yield();
                      }
                      attr.id = VII_IDENTITY_ATTR_KIND;
                      got->status = dispatch_verb(V_CLASS_IDENTITY, V_VERB_GET, VII_IDENTITY_MAJOR,
                                                  VII_IDENTITY_MINOR, got->key, 3, &attr, 1);
                      return nullptr;
                  },
                  &arg),
              0);
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_DELETE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            key, 3, nullptr, 0),
              V_STATUS_SUCCESS);
    pthread_join(thread, nullptr);
    EXPECT_EQ(arg.status, V_STATUS_ITEM_NOT_FOUND);
    EXPECT_GT(g_freed.load(), freed_before);
}

TEST_F(Row, DeleteWithAnEmptyListLocksEveryAttribute)
{
    pthread_t thread;
    struct race_arg arg = {"del", V_STATUS_FAILURE};

    g_set_body = 0;
    g_in_delete = 0;
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            "del", 3, nullptr, 0),
              V_STATUS_SUCCESS);
    install_ops(0, V_CLASS_IDENTITY, nullptr, nullptr, set_during_delete, delete_body);
    ASSERT_EQ(pthread_create(
                  &thread, nullptr,
                  [](void *raw) -> void * {
                      struct race_arg *got = static_cast<struct race_arg *>(raw);
                      v_attr_t attr = {};

                      while (g_in_delete.load() == 0) {
                          sched_yield();
                      }
                      attr.id = VII_IDENTITY_ATTR_KIND;
                      got->status = dispatch_verb(V_CLASS_IDENTITY, V_VERB_SET, VII_IDENTITY_MAJOR,
                                                  VII_IDENTITY_MINOR, "del", 3, &attr, 1);
                      return nullptr;
                  },
                  &arg),
              0);
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_DELETE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            "del", 3, nullptr, 0),
              V_STATUS_SUCCESS);
    pthread_join(thread, nullptr);
    EXPECT_EQ(g_set_body.load(), 0);
    EXPECT_EQ(arg.status, V_STATUS_ITEM_NOT_FOUND);
}

v_status_t overlap_body(vuint32_t major, vuint32_t minor, vi_msg_t *msg, struct vii_row *row)
{
    int held;

    (void)row;

    (void)major;
    (void)minor;
    (void)msg;
    held = g_overlap.fetch_add(1);
    if (held != 0) {
        g_reentry.store(1);
    }
    for (int i = 0; i < 1000; i++) {
        sched_yield();
    }
    g_overlap.fetch_sub(1);
    g_body.fetch_add(1);
    return V_STATUS_SUCCESS;
}

TEST_F(Row, DifferentAttributesBothRun)
{
    v_attr_t attr = {};
    pthread_t thread;
    struct race_arg arg = {"", V_STATUS_FAILURE};

    g_body = 0;
    g_reentry = 0;
    g_overlap = 0;
    install_ops(0, V_CLASS_SYSTEM, nullptr, overlap_body, overlap_body, nullptr);
    attr.id = VII_SYSTEM_ATTR_NODE_PROFILE;
    ASSERT_EQ(pthread_create(
                  &thread, nullptr,
                  [](void *raw) -> void * {
                      struct race_arg *got = static_cast<struct race_arg *>(raw);
                      v_attr_t one = {};

                      one.id = VII_SYSTEM_ATTR_PROTOCOL_VERSION;
                      got->status = dispatch_verb(V_CLASS_SYSTEM, V_VERB_SET, VII_SYSTEM_MAJOR,
                                                  VII_SYSTEM_MINOR, nullptr, 0, &one, 1);
                      return nullptr;
                  },
                  &arg),
              0);
    EXPECT_EQ(dispatch_verb(V_CLASS_SYSTEM, V_VERB_GET, VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR, nullptr,
                            0, &attr, 1),
              V_STATUS_SUCCESS);
    pthread_join(thread, nullptr);
    EXPECT_EQ(arg.status, V_STATUS_SUCCESS);
    EXPECT_EQ(g_reentry.load(), 1);
    EXPECT_GE(g_body.load(), 2);
}

TEST_F(Row, SameAttributeDoesNotOverlap)
{
    v_attr_t attr = {};
    pthread_t thread;
    struct race_arg arg = {"", V_STATUS_FAILURE};

    g_overlap = 0;
    g_body = 0;
    g_reentry = 0;
    install_ops(0, V_CLASS_SYSTEM, nullptr, overlap_body, overlap_body, nullptr);
    attr.id = VII_SYSTEM_ATTR_PROTOCOL_VERSION;
    ASSERT_EQ(pthread_create(
                  &thread, nullptr,
                  [](void *raw) -> void * {
                      struct race_arg *got = static_cast<struct race_arg *>(raw);
                      v_attr_t one = {};

                      one.id = VII_SYSTEM_ATTR_PROTOCOL_VERSION;
                      got->status = dispatch_verb(V_CLASS_SYSTEM, V_VERB_SET, VII_SYSTEM_MAJOR,
                                                  VII_SYSTEM_MINOR, nullptr, 0, &one, 1);
                      return nullptr;
                  },
                  &arg),
              0);
    EXPECT_EQ(dispatch_verb(V_CLASS_SYSTEM, V_VERB_GET, VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR, nullptr,
                            0, &attr, 1),
              V_STATUS_SUCCESS);
    pthread_join(thread, nullptr);
    EXPECT_EQ(arg.status, V_STATUS_SUCCESS);
    EXPECT_EQ(g_reentry.load(), 0);
    EXPECT_GE(g_body.load(), 2);
}

v_status_t older_get(vuint32_t major, vuint32_t minor, vi_msg_t *msg, struct vii_row *row)
{
    int i;

    (void)row;

    (void)major;
    (void)minor;
    (void)msg;
    g_older_in.store(1);
    while (g_younger_in.load() == 0) {
        sched_yield();
    }
    for (i = 0; i < 100000; i++) {
        sched_yield();
    }
    return V_STATUS_SUCCESS;
}

v_status_t younger_set(vuint32_t major, vuint32_t minor, vi_msg_t *msg, struct vii_row *row)
{
    v_attr_t attr = {};

    (void)row;

    (void)major;
    (void)minor;
    (void)msg;
    g_runs.fetch_add(1);
    g_younger_in.store(1);
    attr.id = VII_IDENTITY_ATTR_KIND;
    return dispatch_verb(V_CLASS_IDENTITY, V_VERB_GET, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                         "a-key", 5, &attr, 1);
}

TEST_F(Row, AgeKeptAcrossARestart)
{
    pthread_t thread;
    struct race_arg arg = {"", V_STATUS_FAILURE};

    g_runs = 0;
    g_older_in = 0;
    g_younger_in = 0;
    g_age.dies = 0;
    g_age.joined = 0;
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            "a-key", 5, nullptr, 0),
              V_STATUS_SUCCESS);
    EXPECT_EQ(dispatch_verb(V_CLASS_STORAGE, V_VERB_CREATE, VII_STORAGE_MAJOR, VII_STORAGE_MINOR,
                            "b-key", 5, nullptr, 0),
              V_STATUS_SUCCESS);
    v_attr_t held = {};

    install_ops(0, V_CLASS_IDENTITY, nullptr, nullptr, older_get, nullptr);
    install_ops(1, V_CLASS_STORAGE, nullptr, nullptr, younger_set, nullptr);
    held.id = VII_IDENTITY_ATTR_KIND;
    ASSERT_EQ(pthread_create(
                  &thread, nullptr,
                  [](void *raw) -> void * {
                      struct race_arg *got = static_cast<struct race_arg *>(raw);
                      v_attr_t attr = {};

                      while (g_older_in.load() == 0) {
                          sched_yield();
                      }
                      tls_age = &g_age;
                      attr.id = VII_STORAGE_ATTR_SIZE;
                      got->status = dispatch_verb(V_CLASS_STORAGE, V_VERB_SET, VII_STORAGE_MAJOR,
                                                  VII_STORAGE_MINOR, "b-key", 5, &attr, 1);
                      return nullptr;
                  },
                  &arg),
              0);
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_SET, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            "a-key", 5, &held, 1),
              V_STATUS_SUCCESS);
    pthread_join(thread, nullptr);
    EXPECT_EQ(arg.status, V_STATUS_SUCCESS);
    EXPECT_GE(g_runs.load(), 2);
    EXPECT_GE(g_age.dies, 1);
    EXPECT_GE(g_age.joined, 1);
}

#endif

v_status_t delete_fails(vuint32_t major, vuint32_t minor, vi_msg_t *msg, struct vii_row *row)
{
    (void)row;
    (void)major;
    (void)minor;
    (void)msg;
    return V_STATUS_FAILURE;
}

TEST_F(Row, DeleteBodyFailsAndGetSucceeds)
{
    install_ops(0, V_CLASS_IDENTITY, nullptr, nullptr, nullptr, delete_fails);
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            "live", 4, nullptr, 0),
              V_STATUS_SUCCESS);
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_DELETE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            "live", 4, nullptr, 0),
              V_STATUS_FAILURE);
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_GET, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            "live", 4, nullptr, 0),
              V_STATUS_SUCCESS);
}

TEST_F(Row, KeyedRejectsAnEmptyKeyAndSingletonRejectsAKey)
{
    const char *key = "keyed";

    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            nullptr, 0, nullptr, 0),
              V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            nullptr, 4, nullptr, 0),
              V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            key, static_cast<vuint32_t>(std::strlen(key)), nullptr, 0),
              V_STATUS_SUCCESS);
    EXPECT_EQ(dispatch_verb(V_CLASS_SYSTEM, V_VERB_CREATE, VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR, key,
                            static_cast<vuint32_t>(std::strlen(key)), nullptr, 0),
              V_STATUS_INVALID_PARAMETER);
}

v_status_t create_a_gets_b(vuint32_t major, vuint32_t minor, vi_msg_t *msg, struct vii_row *row)
{
    v_attr_t attr = {};

    (void)row;

    (void)major;
    (void)minor;
    (void)msg;
    attr.id = VII_STORAGE_ATTR_SIZE;
    g_reentry.store(dispatch_verb(V_CLASS_STORAGE, V_VERB_GET, VII_STORAGE_MAJOR, VII_STORAGE_MINOR,
                                  "b-key", 5, &attr, 1));
    return V_STATUS_SUCCESS;
}

TEST_F(Row, CreateCallsGetOnAnotherObject)
{
    v_attr_t attr = {};

    g_reentry = 0;
    EXPECT_EQ(dispatch_verb(V_CLASS_STORAGE, V_VERB_CREATE, VII_STORAGE_MAJOR, VII_STORAGE_MINOR,
                            "b-key", 5, nullptr, 0),
              V_STATUS_SUCCESS);
    install_ops(0, V_CLASS_IDENTITY, create_a_gets_b, nullptr, nullptr, nullptr);
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            "a-key", 5, nullptr, 0),
              V_STATUS_SUCCESS);
    EXPECT_EQ(g_reentry.load(), V_STATUS_SUCCESS);
    attr.id = VII_IDENTITY_ATTR_KIND;
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_GET, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            "a-key", 5, &attr, 1),
              V_STATUS_SUCCESS);
}

TEST_F(Row, EveryModelClassIsRegistered)
{
    v_class_id_t id;

    for (id = V_CLASS_SYSTEM; id <= V_CLASS_PLUGIN; id++) {
        EXPECT_NE(vii_class_get(vedam_node(), id), nullptr) << id;
    }
}

constexpr vuint32_t kWideMax = 300;

struct wide_class {
    struct vii_attr_meta attrs[kWideMax];
    vuint32_t by_id[kWideMax + 1];
    struct vii_contract contract;
    struct vii_class_ops ops;
    struct vii_class cls;
};

wide_class g_wide;

v_status_t wide_ok(vuint32_t major, vuint32_t minor, vi_msg_t *msg, struct vii_row *row)
{
    (void)row;
    (void)major;
    (void)minor;
    (void)msg;
    return V_STATUS_SUCCESS;
}

v_class_id_t add_wide(vuint32_t n)
{
    vuint32_t i;

    std::memset(&g_wide, 0, sizeof(g_wide));
    for (i = 0; i < n; i++) {
        g_wide.attrs[i].id = i + 1;
        g_wide.attrs[i].kind = VII_T_U32;
        g_wide.by_id[i + 1] = i + 1;
    }
    g_wide.contract.attr_by_id = g_wide.by_id;
    g_wide.contract.attrs = g_wide.attrs;
    g_wide.contract.attr_id_max = n;
    g_wide.contract.attr_count = n;
    g_wide.ops.init = vii_class_store_init;
    g_wide.ops.deinit = vii_class_store_deinit;
    for (i = 0; i < V_VERB_COUNT; i++) {
        g_wide.ops.verb[i] = wide_ok;
    }
    g_wide.cls.contract = &g_wide.contract;
    g_wide.cls.ops = &g_wide.ops;
    EXPECT_EQ(vii_class_add(vedam_node(), &g_wide.cls), V_STATUS_SUCCESS);
    EXPECT_EQ(vii_class_store_init(&g_wide.cls), V_STATUS_SUCCESS);
    return g_wide.cls.id;
}

TEST_F(Row, MoreThanSixteenHolds)
{
    v_class_id_t id;
    const char *key = "wide";

    g_grew = 0;
    g_blocks_freed = 0;
    id = add_wide(17);
    EXPECT_EQ(dispatch_verb(id, V_VERB_CREATE, 1, 0, key, 4, nullptr, 0), V_STATUS_SUCCESS);
    EXPECT_GT(g_grew.load(), 0);
    EXPECT_EQ(g_blocks_freed.load(), g_grew.load());
}

v_status_t bare_fail(vuint32_t major, vuint32_t minor, vi_msg_t *msg, struct vii_row *row)
{
    (void)major;
    (void)minor;
    (void)msg;
    (void)row;
    return V_STATUS_FAILURE;
}

TEST_F(Row, NoAttributes)
{
    v_class_id_t id;
    const char *key = "bare";
    int freed_before;

    id = add_wide(0);
    g_freed = 0;
    EXPECT_EQ(dispatch_verb(id, V_VERB_CREATE, 1, 0, key, 4, nullptr, 0), V_STATUS_SUCCESS);
    EXPECT_EQ(g_freed.load(), 0);
    EXPECT_EQ(dispatch_verb(id, V_VERB_GET, 1, 0, key, 4, nullptr, 0), V_STATUS_SUCCESS);
    EXPECT_EQ(g_freed.load(), 0);
    freed_before = g_freed.load();
    EXPECT_EQ(dispatch_verb(id, V_VERB_DELETE, 1, 0, key, 4, nullptr, 0), V_STATUS_SUCCESS);
    EXPECT_EQ(g_freed.load(), freed_before + 1);

    g_wide.ops.verb[V_VERB_CREATE] = bare_fail;
    freed_before = g_freed.load();
    EXPECT_EQ(dispatch_verb(id, V_VERB_CREATE, 1, 0, key, 4, nullptr, 0), V_STATUS_FAILURE);
    EXPECT_EQ(g_freed.load(), freed_before + 1);
    EXPECT_EQ(dispatch_verb(id, V_VERB_GET, 1, 0, key, 4, nullptr, 0), V_STATUS_ITEM_NOT_FOUND);
}

TEST_F(Row, ThreeHundredAttributes)
{
    v_class_id_t id;
    v_attr_t attr = {};
    const char *key = "many";

    g_grew = 0;
    g_blocks_freed = 0;
    id = add_wide(kWideMax);
    attr.id = 1;
    EXPECT_EQ(dispatch_verb(id, V_VERB_CREATE, 1, 0, key, 4, nullptr, 0), V_STATUS_SUCCESS);
    EXPECT_EQ(dispatch_verb(id, V_VERB_GET, 1, 0, key, 4, &attr, 1), V_STATUS_SUCCESS);
    EXPECT_EQ(dispatch_verb(id, V_VERB_DELETE, 1, 0, key, 4, nullptr, 0), V_STATUS_SUCCESS);
    EXPECT_EQ(dispatch_verb(id, V_VERB_GET, 1, 0, key, 4, &attr, 1), V_STATUS_ITEM_NOT_FOUND);
    EXPECT_GT(g_grew.load(), 0);
    EXPECT_EQ(g_blocks_freed.load(), g_grew.load());
}

TEST_F(Row, SubscribedSetReportsEachAttribute)
{
    v_attr_t one = {};
    v_attr_t two[2] = {};

    g_changed = 0;
    g_changed_in_attempt = 0;
    g_changed_armed.store(1);
    one.id = VII_SYSTEM_ATTR_PROTOCOL_VERSION;
    EXPECT_EQ(dispatch_verb(V_CLASS_SYSTEM, V_VERB_SET, VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR, nullptr,
                            0, &one, 1),
              V_STATUS_SUCCESS);
    EXPECT_EQ(g_changed.load(), 0);
    EXPECT_EQ(dispatch_verb(V_CLASS_SYSTEM, V_VERB_SUBSCRIBE, VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR,
                            nullptr, 0, &one, 1),
              V_STATUS_SUCCESS);
    EXPECT_EQ(dispatch_verb(V_CLASS_SYSTEM, V_VERB_SET, VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR, nullptr,
                            0, &one, 1),
              V_STATUS_SUCCESS);
    EXPECT_EQ(g_changed.load(), 1);
    EXPECT_EQ(g_changed_in_attempt.load(), 1);
    two[0].id = VII_SYSTEM_ATTR_PROTOCOL_VERSION;
    two[1].id = VII_SYSTEM_ATTR_SYSTEM_STATE;
    EXPECT_EQ(dispatch_verb(V_CLASS_SYSTEM, V_VERB_SUBSCRIBE, VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR,
                            nullptr, 0, two, 2),
              V_STATUS_SUCCESS);
    EXPECT_EQ(dispatch_verb(V_CLASS_SYSTEM, V_VERB_SET, VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR, nullptr,
                            0, two, 2),
              V_STATUS_SUCCESS);
    EXPECT_EQ(g_changed.load(), 3);
}

TEST_F(Row, UncontendedGetPrintsNanoseconds)
{
    v_attr_t attr = {};
    v_status_t status = V_STATUS_FAILURE;
    vi_msg_t msg = {};
    std::chrono::steady_clock::time_point t0;
    std::int64_t ns;
    int i;

    attr.id = VI_SYSTEM_ATTR_PROTOCOL_VERSION;
    msg.attr_list = &attr;
    msg.attr_count = 1;
    msg.status_list = &status;
    t0 = std::chrono::steady_clock::now();
    for (i = 0; i < 100000; i++) {
        (void)vi_system_get(&msg);
    }
    ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0)
             .count() /
         100000;
    std::printf("%lld ns/call\n", static_cast<long long>(ns));
}

#if !VEDAM_ENABLE_WWLOCK

TEST_F(Row, LocklessCreateGetDeleteAndMissing)
{
    const char *key = "one";
    vuint32_t len = 3;

    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_CREATE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            key, len, nullptr, 0),
              V_STATUS_SUCCESS);
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_GET, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            key, len, nullptr, 0),
              V_STATUS_SUCCESS);
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_DELETE, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            key, len, nullptr, 0),
              V_STATUS_SUCCESS);
    EXPECT_EQ(dispatch_verb(V_CLASS_IDENTITY, V_VERB_GET, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                            key, len, nullptr, 0),
              V_STATUS_ITEM_NOT_FOUND);
}

#endif

} // namespace

extern "C" void vii_row_changed(struct vii_row *row, v_attr_id_t id)
{
    (void)row;
    (void)id;
    if (g_changed_armed.load() == 0) {
        return;
    }
    g_changed.fetch_add(1);
    g_changed_in_attempt.store(vii_in_attempt());
}

extern "C" void vii_row_freed(void)
{
    g_freed.fetch_add(1);
}

extern "C" void vii_hold_block_grew(void)
{
    g_grew.fetch_add(1);
}

extern "C" void vii_hold_block_freed(void)
{
    g_blocks_freed.fetch_add(1);
}

extern "C" void vii_lock_seen(int result, vuint32_t holds)
{
    (void)holds;
    if (tls_age == nullptr) {
        return;
    }
    if (result == VLOCK_RETRY) {
        tls_age->dies++;
    }
    if (tls_age->dies > 0 && result == VLOCK_JOINED) {
        tls_age->joined++;
    }
}
