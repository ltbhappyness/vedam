/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VII_CLASS_H
#define VII_CLASS_H

#include "vii/meta.h"

#ifdef __cplusplus
extern "C" {
#endif

struct vedam_node;
struct vii_class;
struct vii_row;

/**
 * @brief One UUID or service-name hit stored in a node map.
 */
struct vii_name_hit {
    struct vii_name_hit *next;
    const void *key;
    vuint32_t key_len;
    v_class_id_t class_id;
    vuint32_t major;
    vuint32_t minor;
};

/**
 * @brief One UUID line carried by a class.
 */
struct vii_uuid_line {
    vuint8_t uuid[16];
    vuint32_t major;
    vuint32_t minor;
};

/**
 * @brief One gRPC service name carried by a class.
 */
struct vii_service_desc {
    const char *name;
    vuint32_t name_len;
    vuint32_t major;
    vuint32_t minor;
};

/**
 * @brief Const contract for one class: attributes, verbs, UUIDs, and service names.
 */
struct vii_contract {
    /* attr_by_id[id] is the slot plus one, or 0 when unknown. */
    const vuint32_t *attr_by_id;
    const struct vii_attr_meta *attrs;
    vuint32_t attr_id_max;
    vuint32_t attr_count;
    /* Bit per verb an external origin may call. */
    vuint32_t external_verbs;
    /* Non-zero when the class holds one object and no key. */
    vuint8_t singleton;
    const struct vii_uuid_line *uuids;
    vuint32_t uuid_count;
    const struct vii_uuid_line *latest;
    const struct vii_service_desc *services;
    vuint32_t service_count;
};

/**
 * @brief Open the class index.
 *
 * @param[in,out] cls Class being opened
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
typedef v_status_t (*vii_class_init_fn)(struct vii_class *cls);

/**
 * @brief Close the class index and free rows still stored in it.
 *
 * @param[in,out] cls Class being closed
 */
typedef void (*vii_class_deinit_fn)(struct vii_class *cls);

/**
 * @brief Operations for one registered class.
 *
 * The class object that points here lives for the process. init and deinit
 * open and close the private object index.
 */
struct vii_class_ops {
    vii_class_init_fn init;
    vii_class_deinit_fn deinit;
    vii_body_fn verb[V_VERB_COUNT];
};

/**
 * @brief One registered class.
 *
 * The class object lives for the process. The store pointer is the object
 * index. The class layer allocates it at registration and frees it when the
 * index is closed.
 */
struct vii_class {
    v_class_id_t id;
    const struct vii_contract *contract;
    const struct vii_class_ops *ops;
    /* Private object index. NULL until registration. */
    void *store;
};

/**
 * @brief Publish @p cls on @p node and insert its UUID and service names.
 *
 * Called only from vedam_init, before the first call can arrive. A duplicate
 * id, UUID, or service name is rejected and the table is left unchanged.
 *
 * @param[in,out] node Node whose class list and name maps are open
 * @param[in,out] cls  Class to publish
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_ITEM_ALREADY_EXISTS,
 *         V_STATUS_FAILED_PRECONDITION, or V_STATUS_NO_MEMORY.
 */
v_status_t vii_class_add(struct vedam_node *node, struct vii_class *cls);

/**
 * @brief Return the class stored at @p id, or NULL when the slot is empty.
 *
 * @param[in] node Node
 * @param[in] id   Class id
 * @return The class, or NULL.
 */
struct vii_class *vii_class_get(struct vedam_node *node, v_class_id_t id);

/**
 * @brief Register every built-in class on @p node.
 *
 * @param[in,out] node Node whose class list and name maps are open
 * @return V_STATUS_SUCCESS, or the first vii_class_add failure.
 */
v_status_t vii_class_register_builtins(struct vedam_node *node);

/**
 * @brief Open the object index of every registered class, in registration order.
 *
 * @param[in,out] node Node
 * @return V_STATUS_SUCCESS, or the first open failure. Classes already opened are closed.
 */
v_status_t vii_class_init_all(struct vedam_node *node);

/**
 * @brief Close every opened class index, in reverse registration order.
 *
 * @param[in,out] node Node
 */
void vii_class_deinit_all(struct vedam_node *node);

/**
 * @brief Create empty UUID and service maps on @p node.
 *
 * @param[in,out] node Node
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vii_maps_open(struct vedam_node *node);

/**
 * @brief Free the UUID and service maps and their hit records.
 *
 * @param[in,out] node Node
 */
void vii_maps_close(struct vedam_node *node);

/**
 * @brief Free the class pointer array. The class objects themselves stay with their owners.
 *
 * @param[in,out] node Node
 */
void vii_classes_free(struct vedam_node *node);

/**
 * @brief Open one class object index.
 *
 * @param[in,out] cls Class
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vii_class_store_init(struct vii_class *cls);

/**
 * @brief Close one class object index and destroy rows still stored in it.
 *
 * @param[in,out] cls Class
 */
void vii_class_store_deinit(struct vii_class *cls);

/**
 * @brief Report that a subscribed attribute changed.
 *
 * Runs while the caller holds that attribute's exclusive lock. An
 * implementation only queues the change and returns. It does not wait,
 * take a lock, or call into Vedam. Delivery to subscribers happens later,
 * outside every lock. A strong definition may override this weak body,
 * which writes nothing.
 *
 * @param[in] row Object row
 * @param[in] id  Attribute id that changed
 */
void vii_row_changed(struct vii_row *row, v_attr_id_t id);

/**
 * @brief Report that a row's last reference dropped.
 *
 * A strong definition may override this. The weak body writes nothing.
 */
void vii_row_freed(void);

/**
 * @brief Return the row for @p id in @p cls, or NULL when the class does not define it.
 *
 * @param[in] cls Class
 * @param[in] id  Attribute id
 * @return The attribute row, or NULL.
 */
static inline const struct vii_attr_meta *vii_attr_lookup(const struct vii_class *cls,
                                                          v_attr_id_t id)
{
    const struct vii_contract *contract;
    vuint32_t slot;

    if (cls == NULL || cls->contract == NULL) {
        return NULL;
    }
    contract = cls->contract;
    if (contract->attr_by_id == NULL || id > contract->attr_id_max) {
        return NULL;
    }
    slot = contract->attr_by_id[id];
    if (slot == 0 || contract->attrs == NULL || slot > contract->attr_count) {
        return NULL;
    }
    return &contract->attrs[slot - 1u];
}

#ifdef __cplusplus
}
#endif

#endif /* VII_CLASS_H */
