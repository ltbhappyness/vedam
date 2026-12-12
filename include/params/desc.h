/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef PARAMS_DESC_H
#define PARAMS_DESC_H

#include "api/vi/types.h"
#include "platform/memory.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { VPARAM_KIND_SCALAR = 1, VPARAM_KIND_OBJECT = 2, VPARAM_KIND_ARRAY = 3 };

enum {
    VPARAM_BOOL = 1,
    VPARAM_U16 = 2,
    VPARAM_U32 = 3,
    VPARAM_U64 = 4,
    VPARAM_I32 = 5,
    VPARAM_I64 = 6,
    VPARAM_TEXT = 7
};

/**
 * @brief One field in a parameter descriptor.
 *
 * @p offset is the byte offset of this field in its parent. An array stores
 * its element count at @p count_offset in that same parent when @p has_count
 * is set. @p values, when set, maps a text scalar onto @p number_default's
 * integer width. @p object_size on the root is the byte size of the object
 * passed to vparam_load_params. Other rows leave it zero.
 */
typedef struct vparam_descriptor {
    const char *name;
    vuint32_t kind;
    vuint32_t vedam;
    vuint64_t offset;
    vuint64_t count_offset;
    vbool_t has_count;
    vint64_t min;
    vint64_t max;
    vuint32_t max_len;
    vuint32_t max_count;
    vint64_t number_default;
    const char *text_default;
    const char *const *values;
    const struct vparam_descriptor *child;
    vuint32_t child_count;
    vuint64_t elem_size;
    vuint64_t object_size;
} vparam_descriptor_t;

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
v_status_t vparam_load_params(const char *path, const vparam_descriptor_t *root, void *out);

#ifdef __cplusplus
}
#endif

#endif /* PARAMS_DESC_H */
