/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "lock/lock.h"

#include "core/node.h"
#include "platform/platform.h"
#include "util/log.h"
#include "wwlock.h"
#include "wwlock_futex.h"

struct vlock_group {
    wwlock_class_t *klass;
};

struct vlock {
    wwlock_t *inner;
};

/**
 * @brief Map a Wait-Die result to a Vedam status code.
 * @param[in] rc Argument rc
 * @return Result of map_fail.
 */
static v_status_t map_fail(int rc)
{
    if (rc == WWLOCK_NOMEM) {
        return V_STATUS_NO_MEMORY;
    }
    return V_STATUS_INVALID_PARAMETER;
}

/**
 * @brief Open the process-wide Wait-Die lock group.
 * @param[in] group Argument group
 * @return Result of vlock_group_open.
 */
v_status_t vlock_group_open(vlock_group_t **group)
{
    vlock_group_t *created;
    wwlock_park_t park;
    wwlock_class_t *klass;
    int rc;

    if (group == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    rc = wwlock_futex_fill(&park);
    if (rc != WWLOCK_OK) {
        return V_STATUS_INVALID_PARAMETER;
    }
    rc = wwlock_class_init(&klass, &park);
    if (rc != WWLOCK_OK) {
        return map_fail(rc);
    }
    created = vplatform_calloc(1, sizeof(*created));
    if (created == NULL) {
        wwlock_class_deinit(klass);
        return V_STATUS_NO_MEMORY;
    }
    created->klass = klass;
    *group = created;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Close the process-wide Wait-Die lock group.
 * @param[in] group Argument group
 */
void vlock_group_close(vlock_group_t *group)
{
    int rc;

    if (group == NULL) {
        return;
    }
    rc = wwlock_class_deinit(group->klass);
    if (rc != WWLOCK_OK) {
        vlog_error("lock group still in use");
        return;
    }
    vplatform_free(group);
}

/**
 * @brief Create one Wait-Die lock object.
 * @param[in] lock Argument lock
 * @param[in] group Argument group
 * @return Result of vlock_create.
 */
v_status_t vlock_create(vlock_t **lock, vlock_group_t *group)
{
    vlock_t *created;
    wwlock_t *inner;
    int rc;

    if (lock == NULL || group == NULL || group->klass == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    rc = wwlock_init(&inner, group->klass);
    if (rc != WWLOCK_OK) {
        return map_fail(rc);
    }
    created = vplatform_calloc(1, sizeof(*created));
    if (created == NULL) {
        wwlock_deinit(inner);
        return V_STATUS_NO_MEMORY;
    }
    created->inner = inner;
    *lock = created;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Destroy one Wait-Die lock object.
 * @param[in] lock Argument lock
 * @return Result of vlock_destroy.
 */
v_status_t vlock_destroy(vlock_t *lock)
{
    int rc;

    if (lock == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    rc = wwlock_deinit(lock->inner);
    if (rc == WWLOCK_BUSY) {
        return V_STATUS_OBJECT_IN_USE;
    }
    if (rc != WWLOCK_OK) {
        return V_STATUS_INVALID_PARAMETER;
    }
    vplatform_free(lock);
    return V_STATUS_SUCCESS;
}

/**
 * @brief Acquire @p lock for the current attempt.
 * @param[in] lock Argument lock
 * @param[in] exclusive Argument exclusive
 * @return Result of vlock_acquire.
 */
int vlock_acquire(vlock_t *lock, int exclusive)
{
    int rc;

    if (lock == NULL || lock->inner == NULL) {
        return (int)V_STATUS_INVALID_PARAMETER;
    }

    rc = exclusive ? wwlock_wrlock(lock->inner) : wwlock_rdlock(lock->inner);
    if (rc == WWLOCK_OK) {
        return VLOCK_HELD;
    }
    if (rc == WWLOCK_ALREADY) {
        return VLOCK_JOINED;
    }
    if (rc == WWLOCK_DIE) {
        return VLOCK_RETRY;
    }
    return (int)map_fail(rc);
}

/**
 * @brief Release @p lock for the current attempt.
 * @param[in] lock Argument lock
 * @return Result of vlock_release.
 */
v_status_t vlock_release(vlock_t *lock)
{
    int rc;

    if (lock == NULL) {
        return V_STATUS_SUCCESS;
    }
    if (lock->inner == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    rc = wwlock_unlock(lock->inner);
    if (rc != WWLOCK_OK) {
        return V_STATUS_INVALID_PARAMETER;
    }
    return V_STATUS_SUCCESS;
}
