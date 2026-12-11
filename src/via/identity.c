/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 *
 * THIS IS GENERATED CODE AND DO NOT EDIT
 */
#include "lib/identity.h"
#include "vii/class.h"
#include "vii/class/identity.h"

static const struct vii_attr_meta identity_attrs[] = {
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

static const vuint32_t identity_attr_by_id[] = {0, 1, 2};

static const struct vii_uuid_line identity_uuids[] = {
    {.uuid = {0x29, 0xeb, 0x31, 0x2d, 0x05, 0x7d, 0x59, 0x30, 0xbc, 0x70, 0xbc, 0x6b, 0x01, 0xcb,
              0x45, 0xab},
     .major = 1,
     .minor = 0},
};

static const struct vii_service_desc identity_services[] = {
    {.name = "vedam.identity.v1.IdentityService", .name_len = 33, .major = 1, .minor = 0},
};

static const struct vii_contract identity_contract = {
    .attr_by_id = identity_attr_by_id,
    .attrs = identity_attrs,
    .attr_id_max = 2,
    .attr_count = 2,
    .external_verbs = (1u << V_VERB_GET) | (1u << V_VERB_SUBSCRIBE) | (1u << V_VERB_UNSUBSCRIBE),
    .singleton = 0,
    .uuids = identity_uuids,
    .uuid_count = 1,
    .latest = &identity_uuids[0],
    .services = identity_services,
    .service_count = 1,
};

static const struct vii_class_ops identity_ops = {
    .init = vii_class_store_init,
    .deinit = vii_class_store_deinit,
    .verb =
        {
            [V_VERB_CREATE] = vlib_identity_create,
            [V_VERB_GET] = vlib_identity_get,
            [V_VERB_SET] = vlib_identity_set,
            [V_VERB_DELETE] = vlib_identity_delete,
            [V_VERB_SUBSCRIBE] = vlib_identity_subscribe,
            [V_VERB_UNSUBSCRIBE] = vlib_identity_unsubscribe,
            [V_VERB_NOTIFY] = vlib_identity_notify,
        },
};

struct vii_class vii_identity_class = {
    .id = V_CLASS_IDENTITY,
    .contract = &identity_contract,
    .ops = &identity_ops,
};
