/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "vii/class.h"
#include "vii/class/contract.h"
#include "vii/class/identity.h"
#include "vii/class/plugin.h"
#include "vii/class/security.h"
#include "vii/class/storage.h"
#include "vii/class/system.h"

#include "core/node.h"
#include "ds/hash.h"
#include "platform/memory.h"
#include "row.h"

#include <stdint.h>

enum { VII_BUILTIN_LAST = 6, VII_REG_SEQ_FIRST = 1, VII_CLASS_CAP_START = 8 };

/**
 * @brief Grow @p node->classes so index @p need - 1 is in range.
 *
 * @param[in,out] node Node
 * @param[in]     need Slot count required
 * @return V_STATUS_SUCCESS or V_STATUS_NO_MEMORY.
 */
static v_status_t grow_classes(struct vedam_node *node, vuint32_t need)
{
    struct vii_class **fresh;
    vuint32_t cap;

    if (need <= node->class_cap) {
        return V_STATUS_SUCCESS;
    }
    if (need > (SIZE_MAX / sizeof(*fresh))) {
        return V_STATUS_NO_MEMORY;
    }
    cap = node->class_cap == 0 ? VII_CLASS_CAP_START : node->class_cap;
    while (cap < need) {
        if (cap > (UINT32_MAX / 2u)) {
            cap = need;
            break;
        }
        cap *= 2u;
    }
    fresh = vplatform_calloc(cap, sizeof(*fresh));
    if (fresh == NULL) {
        return V_STATUS_NO_MEMORY;
    }
    if (node->classes != NULL && node->class_cap != 0) {
        vplatform_memcpy(fresh, node->classes, (size_t)node->class_cap * sizeof(*fresh));
    }
    vplatform_free(node->classes);
    node->classes = fresh;
    node->class_cap = cap;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Remove hits prepended after @p mark and delete their hash keys.
 *
 * @param[in,out] head List head
 * @param[in]     mark Previous head. Hits after this stay.
 * @param[in,out] map  Hash those hits were inserted into
 */
static void hits_rollback(struct vii_name_hit **head, struct vii_name_hit *mark, vds_hash_t *map)
{
    while (*head != mark) {
        struct vii_name_hit *hit = *head;

        *head = hit->next;
        if (map != NULL && hit->key != NULL) {
            (void)vds_hash_del(map, hit->key, hit->key_len);
        }
        vplatform_free(hit);
    }
}

/**
 * @brief Insert one name hit when the key is not already present.
 *
 * @param[in,out] head     Hit list
 * @param[in,out] map      Hash map
 * @param[in]     key      Key bytes
 * @param[in]     key_len  Key length
 * @param[in]     class_id Class id
 * @param[in]     major    Major
 * @param[in]     minor    Minor
 * @return V_STATUS_SUCCESS, V_STATUS_ITEM_ALREADY_EXISTS, or V_STATUS_NO_MEMORY.
 */
static v_status_t hit_insert(struct vii_name_hit **head, vds_hash_t *map, const void *key,
                             vuint32_t key_len, v_class_id_t class_id, vuint32_t major,
                             vuint32_t minor)
{
    struct vii_name_hit *hit;
    void *found = NULL;
    v_status_t st;

    st = vds_hash_get(map, key, key_len, &found);
    if (st == V_STATUS_SUCCESS) {
        return V_STATUS_ITEM_ALREADY_EXISTS;
    }
    hit = vplatform_calloc(1, sizeof(*hit));
    if (hit == NULL) {
        return V_STATUS_NO_MEMORY;
    }
    hit->key = key;
    hit->key_len = key_len;
    hit->class_id = class_id;
    hit->major = major;
    hit->minor = minor;
    hit->next = *head;
    *head = hit;
    st = vds_hash_set(map, key, key_len, hit);
    if (st != V_STATUS_SUCCESS) {
        *head = hit->next;
        vplatform_free(hit);
    }
    return st;
}

/**
 * @brief Insert every UUID line and service name for @p cls.
 *
 * @param[in,out] node Node
 * @param[in]     cls  Class whose contract is filled
 * @return V_STATUS_SUCCESS, V_STATUS_ITEM_ALREADY_EXISTS, or V_STATUS_NO_MEMORY.
 */
static v_status_t insert_names(struct vedam_node *node, struct vii_class *cls)
{
    const struct vii_contract *contract = cls->contract;
    struct vii_name_hit *uuids = node->uuid_hits;
    struct vii_name_hit *services = node->service_hits;
    struct vii_name_hit *uuid_mark = uuids;
    struct vii_name_hit *service_mark = services;
    vuint32_t i;
    v_status_t st = V_STATUS_SUCCESS;

    for (i = 0; i < contract->uuid_count; i++) {
        const struct vii_uuid_line *line = &contract->uuids[i];

        st = hit_insert(&uuids, node->uuid_map, line->uuid, 16, cls->id, line->major, line->minor);
        if (st != V_STATUS_SUCCESS) {
            goto out_rollback;
        }
    }
    for (i = 0; i < contract->service_count; i++) {
        const struct vii_service_desc *desc = &contract->services[i];

        st = hit_insert(&services, node->service_map, desc->name, desc->name_len, cls->id,
                        desc->major, desc->minor);
        if (st != V_STATUS_SUCCESS) {
            goto out_rollback;
        }
    }
    node->uuid_hits = uuids;
    node->service_hits = services;
    return V_STATUS_SUCCESS;

out_rollback:
    hits_rollback(&services, service_mark, node->service_map);
    hits_rollback(&uuids, uuid_mark, node->uuid_map);
    node->uuid_hits = uuids;
    node->service_hits = services;
    return st;
}

/**
 * @brief Choose the next free id at or above the first slot past the built-in ids.
 *
 * @param[in,out] node Node
 * @param[out]    out  Receives the id
 * @return V_STATUS_SUCCESS or V_STATUS_NO_MEMORY.
 */
static v_status_t alloc_local_id(struct vedam_node *node, v_class_id_t *out)
{
    vuint32_t id;
    v_status_t st;

    for (id = VII_BUILTIN_LAST + 1u; id < node->class_cap; id++) {
        if (node->classes[id] == NULL) {
            *out = id;
            return V_STATUS_SUCCESS;
        }
    }
    id = node->class_cap < (VII_BUILTIN_LAST + 1u) ? (VII_BUILTIN_LAST + 1u) : node->class_cap;
    st = grow_classes(node, id + 1u);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    *out = id;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Publish @p cls on @p node and insert its UUID and service names.
 *
 * Called only from vedam_init, before the first call can arrive.
 *
 * @param[in,out] node Node whose class list and name maps are open
 * @param[in,out] cls  Class to publish
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_ITEM_ALREADY_EXISTS,
 *         V_STATUS_FAILED_PRECONDITION, or V_STATUS_NO_MEMORY.
 */
v_status_t vii_class_add(struct vedam_node *node, struct vii_class *cls)
{
    v_class_id_t original;
    v_class_id_t id;
    vuint32_t seq;
    v_status_t st;

    if (node == NULL || cls == NULL || cls->contract == NULL || cls->ops == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (node->uuid_map == NULL || node->service_map == NULL) {
        return V_STATUS_FAILED_PRECONDITION;
    }
    original = cls->id;
    if (cls->id == V_CLASS_UNSPECIFIED) {
        st = alloc_local_id(node, &id);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
        cls->id = id;
    } else {
        st = grow_classes(node, cls->id + 1u);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
        if (node->classes[cls->id] != NULL) {
            return V_STATUS_ITEM_ALREADY_EXISTS;
        }
    }
    if (node->next_class_seq == 0) {
        node->next_class_seq = VII_REG_SEQ_FIRST;
    }
    seq = node->next_class_seq;
    st = vii_class_store_create(cls, seq);
    if (st != V_STATUS_SUCCESS) {
        cls->id = original;
        return st;
    }
    st = insert_names(node, cls);
    if (st != V_STATUS_SUCCESS) {
        vii_class_store_deinit(cls);
        cls->id = original;
        return st;
    }
    node->next_class_seq = seq + 1u;
    node->classes[cls->id] = cls;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Return the class stored at @p id, or NULL when the slot is empty.
 *
 * @param[in] node Node
 * @param[in] id   Class id
 * @return The class, or NULL.
 */
struct vii_class *vii_class_get(struct vedam_node *node, v_class_id_t id)
{
    if (node == NULL || node->classes == NULL || id >= node->class_cap) {
        return NULL;
    }
    return node->classes[id];
}

/**
 * @brief Return the next class in registration order after @p after.
 *
 * @p reverse selects the greatest sequence still below @p after.
 *
 * @param[in] node    Node
 * @param[in] after   Sequence cursor
 * @param[in] reverse Non-zero to walk backward
 * @param[in] ready   Non-zero to skip classes whose index is closed
 * @return The class, or NULL when the walk is finished.
 */
static struct vii_class *walk_next(struct vedam_node *node, vuint32_t after, int reverse, int ready)
{
    struct vii_class *best = NULL;
    vuint32_t i;

    if (node == NULL || node->classes == NULL) {
        return NULL;
    }
    for (i = 0; i < node->class_cap; i++) {
        struct vii_class *cls = node->classes[i];
        vuint32_t seq;

        if (cls == NULL) {
            continue;
        }
        seq = vii_class_reg_seq(cls);
        if (seq == 0) {
            continue;
        }
        if (ready && !vii_class_is_ready(cls)) {
            continue;
        }
        if (!reverse) {
            if (seq <= after) {
                continue;
            }
            if (best == NULL || seq < vii_class_reg_seq(best)) {
                best = cls;
            }
        } else if (seq < after && (best == NULL || seq > vii_class_reg_seq(best))) {
            best = cls;
        }
    }
    return best;
}

/**
 * @brief Open the object index of every registered class, in registration order.
 *
 * @param[in,out] node Node
 * @return V_STATUS_SUCCESS, or the first open failure. Classes already opened are closed.
 */
v_status_t vii_class_init_all(struct vedam_node *node)
{
    struct vii_class *cls;
    vuint32_t cursor = 0;
    v_status_t st;

    if (node == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    for (;;) {
        cls = walk_next(node, cursor, 0, 0);
        if (cls == NULL) {
            return V_STATUS_SUCCESS;
        }
        cursor = vii_class_reg_seq(cls);
        if (cls->ops == NULL || cls->ops->init == NULL) {
            st = V_STATUS_NOT_IMPLEMENTED;
        } else {
            st = cls->ops->init(cls);
        }
        if (st != V_STATUS_SUCCESS) {
            vii_class_deinit_all(node);
            return st;
        }
    }
}

/**
 * @brief Close every opened class index, in reverse registration order.
 *
 * @param[in,out] node Node
 */
void vii_class_deinit_all(struct vedam_node *node)
{
    struct vii_class *cls;
    vuint32_t cursor = UINT32_MAX;

    for (;;) {
        cls = walk_next(node, cursor, 1, 1);
        if (cls == NULL) {
            return;
        }
        cursor = vii_class_reg_seq(cls);
        if (cls->ops != NULL && cls->ops->deinit != NULL) {
            cls->ops->deinit(cls);
        }
    }
}

/**
 * @brief Create empty UUID and service maps on @p node.
 *
 * @param[in,out] node Node
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vii_maps_open(struct vedam_node *node)
{
    v_status_t st;

    if (node == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (node->uuid_map != NULL || node->service_map != NULL) {
        return V_STATUS_SUCCESS;
    }
    st = vds_hash_create(&node->uuid_map, 16);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    st = vds_hash_create(&node->service_map, 16);
    if (st != V_STATUS_SUCCESS) {
        vds_hash_destroy(node->uuid_map);
        node->uuid_map = NULL;
    }
    return st;
}

/**
 * @brief Free one hit list. The hash is destroyed by the caller.
 *
 * @param[in] head Hit list
 */
static void hits_free(struct vii_name_hit *head)
{
    while (head != NULL) {
        struct vii_name_hit *next = head->next;

        vplatform_free(head);
        head = next;
    }
}

/**
 * @brief Free the UUID and service maps and their hit records.
 *
 * @param[in,out] node Node
 */
void vii_maps_close(struct vedam_node *node)
{
    if (node == NULL) {
        return;
    }
    if (node->uuid_map != NULL) {
        vds_hash_destroy(node->uuid_map);
        node->uuid_map = NULL;
    }
    if (node->service_map != NULL) {
        vds_hash_destroy(node->service_map);
        node->service_map = NULL;
    }
    hits_free(node->uuid_hits);
    hits_free(node->service_hits);
    node->uuid_hits = NULL;
    node->service_hits = NULL;
}

/**
 * @brief Free the class pointer array. The class objects themselves stay with their owners.
 *
 * @param[in,out] node Node
 */
void vii_classes_free(struct vedam_node *node)
{
    vuint32_t i;

    if (node == NULL) {
        return;
    }
    if (node->classes != NULL) {
        for (i = 0; i < node->class_cap; i++) {
            if (node->classes[i] != NULL) {
                vii_class_store_deinit(node->classes[i]);
            }
        }
    }
    vplatform_free(node->classes);
    node->classes = NULL;
    node->class_cap = 0;
}

/**
 * @brief Register every built-in class on @p node.
 *
 * @param[in,out] node Node whose class list and name maps are open
 * @return V_STATUS_SUCCESS, or the first vii_class_add failure.
 */
v_status_t vii_class_register_builtins(struct vedam_node *node)
{
    static struct vii_class *const builtins[] = {
        &vii_system_class,   &vii_identity_class, &vii_storage_class,
        &vii_security_class, &vii_contract_class, &vii_plugin_class,
    };
    vuint32_t i;
    v_status_t st;

    for (i = 0; i < sizeof(builtins) / sizeof(builtins[0]); i++) {
        st = vii_class_add(node, builtins[i]);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
    }
    return V_STATUS_SUCCESS;
}
