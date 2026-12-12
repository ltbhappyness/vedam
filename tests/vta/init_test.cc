/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
extern "C" {
#include "api/vi/vedam.h"
#include "core/node.h"
#include "util/log.h"
}

#include <gtest/gtest.h>

#include <string>

namespace
{

std::string sample(const char *name)
{
    return std::string(VEDAM_INIT_SAMPLES) + "/" + name;
}

} // namespace

TEST(InitParams, DefaultsOpenWarningAndInfo)
{
    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    ASSERT_NE(vedam_node(), nullptr);
    EXPECT_STREQ(vedam_node()->init_params.listen.grpc.host, "127.0.0.1");
    EXPECT_EQ(vedam_node()->init_params.listen.grpc.port, 0);
    EXPECT_EQ(vedam_node()->init_params.log.enabled, 1);
    EXPECT_EQ(vedam_node()->init_params.log.level, static_cast<vuint32_t>(VLOG_WARNING));
    EXPECT_EQ(vedam_node()->init_params.trace.enabled, 1);
    ASSERT_NE(vedam_node()->log, nullptr);
    ASSERT_NE(vedam_node()->trace, nullptr);
    EXPECT_EQ(vlog_threshold(vedam_node()->log), static_cast<vuint32_t>(VLOG_WARNING));
    EXPECT_EQ(vlog_threshold(vedam_node()->trace), static_cast<vuint32_t>(VLOG_INFO));
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(InitParams, DisabledLogDropsRecords)
{
    ASSERT_EQ(vedam_init(sample("log_off.yaml").c_str()), V_STATUS_SUCCESS);
    ASSERT_NE(vedam_node(), nullptr);
    EXPECT_EQ(vedam_node()->init_params.log.enabled, 0);
    EXPECT_EQ(vedam_node()->init_params.log.level, static_cast<vuint32_t>(VLOG_DEBUG));
    EXPECT_EQ(vedam_node()->log, nullptr);
    vlog_info("disabled log");
    EXPECT_NE(vedam_node()->trace, nullptr);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(InitParams, PortAndUnknownKey)
{
    ASSERT_EQ(vedam_init(sample("port.yaml").c_str()), V_STATUS_SUCCESS);
    ASSERT_NE(vedam_node(), nullptr);
    EXPECT_EQ(vedam_node()->init_params.listen.grpc.port, 7443);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(InitParams, BadPortDoesNotOpenLog)
{
    ASSERT_EQ(vedam_init(sample("bad_port.yaml").c_str()), V_STATUS_INVALID_PARAMETER);
    EXPECT_EQ(vedam_node(), nullptr);
}
