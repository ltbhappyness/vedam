/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "platform/thread.h"

#include <stddef.h>

/**
 * @brief Refuse to start a thread.
 *
 * @param[out] thread Unused
 * @param[in]  entry  Unused
 * @param[in]  arg    Unused
 * @return -1.
 */
int vplatform_thread_create(vplatform_thread_t *thread, void *(*entry)(void *), void *arg)
{
    (void)thread;
    (void)entry;
    (void)arg;
    return -1;
}

/**
 * @brief Refuse to join a thread.
 *
 * @param[in,out] thread Unused
 * @return -1.
 */
int vplatform_thread_join(vplatform_thread_t *thread)
{
    (void)thread;
    return -1;
}

/**
 * @brief Refuse to detach a thread.
 *
 * @param[in,out] thread Unused
 * @return -1.
 */
int vplatform_thread_detach(vplatform_thread_t *thread)
{
    (void)thread;
    return -1;
}

/**
 * @brief Accept a caller-stored mutex on this single thread.
 *
 * @param[out] mutex Mutex storage. Not NULL.
 * @return 0 when @p mutex is not NULL, otherwise -1.
 */
int vplatform_mutex_init(vplatform_mutex_t *mutex)
{
    if (mutex == NULL) {
        return -1;
    }
    mutex->handle = NULL;
    return 0;
}

/**
 * @brief Take a caller-stored mutex on this single thread.
 *
 * @param[in,out] mutex Mutex from vplatform_mutex_init
 * @return 0 when @p mutex is not NULL, otherwise -1.
 */
int vplatform_mutex_lock(vplatform_mutex_t *mutex)
{
    if (mutex == NULL) {
        return -1;
    }
    return 0;
}

/**
 * @brief Release a caller-stored mutex on this single thread.
 *
 * @param[in,out] mutex Mutex held by this thread
 * @return 0 when @p mutex is not NULL, otherwise -1.
 */
int vplatform_mutex_unlock(vplatform_mutex_t *mutex)
{
    if (mutex == NULL) {
        return -1;
    }
    return 0;
}

/**
 * @brief Release a caller-stored mutex on this single thread.
 *
 * @param[in,out] mutex Mutex from vplatform_mutex_init
 * @return 0 when @p mutex is not NULL, otherwise -1.
 */
int vplatform_mutex_destroy(vplatform_mutex_t *mutex)
{
    if (mutex == NULL) {
        return -1;
    }
    mutex->handle = NULL;
    return 0;
}
