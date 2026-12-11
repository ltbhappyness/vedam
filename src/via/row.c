/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "row.h"

#include "core/node.h"
#include "ds/hash.h"
#include "platform/memory.h"
#include "platform/thread.h"

#include <stdatomic.h>
#include <stdint.h>

/**
 * First bucket count of a class index. The table doubles as it fills.
 */
enum { VII_INDEX_INITIAL_BUCKETS = 32 };

/**
 * Object index for one class. A singleton uses the same table with the empty key.
 * vii_class_store_create allocates it and vii_class_store_deinit frees it.
 */
struct vii_class_store {
    struct vds_hash *index;
    /* Covers find, insert, remove, and the reference taken at find. */
    vplatform_mutex_t index_mutex;
    vuint32_t reg_seq;
    int ready;
};

/**
 * @brief Drop one reference and destroy @p row when it was the last.
 *
 * @param[in] row Object row
 */
static void release_row(struct vii_row *row);

/**
 * @brief Destroy the locks stored on @p locks.
 *
 * @param[in] locks Lock array. NULL is ignored.
 * @param[in] n     Entries in @p locks
 */
static void free_locks(vlock_t **locks, vuint32_t n)
{
    vuint32_t i;

    if (locks == NULL) {
        return;
    }
    for (i = 0; i < n; i++) {
        if (locks[i] != NULL) {
            (void)vlock_destroy(locks[i]);
        }
    }
    vplatform_free(locks);
}

/**
 * @brief Free a row whose reference count reached zero.
 *
 * @param[in] row Object row
 */
static void destroy_row(struct vii_row *row)
{
    free_locks(row->attr_locks, row->attr_count);
    vplatform_free(row->subscribed);
    /* The private object is not freed. */
    vii_row_freed();
    vplatform_free(row);
}

/**
 * @brief Drop one reference and destroy @p row when it was the last.
 *
 * @param[in] row Object row
 */
static void release_row(struct vii_row *row)
{
    vuint32_t prev;

    if (row == NULL) {
        return;
    }
    prev = atomic_fetch_sub_explicit(&row->ref, 1, memory_order_acq_rel);
    if (prev == 1) {
        destroy_row(row);
    }
}

/**
 * @brief Return the open store, or a failure status.
 *
 * @param[in]  cls Class
 * @param[out] out Receives the store
 * @return V_STATUS_SUCCESS or V_STATUS_FAILED_PRECONDITION.
 */
