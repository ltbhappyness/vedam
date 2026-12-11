/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
extern "C" {
#include "ds/hash.h"
#include "ds/hashkv.h"
#include "ds/index.h"
#include "ds/list.h"
#include "ds/queue.h"
#include "ds/ring.h"
#include "ds/singleton.h"
#include "ds/stack.h"
}

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

namespace
{

constexpr int kScale = 256;

TEST(DsList, BasicOrderAndDelete)
{
    struct vds_list head;
    struct vds_list first;
    struct vds_list last;

    vds_list_init(&head);
    vds_list_init(&first);
    vds_list_init(&last);
    vds_list_add(&first, &head);
    vds_list_add_tail(&last, &head);
    EXPECT_EQ(vds_list_count(&head), 2u);
    EXPECT_EQ(head.next, &first);
    EXPECT_EQ(head.prev, &last);
    vds_list_del(&first);
    EXPECT_EQ(vds_list_count(&head), 1u);
    EXPECT_EQ(first.next, nullptr);
}

TEST(DsList, EmptyAndSingle)
{
    struct vds_list head;
    struct vds_list only;

    vds_list_init(&head);
    EXPECT_EQ(vds_list_count(&head), 0u);
    EXPECT_EQ(vds_list_empty(&head), 1);
    vds_list_init(&only);
    vds_list_add(&only, &head);
    EXPECT_EQ(vds_list_count(&head), 1u);
    vds_list_del(&only);
    EXPECT_EQ(vds_list_empty(&head), 1);
}

TEST(DsStack, PushPopAndEmpty)
{
    vds_stack_t stack;
    int first = 1;
    int second = 2;
    void *item = nullptr;

    vds_stack_init(&stack);
    EXPECT_EQ(vds_stack_pop(&stack, &item), V_STATUS_ITEM_NOT_FOUND);
    ASSERT_EQ(vds_stack_push(&stack, &first), V_STATUS_SUCCESS);
    ASSERT_EQ(vds_stack_push(&stack, &second), V_STATUS_SUCCESS);
    ASSERT_EQ(vds_stack_pop(&stack, &item), V_STATUS_SUCCESS);
    EXPECT_EQ(item, &second);
    vds_stack_clear(&stack);
    EXPECT_EQ(vds_stack_pop(&stack, &item), V_STATUS_ITEM_NOT_FOUND);
}

TEST(DsStack, NullAndScale)
{
    vds_stack_t stack;
    int items[kScale];
    void *item = nullptr;
    int i;

    EXPECT_EQ(vds_stack_push(nullptr, &i), V_STATUS_INVALID_PARAMETER);
    vds_stack_init(&stack);
    for (i = 0; i < kScale; i++) {
        items[i] = i;
        ASSERT_EQ(vds_stack_push(&stack, &items[i]), V_STATUS_SUCCESS);
    }
    for (i = kScale - 1; i >= 0; i--) {
        ASSERT_EQ(vds_stack_pop(&stack, &item), V_STATUS_SUCCESS);
        EXPECT_EQ(item, &items[i]);
    }
    EXPECT_EQ(vds_stack_pop(&stack, &item), V_STATUS_ITEM_NOT_FOUND);
}

TEST(DsQueue, FifoAndEmpty)
{
    vds_queue_t queue;
    int first = 1;
    int second = 2;
    void *item = nullptr;

    vds_queue_init(&queue);
    EXPECT_EQ(vds_queue_dequeue(&queue, &item), V_STATUS_ITEM_NOT_FOUND);
    ASSERT_EQ(vds_queue_enqueue(&queue, &first), V_STATUS_SUCCESS);
    ASSERT_EQ(vds_queue_enqueue(&queue, &second), V_STATUS_SUCCESS);
    ASSERT_EQ(vds_queue_dequeue(&queue, &item), V_STATUS_SUCCESS);
    EXPECT_EQ(item, &first);
    vds_queue_clear(&queue);
    EXPECT_EQ(vds_queue_dequeue(&queue, &item), V_STATUS_ITEM_NOT_FOUND);
}

TEST(DsQueue, NullAndScale)
{
    vds_queue_t queue;
    int items[kScale];
    void *item = nullptr;
    int i;

    EXPECT_EQ(vds_queue_enqueue(nullptr, &i), V_STATUS_INVALID_PARAMETER);
    vds_queue_init(&queue);
    for (i = 0; i < kScale; i++) {
        items[i] = i;
        ASSERT_EQ(vds_queue_enqueue(&queue, &items[i]), V_STATUS_SUCCESS);
    }
    for (i = 0; i < kScale; i++) {
        ASSERT_EQ(vds_queue_dequeue(&queue, &item), V_STATUS_SUCCESS);
        EXPECT_EQ(item, &items[i]);
    }
}

TEST(DsSingleton, SetGetAndMissing)
{
    vds_singleton_t *store = nullptr;
    int value = 7;
    void *got = nullptr;

    EXPECT_EQ(vds_singleton_create(nullptr), V_STATUS_INVALID_PARAMETER);
    ASSERT_EQ(vds_singleton_create(&store), V_STATUS_SUCCESS);
    EXPECT_EQ(vds_singleton_get(store, &got), V_STATUS_ITEM_NOT_FOUND);
    ASSERT_EQ(vds_singleton_set(store, &value), V_STATUS_SUCCESS);
    ASSERT_EQ(vds_singleton_get(store, &got), V_STATUS_SUCCESS);
    EXPECT_EQ(got, &value);
    vds_singleton_destroy(store);
}

TEST(DsIndex, GrowPastInitialCapacity)
{
    vds_index_t *index = nullptr;
    int value = 9;
    void *got = nullptr;

    EXPECT_EQ(vds_index_create(nullptr, 1), V_STATUS_INVALID_PARAMETER);
    ASSERT_EQ(vds_index_create(&index, 1), V_STATUS_SUCCESS);
    EXPECT_EQ(vds_index_get(index, 0, &got), V_STATUS_ITEM_NOT_FOUND);
    ASSERT_EQ(vds_index_set(index, 5, &value), V_STATUS_SUCCESS);
    ASSERT_EQ(vds_index_get(index, 5, &got), V_STATUS_SUCCESS);
    EXPECT_EQ(got, &value);
    ASSERT_EQ(vds_index_del(index, 5), V_STATUS_SUCCESS);
    EXPECT_EQ(vds_index_get(index, 5, &got), V_STATUS_ITEM_NOT_FOUND);
    vds_index_destroy(index);
}

TEST(DsHash, EmptyKeyBesideAKey)
{
    vds_hash_t *table = nullptr;
    int empty = 1;
    int other = 2;
    void *got = nullptr;

    ASSERT_EQ(vds_hash_create(&table, 8), V_STATUS_SUCCESS);
    ASSERT_EQ(vds_hash_set(table, "key", 3, &other), V_STATUS_SUCCESS);
    ASSERT_EQ(vds_hash_set(table, nullptr, 0, &empty), V_STATUS_SUCCESS);
    ASSERT_EQ(vds_hash_get(table, nullptr, 0, &got), V_STATUS_SUCCESS);
    EXPECT_EQ(got, &empty);
    ASSERT_EQ(vds_hash_get(table, "key", 3, &got), V_STATUS_SUCCESS);
    EXPECT_EQ(got, &other);
    ASSERT_EQ(vds_hash_del(table, nullptr, 0), V_STATUS_SUCCESS);
    EXPECT_EQ(vds_hash_get(table, nullptr, 0, &got), V_STATUS_ITEM_NOT_FOUND);
    ASSERT_EQ(vds_hash_get(table, "key", 3, &got), V_STATUS_SUCCESS);
    EXPECT_EQ(got, &other);
    ASSERT_EQ(vds_hash_del(table, "key", 3), V_STATUS_SUCCESS);
    vds_hash_destroy(table);
}

TEST(DsHashKv, ReplaceDeleteAndScale)
{
    vds_hashkv_t *store = nullptr;
    int values[kScale];
    char key[16];
    void *got = nullptr;
    int i;

    EXPECT_EQ(vds_hashkv_create(nullptr), V_STATUS_INVALID_PARAMETER);
    ASSERT_EQ(vds_hashkv_create(&store), V_STATUS_SUCCESS);
    EXPECT_EQ(vds_hashkv_get(store, "missing", 7, &got), V_STATUS_ITEM_NOT_FOUND);
    values[0] = 1;
    ASSERT_EQ(vds_hashkv_set(store, "node", 4, &values[0]), V_STATUS_SUCCESS);
    values[0] = 2;
    ASSERT_EQ(vds_hashkv_set(store, "node", 4, &values[0]), V_STATUS_SUCCESS);
    ASSERT_EQ(vds_hashkv_get(store, "node", 4, &got), V_STATUS_SUCCESS);
    EXPECT_EQ(got, &values[0]);
    ASSERT_EQ(vds_hashkv_del(store, "node", 4), V_STATUS_SUCCESS);
    EXPECT_EQ(vds_hashkv_get(store, "node", 4, &got), V_STATUS_ITEM_NOT_FOUND);

    for (i = 0; i < kScale; i++) {
        values[i] = i;
        ASSERT_GT(snprintf(key, sizeof(key), "k%d", i), 0);
        ASSERT_EQ(vds_hashkv_set(store, key, static_cast<vuint32_t>(strlen(key)), &values[i]),
                  V_STATUS_SUCCESS);
    }
    for (i = 0; i < kScale; i++) {
        ASSERT_GT(snprintf(key, sizeof(key), "k%d", i), 0);
        ASSERT_EQ(vds_hashkv_get(store, key, static_cast<vuint32_t>(strlen(key)), &got),
                  V_STATUS_SUCCESS);
        EXPECT_EQ(got, &values[i]);
    }
    vds_hashkv_destroy(store);
}

TEST(DsRing, EmptyPop)
{
    vds_ring_t *ring = nullptr;
    uint32_t slot = 0;

    ASSERT_EQ(vds_ring_create(4, sizeof(slot), &ring), V_STATUS_SUCCESS);
    EXPECT_EQ(vds_ring_count(ring), 0u);
    EXPECT_EQ(vds_ring_slots(ring), 4u);
    EXPECT_EQ(vds_ring_pop(ring, &slot), V_STATUS_ITEM_NOT_FOUND);
    vds_ring_destroy(ring);
    vds_ring_destroy(nullptr);
}

TEST(DsRing, NegativeArguments)
{
    vds_ring_t *ring = nullptr;
    uint32_t slot = 1;

    EXPECT_EQ(vds_ring_create(4, sizeof(slot), nullptr), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vds_ring_create(0, sizeof(slot), &ring), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vds_ring_create(3, sizeof(slot), &ring), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vds_ring_create(4, 0, &ring), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(ring, nullptr);
    ASSERT_EQ(vds_ring_create(4, sizeof(slot), &ring), V_STATUS_SUCCESS);
    EXPECT_EQ(vds_ring_push(nullptr, &slot), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vds_ring_push(ring, nullptr), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vds_ring_pop(ring, nullptr), V_STATUS_INVALID_PARAMETER);
    vds_ring_destroy(ring);
}

TEST(DsRing, BasicFill)
{
    vds_ring_t *ring = nullptr;
    uint32_t slot = 0;
    uint32_t i;

    ASSERT_EQ(vds_ring_create(8, sizeof(slot), &ring), V_STATUS_SUCCESS);
    for (i = 0; i < 8; i++) {
        slot = i;
        ASSERT_EQ(vds_ring_push(ring, &slot), V_STATUS_SUCCESS);
    }
    EXPECT_EQ(vds_ring_count(ring), 8u);
    slot = 99;
    EXPECT_EQ(vds_ring_push(ring, &slot), V_STATUS_BUFFER_FULL);
    EXPECT_EQ(vds_ring_count(ring), 8u);
    for (i = 0; i < 8; i++) {
        ASSERT_EQ(vds_ring_pop(ring, &slot), V_STATUS_SUCCESS);
        EXPECT_EQ(slot, i);
    }
    EXPECT_EQ(vds_ring_pop(ring, &slot), V_STATUS_ITEM_NOT_FOUND);
    vds_ring_destroy(ring);
}

TEST(DsRing, CornerWrap)
{
    vds_ring_t *ring = nullptr;
    uint32_t slot = 0;
    uint32_t i;

    ASSERT_EQ(vds_ring_create(4, sizeof(slot), &ring), V_STATUS_SUCCESS);
    for (i = 1; i <= 4; i++) {
        slot = i;
        ASSERT_EQ(vds_ring_push(ring, &slot), V_STATUS_SUCCESS);
    }
    EXPECT_EQ(vds_ring_push(ring, &slot), V_STATUS_BUFFER_FULL);
    for (i = 1; i <= 4; i++) {
        ASSERT_EQ(vds_ring_pop(ring, &slot), V_STATUS_SUCCESS);
        EXPECT_EQ(slot, i);
    }
    for (i = 5; i <= 8; i++) {
        slot = i;
        ASSERT_EQ(vds_ring_push(ring, &slot), V_STATUS_SUCCESS);
    }
    for (i = 5; i <= 8; i++) {
        ASSERT_EQ(vds_ring_pop(ring, &slot), V_STATUS_SUCCESS);
        EXPECT_EQ(slot, i);
    }
    vds_ring_destroy(ring);
}

TEST(DsRing, BoundsProductOverflow)
{
    vds_ring_t *ring = nullptr;

    EXPECT_EQ(vds_ring_create(65536u, 65536u, &ring), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(ring, nullptr);
}

TEST(DsRing, ScaleProducerConsumer)
{
    vds_ring_t *ring = nullptr;
    std::atomic<int> bad{0};
    constexpr uint32_t kCount = 400;

    ASSERT_EQ(vds_ring_create(128, sizeof(uint32_t), &ring), V_STATUS_SUCCESS);
    std::thread producer([&]() {
        uint32_t i;
        for (i = 0; i < kCount; i++) {
            uint32_t value = i;
            v_status_t st;
            do {
                st = vds_ring_push(ring, &value);
            } while (st == V_STATUS_BUFFER_FULL || st == V_STATUS_TRY_AGAIN);
            if (st != V_STATUS_SUCCESS) {
                bad.store(1);
            }
        }
    });
    std::thread consumer([&]() {
        uint32_t n = 0;
        while (n < kCount) {
            uint32_t value = 0;
            v_status_t st = vds_ring_pop(ring, &value);
            if (st == V_STATUS_ITEM_NOT_FOUND || st == V_STATUS_TRY_AGAIN) {
                continue;
            }
            if (st != V_STATUS_SUCCESS || value != n) {
                bad.store(1);
                break;
            }
            n++;
        }
    });
    producer.join();
    consumer.join();
    EXPECT_EQ(bad.load(), 0);
    EXPECT_EQ(vds_ring_count(ring), 0u);
    vds_ring_destroy(ring);
}

TEST(DsRing, SecondPushTryAgain)
{
    bool saw = false;
    int attempt;

    for (attempt = 0; attempt < 40 && !saw; attempt++) {
        constexpr uint32_t kBytes = 1u << 20;
        vds_ring_t *ring = nullptr;
        std::atomic<int> go{0};
        std::atomic<int> ready{0};
        v_status_t st[2] = {V_STATUS_FAILURE, V_STATUS_FAILURE};
        std::thread workers[2];
        int idx;

        ASSERT_EQ(vds_ring_create(1, kBytes, &ring), V_STATUS_SUCCESS);
        for (idx = 0; idx < 2; idx++) {
            workers[idx] = std::thread([&, idx]() {
                std::vector<uint8_t> buf(kBytes, static_cast<uint8_t>(idx));
                ready.fetch_add(1);
                while (go.load() == 0) {
                }
                st[idx] = vds_ring_push(ring, buf.data());
            });
        }
        while (ready.load() < 2) {
        }
        go.store(1);
        workers[0].join();
        workers[1].join();
        if (st[0] == V_STATUS_SUCCESS && st[1] == V_STATUS_SUCCESS) {
            ADD_FAILURE() << "both pushes stored a record";
        }
        if (st[0] == V_STATUS_TRY_AGAIN || st[1] == V_STATUS_TRY_AGAIN) {
            saw = true;
        }
        vds_ring_destroy(ring);
    }
    EXPECT_TRUE(saw);
}

} /* namespace */
