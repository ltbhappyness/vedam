/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 *
 * THIS IS GENERATED CODE AND DO NOT EDIT
 */
#include "lib/plugin.h"
#include "vii/class.h"
#include "vii/class/plugin.h"

static const struct vii_attr_meta plugin_attrs[] = {
    {
        .id = 1,
        .flags = VII_F_READ_ONLY,
        .kind = VII_T_S32,
        .is_public = 0,
    },
};

static const vuint32_t plugin_attr_by_id[] = {0, 1};

static const struct vii_uuid_line plugin_uuids[] = {
    {.uuid = {0xc8, 0xb1, 0xba, 0x03, 0xa6, 0x73, 0x5b, 0xa4, 0x95, 0x04, 0x45, 0x23, 0xcf, 0xaf,
              0xc7, 0x62},
     .major = 1,
     .minor = 0},
};

static const struct vii_service_desc plugin_services[] = {
    {.name = "vedam.plugin.v1.PluginService", .name_len = 29, .major = 1, .minor = 0},
};

static const struct vii_contract plugin_contract = {
    .attr_by_id = plugin_attr_by_id,
    .attrs = plugin_attrs,
    .attr_id_max = 1,
    .attr_count = 1,
    .external_verbs = (1u << V_VERB_GET) | (1u << V_VERB_SUBSCRIBE) | (1u << V_VERB_UNSUBSCRIBE),
    .singleton = 1,
    .uuids = plugin_uuids,
    .uuid_count = 1,
    .latest = &plugin_uuids[0],
    .services = plugin_services,
    .service_count = 1,
};

static const struct vii_class_ops plugin_ops = {
    .init = vii_class_store_init,
    .deinit = vii_class_store_deinit,
    .verb =
        {
            [V_VERB_CREATE] = vlib_plugin_create,
            [V_VERB_GET] = vlib_plugin_get,
            [V_VERB_SET] = vlib_plugin_set,
            [V_VERB_DELETE] = vlib_plugin_delete,
            [V_VERB_SUBSCRIBE] = vlib_plugin_subscribe,
            [V_VERB_UNSUBSCRIBE] = vlib_plugin_unsubscribe,
            [V_VERB_NOTIFY] = vlib_plugin_notify,
        },
};

struct vii_class vii_plugin_class = {
    .id = V_CLASS_PLUGIN,
    .contract = &plugin_contract,
    .ops = &plugin_ops,
};
