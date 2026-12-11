/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "vii/dispatch.h"

#include "core/node.h"
#include "lock/lock.h"
#include "platform/memory.h"
#include "row.h"

/**
 * Entries in the block stored on the outermost vii_dispatch stack.
 * Not a limit: a full block chains another.
 */
enum { VII_HOLD_BLOCK = 16 };

/**
 * One lock this attempt holds, and the row reference that entry owns.
 */
struct vii_hold {
    /* NULL when this build has no Wait-Die locks. */
    vlock_t *lock;
    /* Non-NULL when this entry owns one reference on that row. */
    struct vii_row *owned;
};

/**
 * One block of hold entries. The first block lives on the outermost dispatch stack.
 */
struct vii_hold_block {
    struct vii_hold entry[VII_HOLD_BLOCK];
    vuint32_t count;
    struct vii_hold_block *next;
};

/**
 * Locks held by the attempt running on this thread.
 * Filled by the outermost vii_dispatch and empty again before that call returns.
 * The first block is on that call's stack. Extra blocks are freed with it.
 */
struct vii_attempt {
    struct vii_hold_block first;
    /* Block that receives the next entry. */
    struct vii_hold_block *last;
    vuint32_t count;
};

/**
 * The attempt record of the outermost vii_dispatch on this thread.
 * Set for that call and NULL again before it returns.
 */
static _Thread_local struct vii_attempt *tls_attempt;

/**
 * One dispatch frame's row reference. At most one entry owns it.
 */
struct frame {
    struct vii_row *row;
    int handed;
};

/**
 * @brief Reject a dispatch that has no node or no message.
 *
 * @param[in] call Internal call
 * @return V_STATUS_SUCCESS, V_STATUS_UNINITIALIZED, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t check_dispatch(vii_msg_t *call)
{
    if (vedam_node() == NULL) {
        return V_STATUS_UNINITIALIZED;
    }
    if (call == NULL || call->msg == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Reject a key the class does not accept.
 *
 * @param[in] cls     Class
 * @param[in] key     Object key
 * @param[in] key_len Key length
 * @return V_STATUS_SUCCESS or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t check_key(const struct vii_class *cls, const void *key, vuint32_t key_len)
{
    if (cls->contract->singleton && key_len != 0) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (!cls->contract->singleton && key_len == 0) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (key_len > 0 && key == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Return non-zero when @p st asks the outermost attempt to start again.
 *
 * @param[in] st Status
 * @return Non-zero for VLOCK_RESTART.
 */
static int is_restart(v_status_t st)
{
    return st == (v_status_t)VLOCK_RESTART;
}

/**
 * @brief Point @p attempt at its stack block.
 *
 * @param[out] attempt Attempt record
 */
static void attempt_init(struct vii_attempt *attempt)
{
    vplatform_memset(attempt, 0, sizeof(*attempt));
    attempt->last = &attempt->first;
}

/**
 * @brief Free every hold block except the one on the stack.
 *
 * @param[in,out] attempt Attempt record
 */
static void attempt_free_blocks(struct vii_attempt *attempt)
{
    struct vii_hold_block *block;

    block = attempt->first.next;
    attempt->first.next = NULL;
    attempt->last = &attempt->first;
    while (block != NULL) {
        struct vii_hold_block *next = block->next;

        vplatform_free(block);
        vii_hold_block_freed();
        block = next;
    }
}

/**
 * @brief Return the number of hold entries in the attempt.
 *
 * @return The stored count. The chain is not walked.
 */
static vuint32_t hold_total(void)
{
    return tls_attempt->count;
}

/**
 * @brief Append one hold. Allocates the next block when the last one is full.
 *
 * @param[in] lock  Lock, or NULL when this build has no Wait-Die locks
 * @param[in] owned Row reference this entry owns, or NULL
 * @return V_STATUS_SUCCESS or V_STATUS_NO_MEMORY.
 */
