/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 *
 * THIS IS GENERATED CODE AND DO NOT EDIT
 */
#include "lib/security.h"
#include "vii/class.h"
#include "vii/class/security.h"

static const struct vii_attr_meta security_attrs[] = {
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

static const vuint32_t security_attr_by_id[] = {0, 1, 2};

static const struct vii_uuid_line security_uuids[] = {
    {.uuid = {0x3d, 0x8d, 0x56, 0x23, 0x8c, 0xa8, 0x58, 0x5f, 0xa4, 0x34, 0x66, 0x4c, 0x1d, 0xf3,
              0x8f, 0xfa},
     .major = 1,
     .minor = 0},
};

static const struct vii_service_desc security_services[] = {
    {.name = "vedam.security.v1.SecurityService", .name_len = 33, .major = 1, .minor = 0},
};

static const struct vii_contract security_contract = {
    .attr_by_id = security_attr_by_id,
    .attrs = security_attrs,
    .attr_id_max = 2,
    .attr_count = 2,
    .external_verbs = (1u << V_VERB_GET) | (1u << V_VERB_SUBSCRIBE) | (1u << V_VERB_UNSUBSCRIBE),
    .singleton = 1,
    .uuids = security_uuids,
    .uuid_count = 1,
    .latest = &security_uuids[0],
    .services = security_services,
    .service_count = 1,
};

static const struct vii_class_ops security_ops = {
    .init = vii_class_store_init,
    .deinit = vii_class_store_deinit,
    .verb =
        {
            [V_VERB_CREATE] = vlib_security_create,
            [V_VERB_GET] = vlib_security_get,
            [V_VERB_SET] = vlib_security_set,
            [V_VERB_DELETE] = vlib_security_delete,
            [V_VERB_SUBSCRIBE] = vlib_security_subscribe,
            [V_VERB_UNSUBSCRIBE] = vlib_security_unsubscribe,
            [V_VERB_NOTIFY] = vlib_security_notify,
        },
};

struct vii_class vii_security_class = {
    .id = V_CLASS_SECURITY,
    .contract = &security_contract,
    .ops = &security_ops,
};
