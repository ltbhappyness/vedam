/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef VII_DISPATCH_H
#define VII_DISPATCH_H

#include "vii/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Enter the node for @p call under the attribute locks.
 *
 * Local vi_*, init, and a transport receive that already holds a vi_msg_t
 * call this. The call locks the named attributes, then the class verb runs.
 * A library that needs another vertical calls this again with internal
 * origin. That call joins the attempt already running on the thread. A
 * die keeps the contended lock and the outermost attempt starts again
 * with the same age. A send uses vedam_node_call after that attempt
 * releases its locks.
 *
 * @param[in,out] call Internal call (class, verb, origin, version, and vi_msg_t)
 * @return The verb status, or V_STATUS_NOT_IMPLEMENTED when the class or verb is unknown.
 */
v_status_t vii_dispatch(vii_msg_t *call);

/**
 * @brief Return non-zero while this thread is inside vii_dispatch.
 *
 * @return Non-zero when an attempt is open on this thread.
 */
int vii_in_attempt(void);

/**
 * @brief Observe one acquire while an attempt is open.
 *
 * A strong definition may override this. The weak body writes nothing.
 *
 * @param[in] result VLOCK_HELD, VLOCK_JOINED, or VLOCK_RETRY
 * @param[in] holds  Hold entries recorded after this acquire
 */
void vii_lock_seen(int result, vuint32_t holds);

/**
 * @brief Report that the attempt chained another hold block.
 *
 * A strong definition may override this. The weak body writes nothing.
 */
void vii_hold_block_grew(void);

/**
 * @brief Report that a chained hold block was freed.
 *
 * A strong definition may override this. The weak body writes nothing.
 */
void vii_hold_block_freed(void);

#ifdef __cplusplus
}
#endif

#endif /* VII_DISPATCH_H */
