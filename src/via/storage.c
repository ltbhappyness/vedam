/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 *
 * THIS IS GENERATED CODE AND DO NOT EDIT
 */
#include "lib/storage.h"
#include "vii/class.h"
#include "vii/class/storage.h"

static const struct vii_attr_meta storage_attrs[] = {
    {
        .id = 1,
        .flags = VII_F_READ_ONLY,
        .kind = VII_T_S32,
        .is_public = 1,
    },
    {
        .id = 2,
        .flags = VII_F_READ_ONLY | VII_F_SUBSCRIBABLE,
        .kind = VII_T_S32,
        .is_public = 1,
    },
};

static const vuint32_t storage_attr_by_id[] = {0, 1, 2};

static const struct vii_uuid_line storage_uuids[] = {
    {.uuid = {0x77, 0x14, 0x5e, 0x11, 0xa4, 0x7c, 0x50, 0xda, 0xbc, 0x42, 0xa9, 0x1a, 0xd8, 0xd7,
              0x64, 0xb8},
     .major = 1,
     .minor = 0},
};

static const struct vii_service_desc storage_services[] = {
    {.name = "vedam.storage.v1.StorageService", .name_len = 31, .major = 1, .minor = 0},
};

static const struct vii_contract storage_contract = {
    .attr_by_id = storage_attr_by_id,
    .attrs = storage_attrs,
    .attr_id_max = 2,
    .attr_count = 2,
    .external_verbs = (1u << V_VERB_GET) | (1u << V_VERB_SUBSCRIBE) | (1u << V_VERB_UNSUBSCRIBE),
    .singleton = 0,
    .uuids = storage_uuids,
    .uuid_count = 1,
    .latest = &storage_uuids[0],
    .services = storage_services,
    .service_count = 1,
};

static const struct vii_class_ops storage_ops = {
    .init = vii_class_store_init,
    .deinit = vii_class_store_deinit,
    .verb =
        {
            [V_VERB_CREATE] = vlib_storage_create,
            [V_VERB_GET] = vlib_storage_get,
            [V_VERB_SET] = vlib_storage_set,
            [V_VERB_DELETE] = vlib_storage_delete,
            [V_VERB_SUBSCRIBE] = vlib_storage_subscribe,
            [V_VERB_UNSUBSCRIBE] = vlib_storage_unsubscribe,
            [V_VERB_NOTIFY] = vlib_storage_notify,
        },
};

struct vii_class vii_storage_class = {
    .id = V_CLASS_STORAGE,
    .contract = &storage_contract,
    .ops = &storage_ops,
};