static v_status_t require_ready_store(struct vii_class *cls, struct vii_class_store **out)
{
    struct vii_class_store *store;

    if (cls == NULL || cls->contract == NULL || cls->store == NULL) {
        return V_STATUS_FAILED_PRECONDITION;
    }
    store = cls->store;
    if (!store->ready || store->index == NULL) {
        return V_STATUS_FAILED_PRECONDITION;
    }
    *out = store;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Take the index exclusion.
 *
 * @param[in,out] store Class store
 */
static void lock_index(struct vii_class_store *store)
{
    (void)vplatform_mutex_lock(&store->index_mutex);
}

/**
 * @brief Release the index exclusion.
 *
 * @param[in,out] store Class store
 */
static void unlock_index(struct vii_class_store *store)
{
    (void)vplatform_mutex_unlock(&store->index_mutex);
}

/**
 * @brief Find @p key. The caller holds index_mutex.
 *
 * @param[in] store   Class store
 * @param[in] key     Object key
 * @param[in] key_len Key length
 * @return The row, or NULL.
 */
static struct vii_row *find_indexed_row(struct vii_class_store *store, const void *key,
                                        vuint32_t key_len)
{
    void *value = NULL;
    v_status_t st;

    st = vds_hash_get(store->index, key, key_len, &value);
    if (st != V_STATUS_SUCCESS) {
        return NULL;
    }
    return value;
}

/**
 * @brief Double the bucket array when the next insert would fill it.
 *
 * The new array is allocated before index_mutex is taken.
 *
 * @param[in,out] store Class store
 * @return V_STATUS_SUCCESS or V_STATUS_NO_MEMORY.
 */
static v_status_t grow_index(struct vii_class_store *store)
{
    struct vds_list *fresh;
    struct vds_list *old;
    vuint32_t n;
    vuint32_t old_n = 0;

    lock_index(store);
    n = store->index->nbucket << 1;
    if (store->index->count < store->index->nbucket) {
        unlock_index(store);
        return V_STATUS_SUCCESS;
    }
    unlock_index(store);
    if (n == 0) {
        return V_STATUS_NO_MEMORY;
    }
    fresh = vds_hash_prepare(n);
    if (fresh == NULL) {
        return V_STATUS_NO_MEMORY;
    }
    lock_index(store);
    if (store->index->count < store->index->nbucket) {
        unlock_index(store);
        vds_hash_buckets_free(fresh);
        return V_STATUS_SUCCESS;
    }
    old = vds_hash_swap(store->index, fresh, n, &old_n);
    unlock_index(store);
    vds_hash_buckets_free(old);
    (void)old_n;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Insert @p row or return the row already stored. Adds one reference either way.
 *
 * @param[in,out] store    Class store
 * @param[in]     key      Object key
 * @param[in]     key_len  Key length
 * @param[in]     row      Row to insert
 * @param[out]    existing Receives the indexed row when the key is present
 * @return V_STATUS_SUCCESS, V_STATUS_ITEM_ALREADY_EXISTS, or V_STATUS_NO_MEMORY.
 */
static v_status_t index_put(struct vii_class_store *store, const void *key, vuint32_t key_len,
                            struct vii_row *row, struct vii_row **existing)
{
    struct vds_hash_node *node;
    v_status_t st;

    node = vds_hash_node_make(key, key_len, row);
    if (node == NULL) {
        return V_STATUS_NO_MEMORY;
    }
    for (;;) {
        struct vii_row *found;

        lock_index(store);
        found = find_indexed_row(store, key, key_len);
        if (found != NULL) {
            vii_row_hold(found);
            unlock_index(store);
            vplatform_free(node);
            *existing = found;
            return V_STATUS_ITEM_ALREADY_EXISTS;
        }
        if (store->index->count < store->index->nbucket) {
            st = vds_hash_insert(store->index, node);
            if (st == V_STATUS_SUCCESS) {
                vii_row_hold(row);
                unlock_index(store);
                *existing = NULL;
                return V_STATUS_SUCCESS;
            }
            unlock_index(store);
            vplatform_free(node);
            return st;
        }
        unlock_index(store);
        st = grow_index(store);
        if (st != V_STATUS_SUCCESS) {
            vplatform_free(node);
            return st;
        }
    }
}

/**
 * @brief Allocate a row and its attribute locks. Nothing is published.
 *
 * @param[in]  cls Class
 * @param[out] out Receives the row
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_FAILED_PRECONDITION,
 *         or V_STATUS_NO_MEMORY.
 */
v_status_t vii_row_new(struct vii_class *cls, struct vii_row **out)
{
    struct vii_row *row;
    vedam_t *node;
    vlock_t **locks = NULL;
    vuint8_t *flags = NULL;
    vuint32_t n;
    vuint32_t i;
    v_status_t st;

    if (out == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    *out = NULL;
    if (cls == NULL || cls->contract == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    n = cls->contract->attr_count;
    if (n > (SIZE_MAX / sizeof(*locks))) {
        return V_STATUS_NO_MEMORY;
    }
    node = vedam_node();
    if (node == NULL || node->lock_group == NULL) {
        return V_STATUS_FAILED_PRECONDITION;
    }
    row = vplatform_calloc(1, sizeof(*row));
    if (row == NULL) {
        return V_STATUS_NO_MEMORY;
    }
    atomic_init(&row->ref, 1); /* The caller holds the only reference. */
    atomic_init(&row->live, 0);
    if (n == 0) {
        *out = row;
        return V_STATUS_SUCCESS;
    }
    locks = vplatform_calloc(n, sizeof(*locks));
    flags = vplatform_calloc(n, sizeof(*flags));
    if (locks == NULL || flags == NULL) {
        vplatform_free(locks);
        vplatform_free(flags);
        vplatform_free(row);
        return V_STATUS_NO_MEMORY;
    }
    for (i = 0; i < n; i++) {
        st = vlock_create(&locks[i], node->lock_group);
        if (st != V_STATUS_SUCCESS) {
            free_locks(locks, n);
            vplatform_free(flags);
            vplatform_free(row);
            return st;
        }
    }
    row->attr_locks = locks;
    row->subscribed = flags;
    row->attr_count = n;
    *out = row;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Find @p key and add one reference for the caller.
 *
 * @param[in]  cls     Class
 * @param[in]  key     Object key, or NULL when @p key_len is 0
 * @param[in]  key_len Key length
 * @param[out] out     Receives the row
 * @return V_STATUS_SUCCESS, V_STATUS_ITEM_NOT_FOUND, V_STATUS_FAILED_PRECONDITION,
 *         or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vii_row_find(struct vii_class *cls, const void *key, vuint32_t key_len,
                        struct vii_row **out)
{
    struct vii_class_store *store;
    struct vii_row *row;
    v_status_t st;

    if (out == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    *out = NULL;
    st = require_ready_store(cls, &store);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    lock_index(store);
    row = find_indexed_row(store, key, key_len);
    if (row != NULL) {
        vii_row_hold(row);
    }
    unlock_index(store);
    if (row == NULL) {
        return V_STATUS_ITEM_NOT_FOUND;
    }
    *out = row;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Insert @p row, or hand back the row already stored under @p key.
 *
 * @param[in]  cls      Class
 * @param[in]  key      Object key, or NULL when @p key_len is 0
 * @param[in]  key_len  Key length
 * @param[in]  row      Row to insert
 * @param[out] existing Receives the indexed row when the key is already present
 * @return V_STATUS_SUCCESS, V_STATUS_ITEM_ALREADY_EXISTS, V_STATUS_NO_MEMORY,
 *         V_STATUS_FAILED_PRECONDITION, or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vii_row_insert(struct vii_class *cls, const void *key, vuint32_t key_len,
                          struct vii_row *row, struct vii_row **existing)
{
    struct vii_class_store *store;
    v_status_t st;

    if (existing == NULL || row == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    *existing = NULL;
    st = require_ready_store(cls, &store);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    return index_put(store, key, key_len, row, existing);
}

/**
 * @brief Remove @p row from the table when the key still maps to it, and drop the table reference.
 *
 * @param[in] cls     Class
 * @param[in] key     Object key, or NULL when @p key_len is 0
 * @param[in] key_len Key length
 * @param[in] row     Indexed row
 */
void vii_row_remove(struct vii_class *cls, const void *key, vuint32_t key_len, struct vii_row *row)
{
    struct vii_class_store *store;
    struct vii_row *found;

    if (row == NULL || require_ready_store(cls, &store) != V_STATUS_SUCCESS) {
        return;
    }
    lock_index(store);
    found = find_indexed_row(store, key, key_len);
    if (found != row) {
        unlock_index(store);
        return;
    }
    (void)vds_hash_del(store->index, key, key_len);
    unlock_index(store);
    release_row(row);
}

/**
 * @brief Add one reference. The caller already owns another reference.
 *
 * @param[in] row Object row
 */
void vii_row_hold(struct vii_row *row)
{
    if (row == NULL) {
        return;
    }
    atomic_fetch_add_explicit(&row->ref, 1, memory_order_acq_rel);
}

/**
 * @brief Drop one reference. The last one destroys the locks and frees the row.
 *
 * @param[in] row Object row
 */
void vii_row_release(struct vii_row *row)
{
    release_row(row);
}

/**
 * @brief Return the lock stored at @p slot.
 *
 * @param[in] row  Object row
 * @param[in] slot Attribute slot
 * @return The lock, or NULL when this build has no Wait-Die locks or @p slot is out of range.
 */
vlock_t *vii_row_lock_at(const struct vii_row *row, vuint32_t slot)
{
    if (row == NULL || row->attr_locks == NULL || slot >= row->attr_count) {
        return NULL;
    }
    return row->attr_locks[slot];
}

/**
 * @brief Return the private object stored on @p row.
 *
 * @param[in] row Object row
 * @return The private object, or NULL when none is stored.
 */
void *vii_row_priv(const struct vii_row *row)
{
    if (row == NULL) {
        return NULL;
    }
    return row->priv;
}

/**
 * @brief Store @p priv on @p row. Does not free the previous object.
 *
 * @param[in,out] row  Object row
 * @param[in]     priv Private object, or NULL
 */
void vii_row_set_priv(struct vii_row *row, void *priv)
{
    if (row == NULL) {
        return;
    }
    row->priv = priv;
}

/**
 * @brief Map @p id to its attribute slot.
 *
 * @param[in]  cls  Class
 * @param[in]  id   Attribute id
 * @param[out] slot Receives the slot
 * @return V_STATUS_SUCCESS or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vii_row_slot(const struct vii_class *cls, v_attr_id_t id, vuint32_t *slot)
{
    const struct vii_contract *contract;
    vuint32_t index;

    if (slot == NULL || vii_attr_lookup(cls, id) == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    contract = cls->contract;
    index = contract->attr_by_id[id];
    if (index == 0 || index > contract->attr_count) {
        return V_STATUS_INVALID_PARAMETER;
    }
    *slot = index - 1u;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Return non-zero when @p row has been published live.
 *
 * @param[in] row Object row
 * @return Non-zero when live is 1.
 */
int vii_row_is_live(const struct vii_row *row)
{
    if (row == NULL) {
        return 0;
    }
    return atomic_load_explicit(&row->live, memory_order_acquire) != 0;
}

/**
 * @brief Store @p live. The caller holds every attribute lock exclusive, or the class has none.
 *
 * @param[in,out] row  Object row
 * @param[in]     live Non-zero to publish live
 */
void vii_row_set_live(struct vii_row *row, int live)
{
    if (row == NULL) {
        return;
    }
    atomic_store_explicit(&row->live, live ? 1u : 0u, memory_order_release);
}

/**
 * @brief Record or clear subscriber flags after a successful subscribe or unsubscribe.
 *
 * @param[in] cls  Class
 * @param[in] row  Object row
 * @param[in] msg  Call message
 * @param[in] verb Subscribe or unsubscribe
 */
void vii_row_set_subscribers(struct vii_class *cls, struct vii_row *row, vi_msg_t *msg,
                             v_verb_t verb)
{
    vuint32_t i;

    if (row == NULL || msg == NULL || row->subscribed == NULL) {
        return;
    }
    if (verb == V_VERB_UNSUBSCRIBE && msg->attr_count == 0) {
        for (i = 0; i < row->attr_count; i++) {
            row->subscribed[i] = 0;
        }
        return;
    }
    if (msg->attr_list == NULL) {
        return;
    }
    for (i = 0; i < msg->attr_count; i++) {
        const struct vii_attr_meta *meta;
        vuint32_t slot;

        meta = vii_attr_lookup(cls, msg->attr_list[i].id);
        if (meta == NULL || (meta->flags & VII_F_SUBSCRIBABLE) == 0) {
            continue;
        }
        if (vii_row_slot(cls, msg->attr_list[i].id, &slot) != V_STATUS_SUCCESS ||
            slot >= row->attr_count) {
            continue;
        }
        if (verb == V_VERB_SUBSCRIBE) {
            row->subscribed[slot] = 1;
        } else if (verb == V_VERB_UNSUBSCRIBE) {
            row->subscribed[slot] = 0;
        }
    }
}

/**
 * @brief Call vii_row_changed for each named attribute whose subscriber flag is set.
 *
 * @param[in] cls Class
 * @param[in] row Object row
 * @param[in] msg Call message
 */
void vii_row_report_set(struct vii_class *cls, struct vii_row *row, vi_msg_t *msg)
{
    vuint32_t i;

    if (row == NULL || msg == NULL || msg->attr_list == NULL || row->subscribed == NULL) {
        return;
    }
    for (i = 0; i < msg->attr_count; i++) {
        vuint32_t slot;

        if (vii_row_slot(cls, msg->attr_list[i].id, &slot) != V_STATUS_SUCCESS ||
            slot >= row->attr_count) {
            continue;
        }
        if (row->subscribed[slot] != 0) {
            vii_row_changed(row, msg->attr_list[i].id);
        }
    }
}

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
__attribute__((weak)) void vii_row_changed(struct vii_row *row, v_attr_id_t id)
{
    (void)row;
    (void)id;
}

/**
 * @brief Report that a row's last reference dropped.
 *
 * A strong definition may override this. The weak body writes nothing.
 */
__attribute__((weak)) void vii_row_freed(void)
{
}

/**
 * @brief Release every row still stored in @p store. The caller holds index_mutex.
 *
 * @param[in,out] store Class store
 */
static void clear_index(struct vii_class_store *store)
{
    vds_hash_t *table;
    vuint32_t i;

    table = store->index;
    if (table == NULL) {
        return;
    }
    for (i = 0; i < table->nbucket; i++) {
        struct vds_list *pos;

        vds_list_for_each (pos, &table->bucket[i]) {
            struct vds_hash_node *node;
            struct vii_row *row;

            node = vds_container_of(pos, struct vds_hash_node, link);
            row = node->value;
            node->value = NULL;
            if (row != NULL) {
                release_row(row);
            }
        }
    }
    vds_hash_destroy(table);
    store->index = NULL;
}

/**
 * @brief Allocate the private object index and record @p reg_seq.
 *
 * @param[in,out] cls     Class. store must be NULL.
 * @param[in]     reg_seq Registration sequence, starting at 1
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_FAILED_PRECONDITION,
 *         or V_STATUS_NO_MEMORY.
 */
v_status_t vii_class_store_create(struct vii_class *cls, vuint32_t reg_seq)
{
    struct vii_class_store *store;

    if (cls == NULL || reg_seq == 0) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (cls->store != NULL) {
        return V_STATUS_FAILED_PRECONDITION;
    }
    store = vplatform_calloc(1, sizeof(*store));
    if (store == NULL) {
        return V_STATUS_NO_MEMORY;
    }
    store->reg_seq = reg_seq;
    cls->store = store;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Return the registration sequence, or 0 when @p cls has no store.
 *
 * @param[in] cls Class
 * @return The sequence written at registration.
 */
vuint32_t vii_class_reg_seq(const struct vii_class *cls)
{
    struct vii_class_store *store;

    if (cls == NULL || cls->store == NULL) {
        return 0;
    }
    store = cls->store;
    return store->reg_seq;
}

/**
 * @brief Return non-zero when the object index is open.
 *
 * @param[in] cls Class
 * @return Non-zero when init has opened the index.
 */
int vii_class_is_ready(const struct vii_class *cls)
{
    struct vii_class_store *store;

    if (cls == NULL || cls->store == NULL) {
        return 0;
    }
    store = cls->store;
    return store->ready;
}

/**
 * @brief Open one class object index.
 *
 * @param[in,out] cls Class
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, or V_STATUS_NO_MEMORY.
 */
v_status_t vii_class_store_init(struct vii_class *cls)
{
    struct vii_class_store *store;
    v_status_t st;

    if (cls == NULL || cls->contract == NULL || cls->store == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    store = cls->store;
    if (store->ready) {
        return V_STATUS_SUCCESS;
    }
    st = vds_hash_create(&store->index, VII_INDEX_INITIAL_BUCKETS);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    if (vplatform_mutex_init(&store->index_mutex) != 0) {
        vds_hash_destroy(store->index);
        store->index = NULL;
        return V_STATUS_FAILURE;
    }
    store->ready = 1;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Close one class object index and destroy rows still stored in it.
 *
 * @param[in,out] cls Class
 */
void vii_class_store_deinit(struct vii_class *cls)
{
    struct vii_class_store *store;

    if (cls == NULL || cls->store == NULL) {
        return;
    }
    store = cls->store;
    if (store->ready) {
        lock_index(store);
        clear_index(store);
        unlock_index(store);
        (void)vplatform_mutex_destroy(&store->index_mutex);
        store->ready = 0;
    }
    vplatform_free(store);
    cls->store = NULL;
}
