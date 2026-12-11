/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 *
 * THIS IS GENERATED CODE AND DO NOT EDIT
 */
#include "lib/system.h"
#include "vii/class.h"
#include "vii/class/system.h"

static const vint32_t vi_system_node_profile_t_values[] = {0, 1, 2, 3, 4, 5};

static const struct vii_attr_meta system_attrs[] = {
    {
        .id = 1,
        .flags = VII_F_READ_ONLY,
        .kind = VII_T_S32,
        .is_public = 1,
        .value_count = 6,
        .values = vi_system_node_profile_t_values,
    },
    {
        .id = 2,
        .flags = VII_F_READ_ONLY | VII_F_SUBSCRIBABLE,
        .kind = VII_T_VERSION,
        .is_public = 1,
    },
    {
        .id = 3,
        .flags = VII_F_READ_ONLY | VII_F_SUBSCRIBABLE,
        .kind = VII_T_STRUCT,
        .is_public = 1,
        .struct_index = 0,
        .size = sizeof(vi_system_state_t),
    },
    {
        .id = 4,
        .flags = VII_F_READ_ONLY,
        .kind = VII_T_TEXT,
        .is_public = 1,
    },
};

static const vuint32_t system_attr_by_id[] = {0, 1, 2, 3, 4};

static const struct vii_uuid_line system_uuids[] = {
    {.uuid = {0xc2, 0xb9, 0x15, 0x80, 0x60, 0x92, 0x5c, 0x64, 0xbd, 0x0c, 0xea, 0x7f, 0x37, 0x7b,
              0x56, 0xc1},
     .major = 1,
     .minor = 0},
};

static const struct vii_service_desc system_services[] = {
    {.name = "vedam.system.v1.SystemService", .name_len = 29, .major = 1, .minor = 0},
};

static const struct vii_contract system_contract = {
    .attr_by_id = system_attr_by_id,
    .attrs = system_attrs,
    .attr_id_max = 4,
    .attr_count = 4,
    .external_verbs = (1u << V_VERB_GET) | (1u << V_VERB_SUBSCRIBE) | (1u << V_VERB_UNSUBSCRIBE),
    .singleton = 1,
    .uuids = system_uuids,
    .uuid_count = 1,
    .latest = &system_uuids[0],
    .services = system_services,
    .service_count = 1,
};

static const struct vii_class_ops system_ops = {
    .init = vii_class_store_init,
    .deinit = vii_class_store_deinit,
    .verb =
        {
            [V_VERB_CREATE] = vlib_system_create,
            [V_VERB_GET] = vlib_system_get,
            [V_VERB_SET] = vlib_system_set,
            [V_VERB_DELETE] = vlib_system_delete,
            [V_VERB_SUBSCRIBE] = vlib_system_subscribe,
            [V_VERB_UNSUBSCRIBE] = vlib_system_unsubscribe,
            [V_VERB_NOTIFY] = vlib_system_notify,
        },
};

struct vii_class vii_system_class = {
    .id = V_CLASS_SYSTEM,
    .contract = &system_contract,
    .ops = &system_ops,
};
