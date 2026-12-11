/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 *
 * THIS IS GENERATED CODE AND DO NOT EDIT
 */
#include "lib/contract.h"
#include "vii/class.h"
#include "vii/class/contract.h"

static const struct vii_attr_meta contract_attrs[] = {
    {
        .id = 3,
        .flags = VII_F_READ_ONLY,
        .kind = VII_T_U32,
        .is_public = 0,
    },
    {
        .id = 4,
        .flags = VII_F_READ_ONLY,
        .kind = VII_T_U32,
        .is_public = 0,
    },
};

static const vuint32_t contract_attr_by_id[] = {0, 0, 0, 1, 2};

static const struct vii_uuid_line contract_uuids[] = {
    {.uuid = {0xf8, 0xc5, 0xc5, 0x5f, 0x54, 0xb9, 0x5e, 0x5b, 0xad, 0xea, 0xd3, 0x92, 0xc8, 0xb4,
              0x8c, 0xcd},
     .major = 1,
     .minor = 0},
};

static const struct vii_service_desc contract_services[] = {
    {.name = "vedam.contract.v1.ContractService", .name_len = 33, .major = 1, .minor = 0},
};

static const struct vii_contract contract_contract = {
    .attr_by_id = contract_attr_by_id,
    .attrs = contract_attrs,
    .attr_id_max = 4,
    .attr_count = 2,
    .external_verbs = (1u << V_VERB_GET) | (1u << V_VERB_SUBSCRIBE) | (1u << V_VERB_UNSUBSCRIBE),
    .singleton = 1,
    .uuids = contract_uuids,
    .uuid_count = 1,
    .latest = &contract_uuids[0],
    .services = contract_services,
    .service_count = 1,
};

static const struct vii_class_ops contract_ops = {
    .init = vii_class_store_init,
    .deinit = vii_class_store_deinit,
    .verb =
        {
            [V_VERB_CREATE] = vlib_contract_create,
            [V_VERB_GET] = vlib_contract_get,
            [V_VERB_SET] = vlib_contract_set,
            [V_VERB_DELETE] = vlib_contract_delete,
            [V_VERB_SUBSCRIBE] = vlib_contract_subscribe,
            [V_VERB_UNSUBSCRIBE] = vlib_contract_unsubscribe,
            [V_VERB_NOTIFY] = vlib_contract_notify,
        },
};

struct vii_class vii_contract_class = {
    .id = V_CLASS_CONTRACT,
    .contract = &contract_contract,
    .ops = &contract_ops,
};