static v_status_t hold_push(vlock_t *lock, struct vii_row *owned)
{
    struct vii_hold_block *block;
    struct vii_hold *slot;

    block = tls_attempt->last;
    if (block->count == VII_HOLD_BLOCK) {
        struct vii_hold_block *extra;

        extra = vplatform_calloc(1, sizeof(*extra));
        if (extra == NULL) {
            return V_STATUS_NO_MEMORY;
        }
        block->next = extra;
        tls_attempt->last = extra;
        block = extra;
        vii_hold_block_grew();
    }
    slot = &block->entry[block->count];
    slot->lock = lock;
    slot->owned = owned;
    block->count++;
    tls_attempt->count++;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Clear @p row's attempt when it names the attempt on this thread.
 *
 * @param[in,out] row Object row
 */
static void clear_attempt(struct vii_row *row)
{
    if (row != NULL && row->attempt == tls_attempt) {
        row->attempt = NULL;
    }
}

/**
 * @brief Drop one owned reference after clearing the attempt it recorded.
 *
 * @param[in] owned Row reference, or NULL
 */
static void drop_owned(struct vii_row *owned)
{
    if (owned == NULL) {
        return;
    }
    clear_attempt(owned);
    vii_row_release(owned);
}

/**
 * @brief Return the last hold entry.
 *
 * @return The entry. The attempt holds at least one.
 */
static struct vii_hold *hold_last(void)
{
    struct vii_hold_block *block = tls_attempt->last;

    return &block->entry[block->count - 1u];
}

/**
 * @brief Drop the last hold entry.
 *
 * @param[out] out Receives the entry
 */
static void hold_pop(struct vii_hold *out)
{
    struct vii_hold_block *block = tls_attempt->last;

    block->count--;
    tls_attempt->count--;
    *out = block->entry[block->count];
    block->entry[block->count].lock = NULL;
    block->entry[block->count].owned = NULL;
    if (block->count == 0 && block != &tls_attempt->first) {
        struct vii_hold_block *prev = &tls_attempt->first;

        while (prev->next != block) {
            prev = prev->next;
        }
        prev->next = NULL;
        tls_attempt->last = prev;
        vplatform_free(block);
        vii_hold_block_freed();
    }
}

/**
 * @brief Drop every owned reference and forget the hold list, without unlocking.
 *
 * A die already released the earlier locks, and the new entry could not be recorded.
 */
static void holds_drop_refs(void)
{
    while (hold_total() > 0) {
        struct vii_hold slot;

        hold_pop(&slot);
        drop_owned(slot.owned);
    }
}

/**
 * @brief Unlock and drop every hold pushed after @p mark.
 *
 * @param[in] mark Hold count to keep
 */
static void holds_unwind(vuint32_t mark)
{
    while (hold_total() > mark) {
        struct vii_hold slot;

        hold_pop(&slot);
        clear_attempt(slot.owned);
        (void)vlock_release(slot.lock);
        if (slot.owned != NULL) {
            vii_row_release(slot.owned);
        }
    }
}

/**
 * @brief Drop every owned reference except the lock a die handed back.
 *
 * That lock stays held. The earlier locks of this attempt were already released.
 */
static void holds_forget_except_last(void)
{
    struct vii_hold saved;
    struct vii_hold_block *block;
    vuint32_t total;
    vuint32_t seen = 0;

    total = hold_total();
    if (total == 0) {
        return;
    }
    saved = *hold_last();
    for (block = &tls_attempt->first; block != NULL; block = block->next) {
        vuint32_t i;

        for (i = 0; i < block->count; i++) {
            seen++;
            if (seen == total) {
                break;
            }
            if (block->entry[i].owned != NULL) {
                drop_owned(block->entry[i].owned);
                block->entry[i].owned = NULL;
            }
        }
    }
    attempt_free_blocks(tls_attempt);
    tls_attempt->first.count = 1;
    tls_attempt->first.entry[0] = saved;
    tls_attempt->last = &tls_attempt->first;
    tls_attempt->count = 1;
}

/**
 * @brief Unlock every hold from last to first, then drop the reference it owns.
 */
static void holds_release(void)
{
    while (hold_total() > 0) {
        struct vii_hold slot;

        hold_pop(&slot);
        clear_attempt(slot.owned);
        (void)vlock_release(slot.lock);
        if (slot.owned != NULL) {
            vii_row_release(slot.owned);
        }
    }
}

/**
 * @brief Drop a row reference this frame still owns.
 *
 * @param[in,out] frame Frame
 * @param[in]     st    Status to return
 * @return @p st.
 */
static v_status_t finish_frame(struct frame *frame, v_status_t st)
{
    if (!frame->handed && frame->row != NULL) {
        clear_attempt(frame->row);
        vii_row_release(frame->row);
        frame->row = NULL;
    }
    return st;
}

/**
 * @brief Record @p rc and hand the frame's reference to the first new hold.
 *
 * @param[in,out] frame Frame
 * @param[in]     lock  Lock that was acquired
 * @param[in]     rc    vlock_acquire result
 * @return V_STATUS_SUCCESS, VLOCK_RESTART, or a failure status.
 */
static v_status_t note_acquire(struct frame *frame, vlock_t *lock, int rc)
{
    struct vii_row *owned = NULL;
    v_status_t st;

    if (rc == VLOCK_JOINED) {
        vii_lock_seen(rc, hold_total());
        return V_STATUS_SUCCESS;
    }
    if (rc == VLOCK_HELD) {
        if (!frame->handed) {
            owned = frame->row;
            frame->handed = 1;
        }
        st = hold_push(lock, owned);
        if (st != V_STATUS_SUCCESS) {
            (void)vlock_release(lock);
            frame->handed = owned == NULL && frame->handed;
            if (owned != NULL) {
                frame->handed = 0;
            }
            return st;
        }
        vii_lock_seen(rc, hold_total());
        return V_STATUS_SUCCESS;
    }
    if (rc == VLOCK_RETRY) {
        /*
         * The earlier holds of this attempt were released, and this lock is
         * held. An entry that already owns the reference is about to be
         * forgotten, so the restarted entry takes its own reference.
         */
        if (frame->handed) {
            vii_row_hold(frame->row);
        }
        st = hold_push(lock, frame->row);
        if (st != V_STATUS_SUCCESS) {
            (void)vlock_release(lock);
            if (frame->handed) {
                vii_row_release(frame->row);
            }
            holds_drop_refs();
            return st;
        }
        frame->handed = 1;
        vii_lock_seen(rc, hold_total());
        return (v_status_t)VLOCK_RESTART;
    }
    return (v_status_t)rc;
}

/**
 * @brief Acquire the lock at @p slot.
 *
 * @param[in,out] frame     Frame
 * @param[in]     slot      Attribute slot
 * @param[in]     exclusive Non-zero for a writer
 * @return V_STATUS_SUCCESS, VLOCK_RESTART, or a failure status.
 */
static v_status_t lock_slot(struct frame *frame, vuint32_t slot, int exclusive)
{
    vlock_t *lock;

    lock = vii_row_lock_at(frame->row, slot);
    return note_acquire(frame, lock, vlock_acquire(lock, exclusive));
}

/**
 * @brief Own @p frame's reference when the class has no attribute locks.
 *
 * @param[in,out] frame Frame
 * @return V_STATUS_SUCCESS or V_STATUS_NO_MEMORY.
 */
static v_status_t hold_row_without_lock(struct frame *frame)
{
    v_status_t st;

    st = hold_push(NULL, frame->row);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    frame->handed = 1;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Acquire every attribute lock, in contract order.
 *
 * @param[in,out] frame     Frame
 * @param[in]     cls       Class
 * @param[in]     exclusive Non-zero for a writer
 * @return V_STATUS_SUCCESS, VLOCK_RESTART, or a failure status.
 */
static v_status_t lock_all(struct frame *frame, const struct vii_class *cls, int exclusive)
{
    vuint32_t slot;
    v_status_t st;

    for (slot = 0; slot < cls->contract->attr_count; slot++) {
        st = lock_slot(frame, slot, exclusive);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Take every attribute lock exclusive, or one NULL hold when there are none.
 *
 * @param[in,out] frame Frame
 * @param[in]     cls   Class
 * @return V_STATUS_SUCCESS, VLOCK_RESTART, or a failure status.
 */
static v_status_t lock_every(struct frame *frame, const struct vii_class *cls)
{
    v_status_t st;

    st = lock_all(frame, cls, 1);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    if (cls->contract->attr_count == 0) {
        return hold_row_without_lock(frame);
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Acquire the caller's attributes in list order. Unknown ids are skipped.
 *
 * @param[in,out] frame     Frame
 * @param[in]     cls       Class
 * @param[in]     msg       Call message
 * @param[in]     exclusive Non-zero for a writer
 * @return V_STATUS_SUCCESS, VLOCK_RESTART, or a failure status.
 */
static v_status_t lock_named(struct frame *frame, const struct vii_class *cls, const vi_msg_t *msg,
                             int exclusive)
{
    vuint32_t i;

    if (msg->attr_count != 0 && msg->attr_list == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    for (i = 0; i < msg->attr_count; i++) {
        vuint32_t slot;
        v_status_t st;

        if (vii_row_slot(cls, msg->attr_list[i].id, &slot) != V_STATUS_SUCCESS) {
            continue;
        }
        st = lock_slot(frame, slot, exclusive);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Prepare a frame that holds @p row.
 *
 * @param[out] frame Frame
 * @param[in]  row   Object row
 */
static void frame_init(struct frame *frame, struct vii_row *row)
{
    vplatform_memset(frame, 0, sizeof(*frame));
    frame->row = row;
}

/**
 * @brief Return non-zero when this attempt is inside its own unlive row.
 *
 * @param[in] row Object row
 * @return Non-zero when @p row's attempt is this thread's and live is 0.
 */
static int own_unlive(const struct vii_row *row)
{
    return row->attempt == tls_attempt && !vii_row_is_live(row);
}

/**
 * @brief Drop locks and the reference taken for a row this frame is abandoning.
 *
 * @param[in,out] frame Frame
 * @param[in]     mark  Hold count from before those locks
 */
static void drop_frame_locks(struct frame *frame, vuint32_t mark)
{
    holds_unwind(mark);
    if (!frame->handed && frame->row != NULL) {
        clear_attempt(frame->row);
        vii_row_release(frame->row);
    }
    frame->handed = 0;
    frame->row = NULL;
}

/**
 * @brief Run the create body and publish live, or remove the row.
 *
 * VLOCK_RESTART leaves the row indexed. The retry removes it and creates once more.
 *
 * @param[in,out] cls  Class
 * @param[in,out] call Internal call
 * @param[in]     row  Inserted row
 * @return The create status, or VLOCK_RESTART.
 */
static v_status_t publish_create(struct vii_class *cls, vii_msg_t *call, struct vii_row *row)
{
    vi_msg_t *msg = call->msg;
    v_status_t st;

    st = vii_verb(cls, call, row);
    if (st == V_STATUS_SUCCESS) {
        vii_row_set_live(row, 1);
    } else if (!is_restart(st)) {
        vii_row_remove(cls, msg->key, msg->key_len, row);
    }
    clear_attempt(row);
    return st;
}

/**
 * @brief Lock the row already stored under this key and decide what create should do.
 *
 * @param[in,out] cls      Class
 * @param[in,out] call     Internal call
 * @param[in]     existing Indexed row, with one reference for this frame
 * @param[in,out] misses   How many times this create has seen live == 0
 * @param[out]    again    Set when create should start from a new row
 * @return The status to return, or V_STATUS_SUCCESS when @p again is set.
 */
static v_status_t take_existing(struct vii_class *cls, vii_msg_t *call, struct vii_row *existing,
                                int *misses, int *again)
{
    struct frame frame;
    vi_msg_t *msg = call->msg;
    vuint32_t mark;
    v_status_t st;

    *again = 0;
    frame_init(&frame, existing);
    if (existing->attempt == tls_attempt) {
        if (own_unlive(existing)) {
            return finish_frame(&frame, V_STATUS_FAILED_PRECONDITION);
        }
        return finish_frame(&frame, V_STATUS_ITEM_ALREADY_EXISTS);
    }
    mark = hold_total();
    if (cls->contract->attr_count == 0) {
        if (vii_row_is_live(existing)) {
            return finish_frame(&frame, V_STATUS_ITEM_ALREADY_EXISTS);
        }
    } else {
        st = lock_slot(&frame, 0, 0);
        if (st != V_STATUS_SUCCESS) {
            return finish_frame(&frame, st);
        }
        /* A joined lock is the one a die handed back. It is not a failure. */
        if (vii_row_is_live(existing)) {
            return finish_frame(&frame, V_STATUS_ITEM_ALREADY_EXISTS);
        }
    }
    /*
     * live == 0 and this attempt is not the one on the row. The create that
     * published it failed, or a restarted create left it indexed. Remove it
     * and try once more.
     */
    vii_row_remove(cls, msg->key, msg->key_len, existing);
    drop_frame_locks(&frame, mark);
    if (*misses >= 1) {
        return V_STATUS_TRY_AGAIN;
    }
    *misses = 1;
    *again = 1;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Allocate a row, lock it, insert it, and run create.
 *
 * @param[in,out] cls  Class
 * @param[in,out] call Internal call
 * @return The create status, or VLOCK_RESTART.
 */
static v_status_t run_create(struct vii_class *cls, vii_msg_t *call)
{
    vi_msg_t *msg = call->msg;
    int misses = 0;

    for (;;) {
        struct vii_row *row = NULL;
        struct vii_row *existing = NULL;
        struct frame frame;
        vuint32_t mark;
        int again = 0;
        v_status_t st;

        st = vii_row_new(cls, &row);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
        frame_init(&frame, row);
        mark = hold_total();
        st = lock_every(&frame, cls);
        if (st != V_STATUS_SUCCESS) {
            return finish_frame(&frame, st);
        }
        row->attempt = tls_attempt;
        st = vii_row_insert(cls, msg->key, msg->key_len, row, &existing);
        if (st == V_STATUS_SUCCESS) {
            return publish_create(cls, call, row);
        }
        clear_attempt(row);
        drop_frame_locks(&frame, mark);
        if (st != V_STATUS_ITEM_ALREADY_EXISTS) {
            return st;
        }
        st = take_existing(cls, call, existing, &misses, &again);
        if (again) {
            continue;
        }
        return st;
    }
}

/**
 * @brief Lock every attribute exclusive and run delete.
 *
 * @param[in,out] cls  Class
 * @param[in,out] call Internal call
 * @return The delete status, or VLOCK_RESTART.
 */
static v_status_t run_delete(struct vii_class *cls, vii_msg_t *call)
{
    vi_msg_t *msg = call->msg;
    struct vii_row *row = NULL;
    struct frame frame;
    v_status_t st;

    st = vii_row_find(cls, msg->key, msg->key_len, &row);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    frame_init(&frame, row);
    if (own_unlive(row)) {
        return finish_frame(&frame, V_STATUS_FAILED_PRECONDITION);
    }
    st = lock_every(&frame, cls);
    if (st != V_STATUS_SUCCESS) {
        return finish_frame(&frame, st);
    }
    if (!vii_row_is_live(row)) {
        return finish_frame(&frame, V_STATUS_ITEM_NOT_FOUND);
    }
    row->attempt = tls_attempt;
    st = vii_verb(cls, call, row);
    if (st != V_STATUS_SUCCESS) {
        clear_attempt(row);
        return finish_frame(&frame, st);
    }
    vii_row_set_live(row, 0);
    vii_row_remove(cls, msg->key, msg->key_len, row);
    clear_attempt(row);
    return finish_frame(&frame, V_STATUS_SUCCESS);
}

/**
 * @brief Return non-zero when @p verb takes exclusive locks.
 *
 * @param[in] verb Verb
 * @return Non-zero for set, subscribe, and unsubscribe.
 */
static int verb_is_exclusive(v_verb_t verb)
{
    return verb == V_VERB_SET || verb == V_VERB_SUBSCRIBE || verb == V_VERB_UNSUBSCRIBE;
}

/**
 * @brief Lock the named attributes and run get, set, subscribe, unsubscribe, or notify.
 *
 * @param[in,out] cls  Class
 * @param[in,out] call Internal call
 * @return The verb status, or VLOCK_RESTART.
 */
static v_status_t run_attrs(struct vii_class *cls, vii_msg_t *call)
{
    vi_msg_t *msg = call->msg;
    struct vii_row *row = NULL;
    struct frame frame;
    v_status_t st;

    st = vii_row_find(cls, msg->key, msg->key_len, &row);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    frame_init(&frame, row);
    if (own_unlive(row)) {
        return finish_frame(&frame, V_STATUS_FAILED_PRECONDITION);
    }
    if (call->verb == V_VERB_UNSUBSCRIBE && msg->attr_count == 0) {
        st = lock_all(&frame, cls, 1);
    } else if (msg->attr_count == 0) {
        st = V_STATUS_SUCCESS;
    } else {
        st = lock_named(&frame, cls, msg, verb_is_exclusive(call->verb));
    }
    if (st != V_STATUS_SUCCESS) {
        return finish_frame(&frame, st);
    }
    if (!vii_row_is_live(row)) {
        return finish_frame(&frame, V_STATUS_ITEM_NOT_FOUND);
    }
    st = vii_verb(cls, call, row);
    if (st != V_STATUS_SUCCESS) {
        return finish_frame(&frame, st);
    }
    if (call->verb == V_VERB_SUBSCRIBE || call->verb == V_VERB_UNSUBSCRIBE) {
        vii_row_set_subscribers(cls, row, msg, call->verb);
    } else if (call->verb == V_VERB_SET) {
        vii_row_report_set(cls, row, msg);
    }
    return finish_frame(&frame, V_STATUS_SUCCESS);
}

/**
 * @brief Run one attempt of @p call.
 *
 * @param[in,out] call Internal call
 * @return The attempt status. VLOCK_RESTART asks the outermost call to retry.
 */
static v_status_t run_once(vii_msg_t *call)
{
    struct vii_class *cls;
    v_status_t st;

    if ((unsigned)call->verb >= (unsigned)V_VERB_COUNT) {
        return V_STATUS_NOT_IMPLEMENTED;
    }
    cls = vii_class_get(vedam_node(), call->class_id);
    if (cls == NULL || cls->contract == NULL || cls->ops == NULL) {
        return V_STATUS_NOT_IMPLEMENTED;
    }
    st = check_key(cls, call->msg->key, call->msg->key_len);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    if (call->verb == V_VERB_CREATE) {
        return run_create(cls, call);
    }
    if (call->verb == V_VERB_DELETE) {
        return run_delete(cls, call);
    }
    return run_attrs(cls, call);
}

/**
 * @brief Enter the node for @p call.
 *
 * The outermost call keeps the lock a die handed back and runs the attempt
 * again with the same age. A nested call joins that attempt.
 *
 * @param[in,out] call Internal call (class, verb, origin, version, and vi_msg_t)
 * @return The verb status, or V_STATUS_NOT_IMPLEMENTED when the class or verb is unknown.
 */
v_status_t vii_dispatch(vii_msg_t *call)
{
    struct vii_attempt attempt;
    v_status_t st;

    st = check_dispatch(call);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    if (tls_attempt != NULL) {
        return run_once(call);
    }
    attempt_init(&attempt);
    tls_attempt = &attempt;
    for (;;) {
        st = run_once(call);
        if (!is_restart(st)) {
            break;
        }
        holds_forget_except_last();
    }
    holds_release();
    attempt_free_blocks(&attempt);
    tls_attempt = NULL;
    return st;
}

/**
 * @brief Return non-zero while this thread is inside vii_dispatch.
 *
 * @return Non-zero when an attempt is open on this thread.
 */
int vii_in_attempt(void)
{
    return tls_attempt != NULL;
}

/**
 * @brief Observe one acquire while an attempt is open.
 *
 * A strong definition may override this. The weak body writes nothing.
 *
 * @param[in] result VLOCK_HELD, VLOCK_JOINED, or VLOCK_RETRY
 * @param[in] holds  Hold entries recorded after this acquire
 */
__attribute__((weak)) void vii_lock_seen(int result, vuint32_t holds)
{
    (void)result;
    (void)holds;
}

/**
 * @brief Report that the attempt chained another hold block.
 *
 * A strong definition may override this. The weak body writes nothing.
 */
__attribute__((weak)) void vii_hold_block_grew(void)
{
}

/**
 * @brief Report that a chained hold block was freed.
 *
 * A strong definition may override this. The weak body writes nothing.
 */
__attribute__((weak)) void vii_hold_block_freed(void)
{
}
