/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "lock/lock.h"

/**
 * One lock group for a build that does not wait.
 *
 * vlock_group_open returns this object. Close does not free it.
 */
static struct vlock_group {
    /* Keeps the object addressable. */
    int unused;
} nolock_group;

/**
 * @brief Return the lockless group's address.
 *
 * @param[out] group Receives the group
 * @return V_STATUS_SUCCESS or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vlock_group_open(vlock_group_t **group)
{
    if (group == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    *group = &nolock_group;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Do nothing. The lockless group is not allocated.
 *
 * @param[in] group Group from vlock_group_open
 */
void vlock_group_close(vlock_group_t *group)
{
    (void)group;
}

/**
 * @brief Report success and no lock object.
 *
 * This build has one thread. Attribute flags need no Wait-Die lock.
 *
 * @param[out] lock  Receives NULL
 * @param[in]  group Unused
 * @return V_STATUS_SUCCESS or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vlock_create(vlock_t **lock, vlock_group_t *group)
{
    (void)group;
    if (lock == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    *lock = NULL;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Do nothing. There is no lock object to free.
 *
 * @param[in] lock Unused
 * @return V_STATUS_SUCCESS.
 */
v_status_t vlock_destroy(vlock_t *lock)
{
    (void)lock;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Report the lock held. This build does not wait.
 *
 * @param[in,out] lock      Unused
 * @param[in]     exclusive Unused
 * @return VLOCK_HELD.
 */
int vlock_acquire(vlock_t *lock, int exclusive)
{
    (void)lock;
    (void)exclusive;
    return VLOCK_HELD;
}

/**
 * @brief Do nothing. This build records no hold.
 *
 * @param[in,out] lock Unused
 * @return V_STATUS_SUCCESS.
 */
v_status_t vlock_release(vlock_t *lock)
{
    (void)lock;
    return V_STATUS_SUCCESS;
}
