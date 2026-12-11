/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 *
 * THIS IS GENERATED CODE AND DO NOT EDIT
 */
#ifndef VII_META_H
#define VII_META_H

#include "vii/types.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Attribute contract flags, one bit each.
 */
enum {
    VII_F_MANDATORY_ON_CREATE = 1u << 0, /**< Create must include this id. */
    VII_F_CREATE_ONLY = 1u << 1, /**< Only create may write this value. */
    VII_F_CREATE_AND_SET = 1u << 2, /**< Create and set may write this value. */
    VII_F_READ_ONLY = 1u << 3, /**< Do not send a new value. */
    VII_F_SET_ONLY = 1u << 4, /**< Set may write this value. */
    VII_F_KEY = 1u << 5, /**< This id is the object key. Also set Message.key. */
    VII_F_SUBSCRIBABLE = 1u << 6 /**< Subscribe and Unsubscribe may name this id. */
};

/**
 * @brief Value kinds. Every attribute type resolves to one kind.
 */
enum {
    VII_T_BOOL = 0, /**< A true or false value. */
    VII_T_S32 = 1, /**< A signed 32-bit integer. Every class enum uses this kind. */
    VII_T_U32 = 2, /**< An unsigned 32-bit integer. */
    VII_T_U64 = 3, /**< An unsigned 64-bit integer. */
    VII_T_VERSION = 4, /**< A major and minor version pair. */
    VII_T_TEXT = 5, /**< UTF-8 bytes with a length. On get, len is the room in buf. */
    VII_T_STRUCT = 6, /**< A class struct. Get writes into the struct the caller points at. */
    VII_T_LIST = 7 /**< Items of one type with a count. On get, count is the room in items. */
};

struct vii_row;

/**
 * @brief Library body for one verb of one class.
 *
 * A later create stores the private object after any nested call.
 * Delete frees it before returning success.
 *
 * @param[in]     major Vertical major from the UUID line
 * @param[in]     minor Vertical minor from the UUID line
 * @param[in,out] msg   Call message
 * @param[in]     row   Object row
 * @return The library status.
 */
typedef v_status_t (*vii_body_fn)(vuint32_t major, vuint32_t minor, vi_msg_t *msg,
                                  struct vii_row *row);

/**
 * @brief One attribute row: identity, contract flags, kind, and the limits a write must meet.
 *
 * For VII_T_LIST, @p elem_kind, @p range, and @p values describe one item, and a
 * struct item uses @p struct_index and @p size.
 */
struct vii_attr_meta {
    v_attr_id_t id;
    /* VII_F_* bits. */
    vuint32_t flags;
    /* VII_T_* kind. */
    vuint8_t kind;
    /* Non-zero when an external origin may name this id. */
    vuint8_t is_public;
    /* Non-zero when @p min and @p max apply. */
    vuint8_t has_range;
    /* Index into the struct codec table, for a struct value or item. */
    vuint32_t struct_index;
    /* VII_T_* kind of one item for VII_T_LIST, otherwise 0. */
    vuint8_t elem_kind;
    /* Bytes of one struct value or item, otherwise 0. */
    vuint32_t size;
    /* Bytes of one item for VII_T_LIST, otherwise 0. */
    vuint32_t elem_size;
    /* Longest text a write may carry, or 0 for no limit. */
    vuint32_t max_len;
    /* Most items a write may carry for VII_T_LIST, otherwise 0. */
    vuint32_t max_count;
    vuint32_t value_count;
    /* Lowest integer a write may carry. */
    vint64_t min;
    /* Highest integer a write may carry. */
    vint64_t max;
    /* Enum values a write may carry, or NULL. */
    const vint32_t *values;
};

/**
 * @brief What one verb does to the attribute list before the body runs.
 */
struct vii_verb_rule {
    /* Keep only the last entry for a repeated id. */
    vuint8_t collapse;
    /* Check the list; otherwise only the message is required. */
    vuint8_t checks_list;
    /* The caller sends values, so range, enum, and length apply. */
    vuint8_t writes_values;
};

/**
 * @brief The rule for every verb, indexed by v_verb_t.
 */
extern const struct vii_verb_rule vii_verb_rules[V_VERB_COUNT];

struct vii_class;

/**
 * @brief Check every attribute in @p msg for @p verb from @p origin.
 *
 * Writes every status_list entry and returns the first failure. When every
 * entry succeeds on create, checks that each mandatory attribute is present.
 *
 * @param[in]     cls    Class row
 * @param[in]     origin Call origin
 * @param[in,out] msg    Call message with attr_list and status_list
 * @param[in]     verb   Verb being checked
 * @return V_STATUS_SUCCESS, the first per-attribute failure, or
 *         V_STATUS_MANDATORY_ATTR_MISSING.
 */
v_status_t vii_attr_check(const struct vii_class *cls, v_origin_t origin, vi_msg_t *msg,
                          v_verb_t verb);

/**
 * @brief Run one verb of @p cls: origin gate, collapse, checks, then the library body.
 *
 * The caller already holds the locks for this call.
 *
 * @param[in]     cls  Class row
 * @param[in,out] call Internal call
 * @param[in]     row  Object row. NULL when the caller has no row.
 * @return The library status, or the first contract failure.
 */
v_status_t vii_verb(const struct vii_class *cls, vii_msg_t *call, struct vii_row *row);

#ifdef __cplusplus
}
#endif

#endif /* VII_META_H */
