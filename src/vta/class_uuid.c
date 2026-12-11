/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "vti/class_uuid.h"

#include "core/node.h"
#include "ds/hash.h"
#include "vii/class.h"

#include <string.h>

/**
 * @brief Copy one hit into the caller's outputs.
 *
 * @param[in]  hit       Map hit
 * @param[out] out_class Class id
 * @param[out] out_major Major
 * @param[out] out_minor Minor
 */
static void copy_hit(const struct vii_name_hit *hit, v_class_id_t *out_class, vuint32_t *out_major,
                     vuint32_t *out_minor)
{
    *out_class = hit->class_id;
    *out_major = hit->major;
    *out_minor = hit->minor;
}

/**
 * @brief Report that the UUID map is already open.
 *
 * vedam_init fills the map when it registers classes.
 *
 * @return V_STATUS_SUCCESS or V_STATUS_UNINITIALIZED.
 */
v_status_t vti_class_uuid_map_init(void)
{
    vedam_t *node = vedam_node();

    if (node == NULL || node->uuid_map == NULL) {
        return V_STATUS_UNINITIALIZED;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Free the maps and hit records built at init.
 */
void vti_class_uuid_map_fini(void)
{
    vii_maps_close(vedam_node());
}

/**
 * @brief Report that the service map is already open.
 *
 * @return V_STATUS_SUCCESS or V_STATUS_UNINITIALIZED.
 */
v_status_t vti_service_map_init(void)
{
    vedam_t *node = vedam_node();

    if (node == NULL || node->service_map == NULL) {
        return V_STATUS_UNINITIALIZED;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Free the service hash and its hit records, and the UUID map with them.
 */
void vti_service_map_fini(void)
{
    vii_maps_close(vedam_node());
}

/**
 * @brief Map a 16-byte vertical UUID to class index, major, and minor.
 *
 * @param[in]  uuid      Sixteen UUID bytes
 * @param[out] out_class Class index on success
 * @param[out] out_major Vertical major on success
 * @param[out] out_minor Vertical minor on success
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_UNINITIALIZED,
 *         or V_STATUS_NOT_IMPLEMENTED.
 */
v_status_t vti_class_from_uuid(const uint8_t *uuid, v_class_id_t *out_class, vuint32_t *out_major,
                               vuint32_t *out_minor)
{
    vedam_t *node;
    void *value = NULL;
    v_status_t st;

    if (uuid == NULL || out_class == NULL || out_major == NULL || out_minor == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    node = vedam_node();
    if (node == NULL || node->uuid_map == NULL) {
        return V_STATUS_UNINITIALIZED;
    }
    st = vds_hash_get(node->uuid_map, uuid, VTI_CLASS_UUID_LEN, &value);
    if (st != V_STATUS_SUCCESS) {
        return V_STATUS_NOT_IMPLEMENTED;
    }
    copy_hit(value, out_class, out_major, out_minor);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Map a gRPC service name to class index, major, and minor.
 *
 * @param[in]  service   NUL-terminated service name
 * @param[out] out_class Class index on success
 * @param[out] out_major Vertical major on success
 * @param[out] out_minor Vertical minor on success
 * @return V_STATUS_SUCCESS, V_STATUS_INVALID_PARAMETER, V_STATUS_UNINITIALIZED,
 *         or V_STATUS_NOT_IMPLEMENTED.
 */
v_status_t vti_service_lookup(const char *service, v_class_id_t *out_class, vuint32_t *out_major,
                              vuint32_t *out_minor)
{
    vedam_t *node;
    void *value = NULL;
    v_status_t st;
    size_t len;

    if (service == NULL || out_class == NULL || out_major == NULL || out_minor == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    node = vedam_node();
    if (node == NULL || node->service_map == NULL) {
        return V_STATUS_UNINITIALIZED;
    }
    len = strlen(service);
    st = vds_hash_get(node->service_map, service, (vuint32_t)len, &value);
    if (st != V_STATUS_SUCCESS) {
        return V_STATUS_NOT_IMPLEMENTED;
    }
    copy_hit(value, out_class, out_major, out_minor);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Return the gRPC service name for @p class_id at @p major, or NULL when unknown.
 *
 * @param[in] class_id Local class index
 * @param[in] major    Vertical major
 * @return Static NUL-terminated service name, or NULL.
 */
const char *vti_service_name(v_class_id_t class_id, vuint32_t major)
{
    struct vii_class *cls;
    const struct vii_contract *contract;
    vuint32_t i;

    cls = vii_class_get(vedam_node(), class_id);
    if (cls == NULL || cls->contract == NULL) {
        return NULL;
    }
    contract = cls->contract;
    for (i = 0; i < contract->service_count; i++) {
        if (contract->services[i].major == major) {
            return contract->services[i].name;
        }
    }
    return NULL;
}

/**
 * @brief Return the latest 16-byte UUID for @p class_id, or NULL when unknown.
 *
 * @param[in] class_id Local class index
 * @return Pointer to sixteen bytes, or NULL.
 */
const uint8_t *vti_class_uuid_bytes(v_class_id_t class_id)
{
    struct vii_class *cls;

    cls = vii_class_get(vedam_node(), class_id);
    if (cls == NULL || cls->contract == NULL || cls->contract->latest == NULL) {
        return NULL;
    }
    return cls->contract->latest->uuid;
}
