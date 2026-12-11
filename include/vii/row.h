/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VII_ROW_H
#define VII_ROW_H

#ifdef __cplusplus
extern "C" {
#endif

struct vii_row;

/**
 * @brief Return the private object stored on @p row.
 *
 * @param[in] row Object row
 * @return The private object, or NULL when none is stored.
 */
void *vii_row_priv(const struct vii_row *row);

/**
 * @brief Store @p priv on @p row. Does not free the previous object.
 *
 * @param[in,out] row  Object row
 * @param[in]     priv Private object, or NULL
 */
void vii_row_set_priv(struct vii_row *row, void *priv);

#ifdef __cplusplus
}
#endif

#endif /* VII_ROW_H */
