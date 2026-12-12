/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "params/desc.h"
#include "yaml.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/**
 * @brief Store one integer at @p dst using the width of @p vedam.
 *
 * @param[out] dst   Destination
 * @param[in]  vedam VPARAM_BOOL .. VPARAM_I64
 * @param[in]  value Number to store
 * @param[in]  min_v Lowest accepted value
 * @param[in]  max_v Highest accepted value
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t write_number(void *dst, vuint32_t vedam, vint64_t value, vint64_t min_v,
                               vint64_t max_v)
{
    if (value < min_v || value > max_v) {
        return V_STATUS_INVALID_PARAMETER;
    }
    switch (vedam) {
    case VPARAM_BOOL:
        *(vbool_t *)dst = (vbool_t)value;
        break;
    case VPARAM_U16:
        *(vuint16_t *)dst = (vuint16_t)value;
        break;
    case VPARAM_U32:
        *(vuint32_t *)dst = (vuint32_t)value;
        break;
    case VPARAM_U64:
        *(vuint64_t *)dst = (vuint64_t)value;
        break;
    case VPARAM_I32:
        *(vint32_t *)dst = (vint32_t)value;
        break;
    case VPARAM_I64:
        *(vint64_t *)dst = value;
        break;
    default:
        return V_STATUS_INVALID_PARAMETER;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Copy @p text into a char array of @p max_len bytes, including NUL.
 *
 * @param[out] dst     Destination array
 * @param[in]  max_len Size of @p dst
 * @param[in]  text    Bytes to copy
 * @param[in]  len     Length of @p text
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER when it does not fit.
 */
static v_status_t write_text(void *dst, vuint32_t max_len, const char *text, vuint64_t len)
{
    if (text == NULL || max_len == 0 || len >= max_len) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (len > 0) {
        vplatform_memcpy(dst, text, len);
    }
    ((char *)dst)[len] = '\0';
    return V_STATUS_SUCCESS;
}

/**
 * @brief Write the descriptor default of @p field at @p dst.
 *
 * @param[in]  field Descriptor row
 * @param[out] dst   Destination for that row
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t write_default(const vparam_descriptor_t *field, void *dst)
{
    const char *text;

    if (field->vedam == VPARAM_TEXT && field->values == NULL) {
        text = field->text_default != NULL ? field->text_default : "";
        return write_text(dst, field->max_len, text, strlen(text));
    }
    return write_number(dst, field->vedam, field->number_default, field->min, field->max);
}

/**
 * @brief Apply defaults for @p count fields at @p base.
 *
 * @param[in]  field First field, or NULL when @p count is 0
 * @param[in]  count Number of fields
 * @param[out] base  Parent object
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t apply_fields(const vparam_descriptor_t *field, vuint32_t count, void *base)
{
    vuint32_t i;
    v_status_t st;

    if (count == 0 || field == NULL) {
        return V_STATUS_SUCCESS;
    }
    for (i = 0; i < count; i++) {
        void *dst = (char *)base + field[i].offset;

        if (field[i].kind == VPARAM_KIND_SCALAR) {
            st = write_default(&field[i], dst);
            if (st != V_STATUS_SUCCESS) {
                return st;
            }
        } else if (field[i].kind == VPARAM_KIND_OBJECT) {
            st = apply_fields(field[i].child, field[i].child_count, dst);
            if (st != V_STATUS_SUCCESS) {
                return st;
            }
        } else if (field[i].kind == VPARAM_KIND_ARRAY && field[i].has_count != 0) {
            *(vuint32_t *)((char *)base + field[i].count_offset) = 0;
        }
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Clear @p out and store the defaults under @p root.
 *
 * @param[in]  root Root object descriptor.
 * @param[out] out  Object of root->object_size bytes.
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t apply_root(const vparam_descriptor_t *root, void *out)
{
    vplatform_memset(out, 0, root->object_size);
    return apply_fields(root->child, root->child_count, out);
}

#if !VEDAM_NODE_PROFILE_E

/* Digits of one integer scalar, including the sign and the terminator. */
enum { NUM_MAX = 64 };

/**
 * @brief Find @p key among @p count sibling fields.
 *
 * @param[in] field   First sibling
 * @param[in] count   Number of siblings
 * @param[in] key     Key bytes
 * @param[in] key_len Length of @p key
 * @return The matching field, or NULL.
 */
static const vparam_descriptor_t *find_child(const vparam_descriptor_t *field, vuint32_t count,
                                             const char *key, vuint64_t key_len)
{
    vuint32_t i;

    if (key == NULL) {
        return NULL;
    }
    for (i = 0; i < count; i++) {
        vuint64_t n = strlen(field[i].name);

        if (n == key_len && memcmp(field[i].name, key, n) == 0) {
            return &field[i];
        }
    }
    return NULL;
}

/**
 * @brief Parse a decimal integer.
 *
 * @param[in]  text Digits, optional leading minus
 * @param[out] out  Parsed value
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t parse_i64(const char *text, vint64_t *out)
{
    char *end = NULL;
    long long value;

    errno = 0;
    if (text[0] == '\0') {
        return V_STATUS_INVALID_PARAMETER;
    }
    value = strtoll(text, &end, 10);
    if (end == text || *end != '\0' || errno == ERANGE) {
        return V_STATUS_INVALID_PARAMETER;
    }
    *out = (vint64_t)value;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Parse the words true and false.
 *
 * @param[in]  text Scalar text
 * @param[out] out  1 or 0
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t parse_bool(const char *text, vint64_t *out)
{
    if (strcmp(text, "true") == 0) {
        *out = 1;
        return V_STATUS_SUCCESS;
    }
    if (strcmp(text, "false") == 0) {
        *out = 0;
        return V_STATUS_SUCCESS;
    }
    return V_STATUS_INVALID_PARAMETER;
}

/**
 * @brief Map @p text onto an index in @p field->values.
 *
 * @param[in]  field Descriptor row
 * @param[in]  text  Scalar text
 * @param[out] out   Index
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t parse_values(const vparam_descriptor_t *field, const char *text, vint64_t *out)
{
    vuint32_t i;

    if (field->values == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    for (i = 0; field->values[i] != NULL; i++) {
        if (strcmp(field->values[i], text) == 0) {
            *out = (vint64_t)i;
            return V_STATUS_SUCCESS;
        }
    }
    return V_STATUS_INVALID_PARAMETER;
}

/**
 * @brief Store one scalar into @p dst.
 *
 * @param[in]  field Descriptor row
 * @param[out] dst   Destination
 * @param[in]  text  Scalar bytes
 * @param[in]  len   Length of @p text
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t store_scalar(const vparam_descriptor_t *field, void *dst, const char *text,
                               vuint64_t len)
{
    char tmp[NUM_MAX];
    vint64_t value = 0;
    v_status_t st;

    if (text == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (field->vedam == VPARAM_TEXT && field->values == NULL) {
        return write_text(dst, field->max_len, text, len);
    }
    if (len >= sizeof(tmp)) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (len > 0) {
        vplatform_memcpy(tmp, text, len);
    }
    tmp[len] = '\0';
    if (field->values != NULL) {
        st = parse_values(field, tmp, &value);
    } else if (field->vedam == VPARAM_BOOL) {
        st = parse_bool(tmp, &value);
    } else {
        st = parse_i64(tmp, &value);
    }
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    return write_number(dst, field->vedam, value, field->min, field->max);
}

static v_status_t apply_entries(const vparam_descriptor_t *fields, vuint32_t count,
                                const vparam_yaml_node_t *map, void *base);

/**
 * @brief Write one sequence into the array described by @p field.
 *
 * @param[in]     field Array descriptor.
 * @param[in]     node  Sequence node.
 * @param[in,out] base  Parent object.
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t apply_seq(const vparam_descriptor_t *field, const vparam_yaml_node_t *node,
                            void *base)
{
    vuint32_t count = 0;
    vuint32_t i;
    v_status_t st;

    if (node->kind != VPARAM_YAML_NODE_SEQ || field->elem_size == 0 || field->max_count == 0) {
        return V_STATUS_INVALID_PARAMETER;
    }
    for (i = 0; i < node->child_count; i++) {
        void *elem;

        if (count >= field->max_count ||
            field->elem_size > (vuint64_t)SIZE_MAX / (vuint64_t)(count + 1)) {
            return V_STATUS_INVALID_PARAMETER;
        }
        elem = (char *)base + field->offset + (vuint64_t)count * field->elem_size;
        st = apply_fields(field->child, field->child_count, elem);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
        st = apply_entries(field->child, field->child_count, &node->child[i], elem);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
        count++;
    }
    if (field->has_count != 0) {
        *(vuint32_t *)((char *)base + field->count_offset) = count;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Write @p node into the field at @p base.
 *
 * @param[in]     field Descriptor row.
 * @param[in]     node  Value from the document.
 * @param[in,out] base  Parent object.
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t apply_value(const vparam_descriptor_t *field, const vparam_yaml_node_t *node,
                              void *base)
{
    void *dst = (char *)base + field->offset;

    if (field->kind == VPARAM_KIND_SCALAR) {
        if (node->kind != VPARAM_YAML_NODE_SCALAR) {
            return V_STATUS_INVALID_PARAMETER;
        }
        return store_scalar(field, dst, node->text, node->text_len);
    }
    if (field->kind == VPARAM_KIND_OBJECT) {
        return apply_entries(field->child, field->child_count, node, dst);
    }
    if (field->kind == VPARAM_KIND_ARRAY) {
        return apply_seq(field, node, base);
    }
    return V_STATUS_INVALID_PARAMETER;
}

/**
 * @brief Write the entries of @p map through @p fields.
 *
 * A key @p fields does not name is skipped.
 *
 * @param[in]     fields Child rows.
 * @param[in]     count  Number of child rows.
 * @param[in]     map    Mapping node.
 * @param[in,out] base   Object being filled.
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t apply_entries(const vparam_descriptor_t *fields, vuint32_t count,
                                const vparam_yaml_node_t *map, void *base)
{
    vuint32_t i;
    v_status_t st;

    if (map->kind != VPARAM_YAML_NODE_MAP) {
        return V_STATUS_INVALID_PARAMETER;
    }
    for (i = 0; i < map->child_count; i++) {
        const vparam_yaml_node_t *child = &map->child[i];
        const vparam_descriptor_t *field;

        field = find_child(fields, count, child->key, child->key_len);
        if (field == NULL) {
            continue;
        }
        st = apply_value(field, child, base);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Fill @p out from the file @p path using @p root.
 *
 * NULL @p path fills @p out from the defaults in @p root and returns success.
 * A non-NULL path that cannot be opened returns an error and does not apply
 * those defaults. A present value of the wrong type, or outside min and max,
 * is rejected. An anchor, a tag, or a second document is rejected.
 *
 * @param[in]  path File path, or NULL for the defaults.
 * @param[in]  root Root object descriptor. @p object_size is the size of @p out.
 * @param[out] out  Object to fill.
 * @return V_STATUS_SUCCESS, V_STATUS_NO_MEMORY, or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vparam_load_params(const char *path, const vparam_descriptor_t *root, void *out)
{
    vuint8_t *buf = NULL;
    vparam_yaml_node_t *tree = NULL;
    vuint64_t len = 0;
    v_status_t st;

    if (out == NULL || root == NULL || root->kind != VPARAM_KIND_OBJECT || root->object_size == 0) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (path == NULL) {
        return apply_root(root, out);
    }
    st = vparam_yaml_read_file(path, &buf, &len);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    st = vparam_yaml_parse_document(buf, len, &tree);
    vplatform_free(buf);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    st = apply_root(root, out);
    if (st == V_STATUS_SUCCESS) {
        st = apply_entries(root->child, root->child_count, tree, out);
    }
    vparam_yaml_tree_free(tree);
    return st;
}

#else /* VEDAM_NODE_PROFILE_E */

/**
 * @brief Fill @p out from defaults. A path is rejected in this build.
 *
 * @param[in]  path File path, or NULL.
 * @param[in]  root Root object descriptor.
 * @param[out] out  Object to fill.
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vparam_load_params(const char *path, const vparam_descriptor_t *root, void *out)
{
    if (out == NULL || root == NULL || root->kind != VPARAM_KIND_OBJECT || root->object_size == 0 ||
        path != NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    return apply_root(root, out);
}

#endif /* !VEDAM_NODE_PROFILE_E */
