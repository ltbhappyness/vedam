/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
extern "C" {
#include "bus/bus.h"
}

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <thread>
#include <vector>

namespace
{

vbus_cfg_t base_cfg()
{
    vbus_cfg_t cfg = {};

    cfg.ring_count = 3;
    cfg.slots = 4;
    cfg.slot_size = 8;
    cfg.credit_limit = 4;
    cfg.qos = VBUS_QOS_RETURN;
    cfg.ordered = 0;
    cfg.window = 4;
    return cfg;
}

TEST(Bus, EmptyPop)
{
    vbus_cfg_t cfg = base_cfg();
    vbus_t *bus = nullptr;
    vbus_sideband_t side = {};
    vuint32_t priority = 9;
    vuint32_t len = 9;
    char pkt[8] = {};

    ASSERT_EQ(vbus_open(&cfg, &bus), V_STATUS_SUCCESS);
    EXPECT_EQ(vbus_count(bus, 0), 0u);
    EXPECT_EQ(vbus_pop(bus, &priority, pkt, &len, &side), V_STATUS_ITEM_NOT_FOUND);
    vbus_close(bus);
    vbus_close(nullptr);
}

TEST(Bus, BoundsFullReturn)
{
    vbus_cfg_t cfg = base_cfg();
    vbus_t *bus = nullptr;
    vbus_sideband_t side = {};
    vuint32_t priority = 0;
    vuint32_t len = 0;
    char pkt[8] = {};
    char out[8] = {};
    int i;

    cfg.ring_count = 1;
    ASSERT_EQ(vbus_open(&cfg, &bus), V_STATUS_SUCCESS);
    for (i = 0; i < 4; i++) {
        pkt[0] = static_cast<char>('a' + i);
        side.sequence = static_cast<vuint32_t>(i);
        ASSERT_EQ(vbus_push(bus, 0, pkt, 1, &side), V_STATUS_SUCCESS);
    }
    EXPECT_EQ(vbus_count(bus, 0), 4u);
    side.sequence = 9;
    EXPECT_EQ(vbus_push(bus, 0, pkt, 1, &side), V_STATUS_BUFFER_FULL);
    EXPECT_EQ(vbus_count(bus, 0), 4u);
    ASSERT_EQ(vbus_pop(bus, &priority, out, &len, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(out[0], 'a');
    EXPECT_EQ(side.sequence, 0u);
    vbus_close(bus);
}

TEST(Bus, BoundsFullDropOldest)
{
    vbus_cfg_t cfg = base_cfg();
    vbus_t *bus = nullptr;
    vbus_sideband_t side = {};
    vuint32_t priority = 0;
    vuint32_t len = 0;
    char pkt[8] = {};
    char out[8] = {};
    int i;

    cfg.ring_count = 1;
    cfg.qos = VBUS_QOS_DROP_OLDEST;
    ASSERT_EQ(vbus_open(&cfg, &bus), V_STATUS_SUCCESS);
    for (i = 0; i < 4; i++) {
        pkt[0] = static_cast<char>('a' + i);
        side.sequence = static_cast<vuint32_t>(i);
        ASSERT_EQ(vbus_push(bus, 0, pkt, 1, &side), V_STATUS_SUCCESS);
    }
    pkt[0] = 'e';
    side.sequence = 4;
    ASSERT_EQ(vbus_push(bus, 0, pkt, 1, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(vbus_count(bus, 0), 4u);
    ASSERT_EQ(vbus_pop(bus, &priority, out, &len, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(out[0], 'b');
    EXPECT_EQ(side.sequence, 1u);
    vbus_close(bus);
}

TEST(Bus, NegativeCredit)
{
    vbus_cfg_t cfg = base_cfg();
    vbus_t *bus = nullptr;
    vbus_sideband_t side = {};
    vuint32_t priority = 0;
    vuint32_t len = 0;
    char pkt[8] = {'x'};
    char out[8] = {};

    cfg.credit_limit = 1;
    cfg.ring_count = 1;
    ASSERT_EQ(vbus_open(&cfg, &bus), V_STATUS_SUCCESS);
    side.sequence = 3;
    ASSERT_EQ(vbus_push(bus, 0, pkt, 1, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(vbus_push(bus, 0, pkt, 1, &side), V_STATUS_BUFFER_FULL);
    EXPECT_EQ(vbus_count(bus, 0), 1u);
    ASSERT_EQ(vbus_pop(bus, &priority, out, &len, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(side.credits, 1u);
    EXPECT_EQ(side.sequence, 3u);
    side.sequence = 4;
    ASSERT_EQ(vbus_push(bus, 0, pkt, 1, &side), V_STATUS_SUCCESS);
    vbus_close(bus);
}

TEST(Bus, BasicOrderedRelease)
{
    vbus_cfg_t cfg = base_cfg();
    vbus_t *bus = nullptr;
    vbus_sideband_t side = {};
    vuint32_t priority = 0;
    vuint32_t len = 0;
    char out[8] = {};

    cfg.ring_count = 1;
    cfg.ordered = 1;
    ASSERT_EQ(vbus_open(&cfg, &bus), V_STATUS_SUCCESS);
    side.sequence = 1;
    ASSERT_EQ(vbus_push(bus, 0, "b", 1, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(vbus_pop(bus, &priority, out, &len, &side), V_STATUS_ITEM_NOT_FOUND);
    side.sequence = 0;
    ASSERT_EQ(vbus_push(bus, 0, "a", 1, &side), V_STATUS_SUCCESS);
    ASSERT_EQ(vbus_pop(bus, &priority, out, &len, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(side.sequence, 0u);
    EXPECT_EQ(out[0], 'a');
    ASSERT_EQ(vbus_pop(bus, &priority, out, &len, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(side.sequence, 1u);
    EXPECT_EQ(out[0], 'b');
    EXPECT_EQ(side.credits, 1u);
    vbus_close(bus);
}

TEST(Bus, BasicPriority)
{
    vbus_cfg_t cfg = base_cfg();
    vbus_t *bus = nullptr;
    vbus_sideband_t side = {};
    vuint32_t priority = 0;
    vuint32_t len = 0;
    char out[8] = {};

    ASSERT_EQ(vbus_open(&cfg, &bus), V_STATUS_SUCCESS);
    side.sequence = 10;
    ASSERT_EQ(vbus_push(bus, 0, "L", 1, &side), V_STATUS_SUCCESS);
    side.sequence = 20;
    ASSERT_EQ(vbus_push(bus, 2, "H", 1, &side), V_STATUS_SUCCESS);
    ASSERT_EQ(vbus_pop(bus, &priority, out, &len, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(priority, 2u);
    EXPECT_EQ(side.sequence, 20u);
    EXPECT_EQ(out[0], 'H');
    ASSERT_EQ(vbus_pop(bus, &priority, out, &len, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(priority, 0u);
    EXPECT_EQ(side.sequence, 10u);
    EXPECT_EQ(out[0], 'L');
    vbus_close(bus);
}

TEST(Bus, NegativeNull)
{
    vbus_cfg_t cfg = base_cfg();
    vbus_t *bus = nullptr;
    vbus_sideband_t side = {};
    vuint32_t priority = 0;
    vuint32_t len = 0;
    char pkt[8] = {};

    EXPECT_EQ(vbus_open(nullptr, &bus), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vbus_open(&cfg, nullptr), V_STATUS_INVALID_PARAMETER);
    ASSERT_EQ(vbus_open(&cfg, &bus), V_STATUS_SUCCESS);
    EXPECT_EQ(vbus_push(nullptr, 0, pkt, 1, &side), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vbus_push(bus, 0, pkt, 1, nullptr), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vbus_push(bus, 3, pkt, 1, &side), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vbus_pop(bus, nullptr, pkt, &len, &side), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vbus_configure(bus, nullptr, nullptr), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vbus_count(nullptr, 0), 0u);
    vbus_close(bus);
}

TEST(Bus, NegativeUnmappedAndDisabled)
{
    vbus_cfg_t cfg = base_cfg();
    vbus_ring_cfg_t ring[1] = {};
    vuint32_t map[2];
    vbus_t *bus = nullptr;
    vbus_sideband_t side = {};
    char pkt[8] = {'x'};

    cfg.ring_count = 1;
    cfg.priority_count = 2;
    ASSERT_EQ(vbus_open(&cfg, &bus), V_STATUS_SUCCESS);
    side.sequence = 1;
    ASSERT_EQ(vbus_push(bus, 0, pkt, 1, &side), V_STATUS_SUCCESS);
    ring[0].qos = VBUS_QOS_RETURN;
    ring[0].credit_limit = 4;
    ring[0].ordered = 0;
    ring[0].window = 4;
    ring[0].enabled = 1;
    map[0] = 0;
    map[1] = 99;
    ASSERT_EQ(vbus_configure(bus, ring, map), V_STATUS_SUCCESS);
    EXPECT_EQ(vbus_push(bus, 1, pkt, 1, &side), V_STATUS_INVALID_PARAMETER);
    ring[0].enabled = 0;
    map[1] = 0;
    ASSERT_EQ(vbus_configure(bus, ring, map), V_STATUS_SUCCESS);
    EXPECT_EQ(vbus_push(bus, 0, pkt, 1, &side), V_STATUS_INVALID_PARAMETER);
    vbus_close(bus);
}

TEST(Bus, BoundsCreditEqualsSlots)
{
    vbus_cfg_t cfg = base_cfg();
    vbus_ring_cfg_t ring[1] = {};
    vuint32_t map[1];
    vbus_t *bus = nullptr;
    vbus_sideband_t side = {};
    vuint32_t priority = 0;
    vuint32_t len = 0;
    char pkt[8] = {};
    char out[8] = {};
    int i;

    cfg.ring_count = 1;
    cfg.slots = 4;
    cfg.credit_limit = 4;
    cfg.qos = VBUS_QOS_RETURN;
    ASSERT_EQ(vbus_open(&cfg, &bus), V_STATUS_SUCCESS);
    side.sequence = 1;
    ASSERT_EQ(vbus_push(bus, 0, "a", 1, &side), V_STATUS_SUCCESS);
    ASSERT_EQ(vbus_pop(bus, &priority, out, &len, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(side.credits, 1u);
    for (i = 0; i < 4; i++) {
        pkt[0] = static_cast<char>('a' + i);
        side.sequence = static_cast<vuint32_t>(i);
        ASSERT_EQ(vbus_push(bus, 0, pkt, 1, &side), V_STATUS_SUCCESS);
    }
    EXPECT_EQ(vbus_push(bus, 0, "z", 1, &side), V_STATUS_BUFFER_FULL);
    ring[0].qos = VBUS_QOS_DROP_OLDEST;
    ring[0].credit_limit = 4;
    ring[0].ordered = 0;
    ring[0].window = 4;
    ring[0].enabled = 1;
    map[0] = 0;
    ASSERT_EQ(vbus_configure(bus, ring, map), V_STATUS_SUCCESS);
    pkt[0] = 'e';
    side.sequence = 4;
    ASSERT_EQ(vbus_push(bus, 0, pkt, 1, &side), V_STATUS_SUCCESS);
    ASSERT_EQ(vbus_pop(bus, &priority, out, &len, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(out[0], 'b');
    vbus_close(bus);
    bus = nullptr;
    cfg.credit_limit = 0;
    EXPECT_EQ(vbus_open(&cfg, &bus), V_STATUS_INVALID_PARAMETER);
    cfg.credit_limit = 5;
    EXPECT_EQ(vbus_open(&cfg, &bus), V_STATUS_INVALID_PARAMETER);
}

TEST(Bus, BasicMixedOrder)
{
    vbus_cfg_t cfg = base_cfg();
    vbus_ring_cfg_t ring[2] = {};
    vuint32_t map[2];
    vbus_t *bus = nullptr;
    vbus_sideband_t side = {};
    vuint32_t priority = 0;
    vuint32_t len = 0;
    char out[8] = {};
    int i;

    cfg.ring_count = 2;
    cfg.ordered = 0;
    ASSERT_EQ(vbus_open(&cfg, &bus), V_STATUS_SUCCESS);
    for (i = 0; i < 2; i++) {
        ring[i].qos = VBUS_QOS_RETURN;
        ring[i].credit_limit = 4;
        ring[i].ordered = i == 0 ? 1 : 0;
        ring[i].window = 4;
        ring[i].enabled = 1;
        map[i] = static_cast<vuint32_t>(i);
    }
    ASSERT_EQ(vbus_configure(bus, ring, map), V_STATUS_SUCCESS);
    side.sequence = 7;
    ASSERT_EQ(vbus_push(bus, 1, "U", 1, &side), V_STATUS_SUCCESS);
    side.sequence = 1;
    ASSERT_EQ(vbus_push(bus, 0, "B", 1, &side), V_STATUS_SUCCESS);
    ASSERT_EQ(vbus_pop(bus, &priority, out, &len, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(out[0], 'U');
    EXPECT_EQ(vbus_pop(bus, &priority, out, &len, &side), V_STATUS_ITEM_NOT_FOUND);
    side.sequence = 0;
    ASSERT_EQ(vbus_push(bus, 0, "A", 1, &side), V_STATUS_SUCCESS);
    ASSERT_EQ(vbus_pop(bus, &priority, out, &len, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(out[0], 'A');
    EXPECT_EQ(side.sequence, 0u);
    ASSERT_EQ(vbus_pop(bus, &priority, out, &len, &side), V_STATUS_SUCCESS);
    EXPECT_EQ(out[0], 'B');
    EXPECT_EQ(side.sequence, 1u);
    vbus_close(bus);
}

TEST(Bus, CornerOrderedHoldConcurrentPop)
{
    vbus_cfg_t cfg = base_cfg();
    vbus_t *bus = nullptr;
    vbus_sideband_t side = {};
    std::atomic<int> go{0};
    std::atomic<int> ready{0};
    std::atomic<int> delivered{0};
    std::vector<vuint32_t> got[2];
    std::thread workers[2];
    int idx;
    size_t i;

    cfg.ring_count = 1;
    cfg.slots = 8;
    cfg.credit_limit = 8;
    cfg.ordered = 1;
    cfg.window = 4;
    ASSERT_EQ(vbus_open(&cfg, &bus), V_STATUS_SUCCESS);
    side.sequence = 1;
    ASSERT_EQ(vbus_push(bus, 0, "b", 1, &side), V_STATUS_SUCCESS);
    side.sequence = 2;
    ASSERT_EQ(vbus_push(bus, 0, "c", 1, &side), V_STATUS_SUCCESS);
    side.sequence = 3;
    ASSERT_EQ(vbus_push(bus, 0, "d", 1, &side), V_STATUS_SUCCESS);
    for (idx = 0; idx < 2; idx++) {
        workers[idx] = std::thread([&, idx]() {
            vuint32_t priority = 0;
            vuint32_t len = 0;
            char out[8] = {};
            vbus_sideband_t pop_side = {};

            ready.fetch_add(1);
            while (go.load() == 0) {
            }
            while (delivered.load() < 4) {
                v_status_t st = vbus_pop(bus, &priority, out, &len, &pop_side);

                if (st == V_STATUS_TRY_AGAIN || st == V_STATUS_ITEM_NOT_FOUND) {
                    continue;
                }
                if (st != V_STATUS_SUCCESS) {
                    ADD_FAILURE() << "unexpected pop status " << static_cast<int>(st);
                    delivered.store(4);
                    return;
                }
                got[idx].push_back(pop_side.sequence);
                delivered.fetch_add(1);
            }
        });
    }
    while (ready.load() < 2) {
    }
    go.store(1);
    side.sequence = 0;
    ASSERT_EQ(vbus_push(bus, 0, "a", 1, &side), V_STATUS_SUCCESS);
    workers[0].join();
    workers[1].join();
    {
        std::vector<vuint32_t> all = got[0];
        vuint32_t prev = 0;

        all.insert(all.end(), got[1].begin(), got[1].end());
        ASSERT_EQ(all.size(), 4u);
        std::sort(all.begin(), all.end());
        for (i = 0; i < all.size(); i++) {
            EXPECT_EQ(all[i], static_cast<vuint32_t>(i));
        }
        if (!got[0].empty()) {
            prev = got[0][0];
            for (i = 1; i < got[0].size(); i++) {
                EXPECT_GT(got[0][i], prev);
                prev = got[0][i];
            }
        }
        if (!got[1].empty()) {
            prev = got[1][0];
            for (i = 1; i < got[1].size(); i++) {
                EXPECT_GT(got[1][i], prev);
                prev = got[1][i];
            }
        }
    }
    vbus_close(bus);
}

} // namespace
