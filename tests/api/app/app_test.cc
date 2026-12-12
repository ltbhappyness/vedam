/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "api/vi/class/system.h"
#include "api/vi/vedam.h"

#include <gtest/gtest.h>

TEST(AppApi, InitGetDeinit)
{
    vi_msg_t msg = {};

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    EXPECT_EQ(vi_system_get(&msg), V_STATUS_SUCCESS);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}
