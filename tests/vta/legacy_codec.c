/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 *
 * Round 8: local get skips the codec; queue and HTTP carry per-attribute status;
 * two HTTP calls on one connected descriptor share one TCP socket.
 */
#include "api/vi/class/system.h"
#include "api/vi/vedam.h"
#include "core/node.h"
#include "util/attr.h"
#include "vii/class.h"
#include "vii/class/system.h"
#include "vii/dispatch.h"
#include "vii/meta.h"
#include "vti/codec.h"
#include "vti/grpc.h"
#include "vti/uds.h"
#include "vti/vti.h"

#include <stdio.h>
#include <string.h>

static vti_desc_t *remote_rx(void);
static vti_desc_t *connect_link(int link);
static int test_serve_path(void);

enum {
    TEST_COMMIT_LEN = 40,
    TEST_TEXT_ROOM = 64,
    TEST_LIST_ID = 9,
    TEST_LIST_MAX = 8,
    TEST_LIST_LEN = 3,
    TEST_ROWS_MAX = 16
};

static const char test_commit[] = "0123456789abcdef0123456789abcdef01234567";
static const vuint32_t test_items[TEST_LIST_LEN] = {7, 8, 9};
static char full_text[VTI_CODEC_VALUE_MAX];

/* System rows plus one test-only U32 list row, since no product class has a list. */
static struct vii_attr_meta test_rows[TEST_ROWS_MAX];
static vuint32_t test_by_id[TEST_LIST_ID + 1];
static struct vii_contract test_contract;
static struct vii_class_ops test_ops;
static const struct vii_contract *saved_contract;
static const struct vii_class_ops *saved_ops;

/**
 * @brief Print a failure and return 1.
 *
 * @param[in] msg Failure label
 * @param[in] rc  Status code
 * @return 1.
 */
static int fail(const char *msg, v_status_t rc)
{
    fprintf(stderr, "%s: %d\n", msg, (int)rc);
    return 1;
}

/**
 * @brief Show that a local vi_system_get fills status_list without a transport.
 *
 * @return 0 on success, 1 on failure.
 */
static int test_local_skips_codec(void)
{
    v_attr_t attr;
    v_status_t status;
    vi_msg_t vim;
    v_status_t rc;

    rc = vedam_init(NULL);
    if (rc != V_STATUS_SUCCESS) {
        return fail("init local", rc);
    }

    memset(&attr, 0, sizeof(attr));
    memset(&status, 0, sizeof(status));
    memset(&vim, 0, sizeof(vim));
    attr.id = VI_SYSTEM_ATTR_NODE_PROFILE;
    status = (v_status_t)0x7fff;
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    rc = vi_system_get(&vim);
    if (rc != V_STATUS_SUCCESS) {
        vedam_deinit();
        return fail("local get", rc);
    }
    if (status != V_STATUS_SUCCESS) {
        vedam_deinit();
        return fail("local status_list", status);
    }

    vedam_deinit();
    return 0;
}

/**
 * @brief Build a two-attribute get with one unknown id.
 *
 * @param[out] attrs    Attribute array of length 2
 * @param[out] statuses Status array of length 2
 * @param[out] vim      Public message
 * @param[out] msg      Transport message
 */
static void fill_mixed(v_attr_t *attrs, v_status_t *statuses, vi_msg_t *vim, vii_msg_t *msg)
{
    memset(attrs, 0, sizeof(attrs[0]) * 2);
    memset(statuses, 0, sizeof(statuses[0]) * 2);
    memset(vim, 0, sizeof(*vim));
    memset(msg, 0, sizeof(*msg));
    attrs[0].id = VI_SYSTEM_ATTR_NODE_PROFILE;
    attrs[1].id = 9999;
    vim->attr_count = 2;
    vim->attr_list = attrs;
    vim->status_list = statuses;
    msg->class_id = V_CLASS_SYSTEM;
    msg->origin = V_ORIGIN_EXTERNAL;
    msg->verb = V_VERB_GET;
    msg->major = VII_SYSTEM_MAJOR;
    msg->minor = VII_SYSTEM_MINOR;
    msg->msg = vim;
}

/**
 * @brief Check mixed success and unknown-attribute statuses.
 *
 * @param[in] rc       Overall status
 * @param[in] statuses Per-attribute statuses
 * @return 0 when the codes match, 1 otherwise.
 */
static int expect_mixed(v_status_t rc, const v_status_t *statuses)
{
    v_status_t expect;

    expect = (v_status_t)(V_STATUS_UNKNOWN_ATTRIBUTE_0 - 1);
    if (rc != expect) {
        return fail("overall", rc);
    }
    if (statuses[0] != V_STATUS_SUCCESS) {
        return fail("status0", statuses[0]);
    }
    if (statuses[1] != expect) {
        return fail("status1", statuses[1]);
    }
    return 0;
}

/**
 * @brief Carry mixed statuses over the unix socket.
 *
 * @return 0 on success, 1 on failure.
 */
static int test_uds_mixed(void)
{
    v_attr_t attrs[2];
    v_status_t statuses[2];
    vi_msg_t vim;
    vii_msg_t msg;
    vti_desc_t *tx;
    v_status_t rc;

    rc = vedam_init(NULL);
    if (rc != V_STATUS_SUCCESS) {
        return fail("init uds", rc);
    }

    tx = connect_link(VTI_LINK_IPC);
    if (tx == NULL) {
        vedam_deinit();
        return fail("uds connect", V_STATUS_FAILURE);
    }

    fill_mixed(attrs, statuses, &vim, &msg);
    rc = vti_call(tx, &msg);
    if (expect_mixed(rc, statuses) != 0) {
        vti_close(tx);
        vedam_deinit();
        return 1;
    }

    vti_close(tx);
    vedam_deinit();
    return 0;
}

#if VEDAM_ENABLE_GRPC
/**
 * @brief Carry mixed statuses over the temporary HTTP client path.
 *
 * @return 0 on success, 1 on failure.
 */
static int test_http_mixed(void)
{
    v_attr_t attrs[2];
    v_status_t statuses[2];
    vi_msg_t vim;
    vii_msg_t msg;
    vti_desc_t *tx;
    const char *bound;
    v_status_t rc;

    rc = vedam_init(NULL);
    if (rc != V_STATUS_SUCCESS) {
        return fail("init http", rc);
    }

    bound = vti_grpc_bound(remote_rx());
    if (bound == NULL) {
        vedam_deinit();
        return fail("http bound", V_STATUS_FAILURE);
    }

    tx = vti_open(VTI_LINK_REMOTE, VTI_CARRIER_KIND_H2);
    if (tx == NULL) {
        vedam_deinit();
        return fail("http open", V_STATUS_NO_MEMORY);
    }
    rc = vti_connect(tx, bound);
    if (rc != V_STATUS_SUCCESS) {
        vti_close(tx);
        vedam_deinit();
        return fail("http connect", rc);
    }

    fill_mixed(attrs, statuses, &vim, &msg);
    rc = vti_call(tx, &msg);
    if (expect_mixed(rc, statuses) != 0) {
        vti_close(tx);
        vedam_deinit();
        return 1;
    }

    vti_close(tx);
    vedam_deinit();
    return 0;
}

/**
 * @brief Two calls on one connected descriptor must not open a second TCP socket.
 *
 * @return 0 on success, 1 on failure.
 */
static int test_http_one_socket(void)
{
    v_attr_t attrs[2];
    v_status_t statuses[2];
    vi_msg_t vim;
    vii_msg_t msg;
    vti_desc_t *tx;
    vti_desc_t *tx2;
    const char *bound;
    char peer_a[64];
    char peer_b[64];
    char peer_c[64];
    v_status_t rc;

    rc = vedam_init(NULL);
    if (rc != V_STATUS_SUCCESS) {
        return fail("init one socket", rc);
    }

    bound = vti_grpc_bound(remote_rx());
    if (bound == NULL) {
        vedam_deinit();
        return fail("one socket bound", V_STATUS_FAILURE);
    }

    tx = vti_open(VTI_LINK_REMOTE, VTI_CARRIER_KIND_H2);
    if (tx == NULL) {
        vedam_deinit();
        return fail("one socket open", V_STATUS_NO_MEMORY);
    }
    rc = vti_connect(tx, bound);
    if (rc != V_STATUS_SUCCESS) {
        vti_close(tx);
        vedam_deinit();
        return fail("one socket connect", rc);
    }

    fill_mixed(attrs, statuses, &vim, &msg);
    rc = vti_call(tx, &msg);
    if (expect_mixed(rc, statuses) != 0) {
        vti_close(tx);
        vedam_deinit();
        return 1;
    }
    rc = vti_grpc_last_peer(remote_rx(), peer_a, sizeof(peer_a));
    if (rc != V_STATUS_SUCCESS || peer_a[0] == '\0') {
        vti_close(tx);
        vedam_deinit();
        return fail("peer after first call", rc);
    }

    fill_mixed(attrs, statuses, &vim, &msg);
    rc = vti_call(tx, &msg);
    if (expect_mixed(rc, statuses) != 0) {
        vti_close(tx);
        vedam_deinit();
        return 1;
    }
    rc = vti_grpc_last_peer(remote_rx(), peer_b, sizeof(peer_b));
    if (rc != V_STATUS_SUCCESS || strcmp(peer_a, peer_b) != 0) {
        vti_close(tx);
        vedam_deinit();
        return fail("peer changed on one descriptor", rc);
    }

    tx2 = vti_open(VTI_LINK_REMOTE, VTI_CARRIER_KIND_H2);
    if (tx2 == NULL) {
        vti_close(tx);
        vedam_deinit();
        return fail("second open", V_STATUS_NO_MEMORY);
    }
    rc = vti_connect(tx2, bound);
    if (rc != V_STATUS_SUCCESS) {
        vti_close(tx2);
        vti_close(tx);
        vedam_deinit();
        return fail("second connect", rc);
    }
    fill_mixed(attrs, statuses, &vim, &msg);
    rc = vti_call(tx2, &msg);
    if (expect_mixed(rc, statuses) != 0) {
        vti_close(tx2);
        vti_close(tx);
        vedam_deinit();
        return 1;
    }
    rc = vti_grpc_last_peer(remote_rx(), peer_c, sizeof(peer_c));
    if (rc != V_STATUS_SUCCESS || strcmp(peer_a, peer_c) == 0) {
        vti_close(tx2);
        vti_close(tx);
        vedam_deinit();
        return fail("second descriptor peer", rc);
    }

    vti_close(tx2);
    vti_close(tx);
    vedam_deinit();
    return 0;
}
#endif /* VEDAM_ENABLE_GRPC */

/**
 * @brief Test-only System get body: fills the node profile, the state, and the commit text.
 *
 * The text goes through vattr_put_text, so the caller's room decides overflow.
 *
 * @param[in]     major Vertical major
 * @param[in]     minor Vertical minor
 * @param[in,out] msg   Call message
 * @param[in]     row   Object row
 * @return V_STATUS_SUCCESS, or the first attribute failure.
 */
static v_status_t test_system_get(vuint32_t major, vuint32_t minor, vi_msg_t *msg,
                                  struct vii_row *row)
{
    v_status_t first = V_STATUS_SUCCESS;
    v_status_t st;
    v_attr_t *attr;
    vuint32_t i;

    (void)major;
    (void)minor;
    (void)row;
    for (i = 0; i < msg->attr_count; i++) {
        attr = &msg->attr_list[i];
        st = V_STATUS_SUCCESS;
        if (attr->id == VII_SYSTEM_ATTR_NODE_PROFILE) {
            attr->value.s32 = VI_SYSTEM_NODE_PROFILE_C;
        } else if (attr->id == VII_SYSTEM_ATTR_SYSTEM_STATE) {
            ((vi_system_state_t *)attr->value.ptr)->operational = VI_SYSTEM_STATE_READY;
        } else if (attr->id == VII_SYSTEM_ATTR_RELEASE_COMMIT) {
            st = vattr_put_text(attr, test_commit, TEST_COMMIT_LEN);
        } else if (attr->id == TEST_LIST_ID) {
            st = vattr_put_list(attr, test_items, TEST_LIST_LEN, sizeof(test_items[0]));
        }
        msg->status_list[i] = st;
        if (first == V_STATUS_SUCCESS) {
            first = st;
        }
    }
    return first;
}

/**
 * @brief Fill the full-slot text with non-zero bytes.
 */
static void prepare_full_text(void)
{
    int i;

    for (i = 0; i < VTI_CODEC_VALUE_MAX; i++) {
        full_text[i] = (char)(1 + (i % 251));
    }
}

/**
 * @brief Test-only System get body: writes one full slot of commit text.
 *
 * @param[in]     major Vertical major
 * @param[in]     minor Vertical minor
 * @param[in,out] msg   Call message
 * @param[in]     row   Object row
 * @return V_STATUS_SUCCESS, or the first attribute failure.
 */
static v_status_t test_system_get_full(vuint32_t major, vuint32_t minor, vi_msg_t *msg,
                                       struct vii_row *row)
{
    v_status_t first = V_STATUS_SUCCESS;
    v_status_t st;
    vuint32_t i;

    (void)major;
    (void)minor;
    (void)row;
    for (i = 0; i < msg->attr_count; i++) {
        st = V_STATUS_SUCCESS;
        if (msg->attr_list[i].id == VII_SYSTEM_ATTR_RELEASE_COMMIT) {
            st = vattr_put_text(&msg->attr_list[i], full_text, VTI_CODEC_VALUE_MAX);
        }
        msg->status_list[i] = st;
        if (first == V_STATUS_SUCCESS) {
            first = st;
        }
    }
    return first;
}

/**
 * @brief Give the System row of @p cls the test list row and the test get body.
 *
 * @param[in,out] cls System row copied from the generated table
 * @return 0 on success, 1 when the System rows do not fit the test storage.
 */
static int add_test_rows(struct vii_class *cls)
{
    const struct vii_contract *src;

    if (cls == NULL || cls->contract == NULL || cls->ops == NULL) {
        return 1;
    }
    src = cls->contract;
    if (src->attr_count + 1 > TEST_ROWS_MAX || src->attr_id_max >= TEST_LIST_ID) {
        return 1;
    }
    memset(test_rows, 0, sizeof(test_rows));
    memset(test_by_id, 0, sizeof(test_by_id));
    memcpy(test_rows, src->attrs, sizeof(test_rows[0]) * src->attr_count);
    memcpy(test_by_id, src->attr_by_id, ((size_t)src->attr_id_max + 1) * sizeof(test_by_id[0]));
    test_rows[src->attr_count].id = TEST_LIST_ID;
    test_rows[src->attr_count].kind = VII_T_LIST;
    test_rows[src->attr_count].is_public = 1;
    test_rows[src->attr_count].elem_kind = VII_T_U32;
    test_rows[src->attr_count].elem_size = sizeof(vuint32_t);
    test_rows[src->attr_count].max_count = TEST_LIST_MAX;
    test_by_id[TEST_LIST_ID] = src->attr_count + 1;
    test_contract = *src;
    test_contract.attrs = test_rows;
    test_contract.attr_by_id = test_by_id;
    test_contract.attr_id_max = TEST_LIST_ID;
    test_contract.attr_count = src->attr_count + 1;
    test_ops = *cls->ops;
    test_ops.verb[V_VERB_GET] = test_system_get;
    saved_contract = src;
    saved_ops = cls->ops;
    cls->contract = &test_contract;
    cls->ops = &test_ops;
    return 0;
}

static void restore_system_class(void)
{
    struct vii_class *cls = vii_class_get(vedam_node(), V_CLASS_SYSTEM);

    if (cls == NULL) {
        return;
    }
    if (saved_contract != NULL) {
        cls->contract = saved_contract;
    }
    if (saved_ops != NULL) {
        cls->ops = saved_ops;
    }
    saved_contract = NULL;
    saved_ops = NULL;
}

/**
 * @brief Call the system object with @p verb.
 *
 * @param[in] verb Verb
 * @return The dispatch status.
 */
static v_status_t dispatch_system(v_verb_t verb)
{
    vi_msg_t vim;
    vii_msg_t call;

    memset(&vim, 0, sizeof(vim));
    memset(&call, 0, sizeof(call));
    call.class_id = V_CLASS_SYSTEM;
    call.origin = V_ORIGIN_INTERNAL;
    call.verb = verb;
    call.major = VII_SYSTEM_MAJOR;
    call.minor = VII_SYSTEM_MINOR;
    call.msg = &vim;
    return vii_dispatch(&call);
}

/**
 * @brief Start the node and point it at the class table copy with the test get body.
 *
 * Attribute locks are created when the row is committed, so the system object
 * is deleted, the extra list row is added, and the object is created again.
 *
 * @return V_STATUS_SUCCESS, or the vedam_init failure.
 */
static v_status_t start_with_test_get(void)
{
    v_status_t rc;

    rc = vedam_init(NULL);
    if (rc != V_STATUS_SUCCESS) {
        return rc;
    }
    rc = dispatch_system(V_VERB_DELETE);
    if (rc != V_STATUS_SUCCESS) {
        vedam_deinit();
        return rc;
    }
    if (add_test_rows(vii_class_get(vedam_node(), V_CLASS_SYSTEM)) != 0) {
        vedam_deinit();
        return V_STATUS_FAILURE;
    }
    rc = dispatch_system(V_VERB_CREATE);
    if (rc != V_STATUS_SUCCESS) {
        vedam_deinit();
        return rc;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Close @p tx, restore the generated class table, and stop the node.
 *
 * @param[in] tx Client descriptor, or NULL
 */
static void stop_with_test_get(vti_desc_t *tx)
{
    if (tx != NULL) {
        vti_close(tx);
    }
    restore_system_class();
    vedam_deinit();
}

/**
 * @brief Return the remote H2 listen descriptor.
 *
 * @return Listen descriptor, or NULL when that carrier is absent.
 */
static vti_desc_t *remote_rx(void)
{
    vint32_t slot;

    if (vedam_node() == NULL) {
        return NULL;
    }
    slot = vti_link_find(&vedam_node()->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_H2);
    if (slot < 0) {
        return NULL;
    }
    return vedam_node()->link[VTI_LINK_REMOTE].carrier[slot]->rx;
}

/**
 * @brief Open and connect a client descriptor to this node's listener on @p link.
 *
 * @param[in] link VTI_LINK_IPC or VTI_LINK_REMOTE
 * @return Connected descriptor, or NULL.
 */
static vti_desc_t *connect_link(int link)
{
    char path[108];
    const char *addr;
    vti_desc_t *tx;
    vti_desc_t *rx;

    if (link == VTI_LINK_IPC) {
        if (vti_uds_path(path, sizeof(path)) != 0) {
            return NULL;
        }
        addr = path;
    } else {
#if VEDAM_ENABLE_GRPC
        rx = remote_rx();
        addr = vti_grpc_bound(rx);
#else
        (void)rx;
        addr = NULL;
#endif
    }
    if (addr == NULL) {
        return NULL;
    }
    tx = vti_open(link, link == VTI_LINK_IPC ? VTI_CARRIER_KIND_UDS : VTI_CARRIER_KIND_H2);
    if (tx == NULL) {
        return NULL;
    }
    if (vti_connect(tx, addr) != V_STATUS_SUCCESS) {
        vti_close(tx);
        return NULL;
    }
    return tx;
}

/**
 * @brief Build a System call for the state and the commit, with @p room bytes for the text.
 *
 * @param[out] attrs    Attribute array of length 2
 * @param[out] statuses Status array of length 2
 * @param[out] vim      Public message
 * @param[out] state    State the first attribute points at
 * @param[in]  buf      Text buffer for the second attribute
 * @param[in]  room     Bytes of room in @p buf
 */
static void fill_values(v_attr_t *attrs, v_status_t *statuses, vi_msg_t *vim,
                        vi_system_state_t *state, char *buf, vuint32_t room)
{
    memset(attrs, 0, sizeof(attrs[0]) * 2);
    memset(statuses, 0, sizeof(statuses[0]) * 2);
    memset(vim, 0, sizeof(*vim));
    memset(state, 0, sizeof(*state));
    attrs[0].id = VI_SYSTEM_ATTR_SYSTEM_STATE;
    attrs[0].value.ptr = state;
    attrs[1].id = VI_SYSTEM_ATTR_RELEASE_COMMIT;
    attrs[1].value.text.buf = buf;
    attrs[1].value.text.len = room;
    vim->attr_count = 2;
    vim->attr_list = attrs;
    vim->status_list = statuses;
}

/**
 * @brief Wrap @p vim as an external System call for @p verb.
 *
 * @param[out] msg  Transport message
 * @param[in]  vim  Public message
 * @param[in]  verb Verb
 */
static void system_msg(vii_msg_t *msg, vi_msg_t *vim, v_verb_t verb)
{
    memset(msg, 0, sizeof(*msg));
    msg->class_id = V_CLASS_SYSTEM;
    msg->origin = V_ORIGIN_EXTERNAL;
    msg->verb = verb;
    msg->major = VII_SYSTEM_MAJOR;
    msg->minor = VII_SYSTEM_MINOR;
    msg->msg = vim;
}

/**
 * @brief Get the state and the commit locally and over @p link, and compare them.
 *
 * @param[in] link VTI_LINK_IPC or VTI_LINK_REMOTE
 * @return 0 on success, 1 on failure.
 */
int vedam_vta_values(int link)
{
    char local_buf[TEST_TEXT_ROOM];
    char wire_buf[TEST_TEXT_ROOM];
    vi_system_state_t local_state;
    vi_system_state_t wire_state;
    v_attr_t attrs[2];
    v_status_t statuses[2];
    vi_msg_t vim;
    vii_msg_t msg;
    vti_desc_t *tx;
    v_status_t rc;

    rc = start_with_test_get();
    if (rc != V_STATUS_SUCCESS) {
        return fail("values init", rc);
    }
    fill_values(attrs, statuses, &vim, &local_state, local_buf, sizeof(local_buf));
    rc = vi_system_get(&vim);
    if (rc != V_STATUS_SUCCESS || attrs[1].value.text.len != TEST_COMMIT_LEN) {
        stop_with_test_get(NULL);
        return fail("values local get", rc);
    }

    tx = connect_link(link);
    if (tx == NULL) {
        stop_with_test_get(NULL);
        return fail("values connect", V_STATUS_FAILURE);
    }
    fill_values(attrs, statuses, &vim, &wire_state, wire_buf, sizeof(wire_buf));
    system_msg(&msg, &vim, V_VERB_GET);
    rc = vti_call(tx, &msg);
    stop_with_test_get(tx);
    if (rc != V_STATUS_SUCCESS || statuses[0] != V_STATUS_SUCCESS ||
        statuses[1] != V_STATUS_SUCCESS) {
        return fail("values wire get", rc);
    }
    if (wire_state.operational != VI_SYSTEM_STATE_READY ||
        wire_state.operational != local_state.operational) {
        return fail("values state", (v_status_t)wire_state.operational);
    }
    if (attrs[1].value.text.len != TEST_COMMIT_LEN ||
        memcmp(wire_buf, local_buf, TEST_COMMIT_LEN) != 0) {
        return fail("values commit", (v_status_t)attrs[1].value.text.len);
    }
    return 0;
}

/**
 * @brief Over @p link: a small text room overflows, an oversize text is refused, and the
 *        node still serves a normal get.
 *
 * @param[in] link VTI_LINK_IPC or VTI_LINK_REMOTE
 * @return 0 on success, 1 on failure.
 */
int vedam_vta_text_bounds(int link)
{
    char big[VTI_CODEC_VALUE_MAX + 1];
    char buf[TEST_TEXT_ROOM];
    vi_system_state_t state;
    v_attr_t attrs[2];
    v_status_t statuses[2];
    vi_msg_t vim;
    vii_msg_t msg;
    vti_desc_t *tx;
    v_status_t rc;
    int i;

    rc = start_with_test_get();
    if (rc != V_STATUS_SUCCESS) {
        return fail("bounds init", rc);
    }
    tx = connect_link(link);
    if (tx == NULL) {
        stop_with_test_get(NULL);
        return fail("bounds connect", V_STATUS_FAILURE);
    }

    memset(buf, 'x', sizeof(buf));
    fill_values(attrs, statuses, &vim, &state, buf, 8);
    system_msg(&msg, &vim, V_VERB_GET);
    rc = vti_call(tx, &msg);
    if (rc != V_STATUS_BUFFER_OVERFLOW || statuses[0] != V_STATUS_SUCCESS ||
        statuses[1] != V_STATUS_BUFFER_OVERFLOW || attrs[1].value.text.len != TEST_COMMIT_LEN) {
        stop_with_test_get(tx);
        return fail("bounds small room", rc);
    }
    for (i = 0; i < (int)sizeof(buf); i++) {
        if (buf[i] != 'x') {
            stop_with_test_get(tx);
            return fail("bounds wrote past room", (v_status_t)i);
        }
    }

    memset(big, 'a', sizeof(big));
    fill_values(attrs, statuses, &vim, &state, big, sizeof(big));
    vim.attr_list = &attrs[1];
    vim.status_list = &statuses[1];
    vim.attr_count = 1;
    system_msg(&msg, &vim, V_VERB_SET);
    rc = vti_call(tx, &msg);
    if (link == VTI_LINK_REMOTE) {
        /* The generated service has no Set method. */
        if (rc != V_STATUS_NOT_IMPLEMENTED) {
            stop_with_test_get(tx);
            return fail("bounds oversize request", rc);
        }
    } else if (rc != V_STATUS_BUFFER_OVERFLOW || statuses[1] != V_STATUS_BUFFER_OVERFLOW) {
        stop_with_test_get(tx);
        return fail("bounds oversize request", rc);
    }

    fill_values(attrs, statuses, &vim, &state, buf, sizeof(buf));
    system_msg(&msg, &vim, V_VERB_GET);
    rc = vti_call(tx, &msg);
    stop_with_test_get(tx);
    if (rc != V_STATUS_SUCCESS || attrs[1].value.text.len != TEST_COMMIT_LEN) {
        return fail("bounds get after refusal", rc);
    }
    return 0;
}

/**
 * @brief Over @p link: a list fits its room, then a smaller room overflows with the needed count.
 *
 * @param[in] link VTI_LINK_IPC or VTI_LINK_REMOTE
 * @return 0 on success, 1 on failure.
 */
int vedam_vta_list(int link)
{
    vuint32_t items[TEST_LIST_MAX];
    v_attr_t attr;
    v_status_t status;
    vi_msg_t vim;
    vii_msg_t msg;
    vti_desc_t *tx;
    v_status_t rc;

    rc = start_with_test_get();
    if (rc != V_STATUS_SUCCESS) {
        return fail("list init", rc);
    }
    tx = connect_link(link);
    if (tx == NULL) {
        stop_with_test_get(NULL);
        return fail("list connect", V_STATUS_FAILURE);
    }

    memset(items, 0, sizeof(items));
    memset(&attr, 0, sizeof(attr));
    memset(&vim, 0, sizeof(vim));
    attr.id = TEST_LIST_ID;
    attr.value.list.items = items;
    attr.value.list.count = TEST_LIST_MAX;
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    system_msg(&msg, &vim, V_VERB_GET);
    rc = vti_call(tx, &msg);
    if (rc != V_STATUS_SUCCESS || attr.value.list.count != TEST_LIST_LEN || items[0] != 7 ||
        items[2] != 9 || items[3] != 0) {
        stop_with_test_get(tx);
        return fail("list fits", rc);
    }

    memset(items, 0, sizeof(items));
    attr.value.list.items = items;
    attr.value.list.count = 2;
    rc = vti_call(tx, &msg);
    stop_with_test_get(tx);
    if (rc != V_STATUS_BUFFER_OVERFLOW || status != V_STATUS_BUFFER_OVERFLOW ||
        attr.value.list.count != TEST_LIST_LEN || items[0] != 0) {
        return fail("list overflow", rc);
    }
    return 0;
}

/**
 * @brief Get RELEASE_COMMIT over @p link with the real System get body.
 *
 * The class table is not swapped. The body writes nothing, so the reply is
 * success with an empty text and the caller's buffer is left untouched.
 *
 * @param[in] link VTI_LINK_IPC or VTI_LINK_REMOTE
 * @return 0 on success, 1 on failure.
 */
int vedam_vta_empty_commit(int link)
{
    char buf[VTI_CODEC_VALUE_MAX];
    v_attr_t attr;
    v_status_t status = V_STATUS_SUCCESS;
    vi_msg_t vim;
    vii_msg_t msg;
    vti_desc_t *tx;
    v_status_t rc;
    int i;

    rc = vedam_init(NULL);
    if (rc != V_STATUS_SUCCESS) {
        return fail("empty commit init", rc);
    }
    tx = connect_link(link);
    if (tx == NULL) {
        vedam_deinit();
        return fail("empty commit connect", V_STATUS_FAILURE);
    }

    memset(buf, 'x', sizeof(buf));
    memset(&attr, 0, sizeof(attr));
    memset(&vim, 0, sizeof(vim));
    attr.id = VI_SYSTEM_ATTR_RELEASE_COMMIT;
    attr.value.text.buf = buf;
    attr.value.text.len = sizeof(buf);
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    system_msg(&msg, &vim, V_VERB_GET);
    rc = vti_call(tx, &msg);
    vti_close(tx);
    vedam_deinit();
    if (rc != V_STATUS_SUCCESS || status != V_STATUS_SUCCESS || attr.value.text.len != 0) {
        return fail("empty commit", rc != V_STATUS_SUCCESS ? rc : (v_status_t)attr.value.text.len);
    }
    for (i = 0; i < VTI_CODEC_VALUE_MAX; i++) {
        if (buf[i] != 'x') {
            return fail("empty commit wrote bytes", (v_status_t)i);
        }
    }
    return 0;
}

/**
 * @brief Over @p link, a get that writes exactly one slot returns all of those bytes.
 *
 * @param[in] link VTI_LINK_IPC or VTI_LINK_REMOTE
 * @return 0 on success, 1 on failure.
 */
int vedam_vta_full_text(int link)
{
    char buf[VTI_CODEC_VALUE_MAX];
    v_attr_t attr;
    v_status_t status = V_STATUS_SUCCESS;
    vi_msg_t vim;
    vii_msg_t msg;
    vti_desc_t *tx;
    v_status_t rc;

    prepare_full_text();
    rc = start_with_test_get();
    if (rc != V_STATUS_SUCCESS) {
        return fail("full text init", rc);
    }
    test_ops.verb[V_VERB_GET] = test_system_get_full;

    tx = connect_link(link);
    if (tx == NULL) {
        stop_with_test_get(NULL);
        return fail("full text connect", V_STATUS_FAILURE);
    }
    memset(buf, 0, sizeof(buf));
    memset(&attr, 0, sizeof(attr));
    memset(&vim, 0, sizeof(vim));
    attr.id = VI_SYSTEM_ATTR_RELEASE_COMMIT;
    attr.value.text.buf = buf;
    attr.value.text.len = sizeof(buf);
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    system_msg(&msg, &vim, V_VERB_GET);
    rc = vti_call(tx, &msg);
    stop_with_test_get(tx);
    if (rc != V_STATUS_SUCCESS || status != V_STATUS_SUCCESS ||
        attr.value.text.len != VTI_CODEC_VALUE_MAX ||
        memcmp(buf, full_text, VTI_CODEC_VALUE_MAX) != 0) {
        return fail("full text", rc != V_STATUS_SUCCESS ? rc : (v_status_t)attr.value.text.len);
    }
    return 0;
}

/**
 * @brief Run Round 8 codec path checks.
 *
 * @return 0 on success, 1 on failure.
 */
int vedam_legacy_codec(void)
{
    if (test_local_skips_codec() != 0) {
        return 1;
    }
    if (test_uds_mixed() != 0) {
        return 1;
    }
#if VEDAM_ENABLE_GRPC
    if (test_http_mixed() != 0) {
        return 1;
    }
    if (test_http_one_socket() != 0) {
        return 1;
    }
#endif
    if (test_serve_path() != 0) {
        return 1;
    }
    return 0;
}

/**
 * @brief A system Get path returns a reply that decodes to the local get.
 *
 * An unknown path, an unknown service, and Notify return V_STATUS_NOT_IMPLEMENTED.
 *
 * @return 0 on success, 1 on failure.
 */
static int test_serve_path(void)
{
    struct vti_codec_mem mem;
    v_attr_t direct_attr;
    v_attr_t req_attr;
    v_attr_t reply_attr;
    vi_msg_t direct_vim;
    vi_msg_t req_vim;
    vi_msg_t reply_vim;
    vii_msg_t req_msg;
    vii_msg_t reply_msg;
    uint8_t req[256];
    uint8_t reply[VTI_CODEC_BUF_SIZE];
    vti_codec_ws_t *ws;
    size_t req_len = 0;
    size_t reply_len = 0;
    v_status_t direct_status = V_STATUS_FAILURE;
    v_status_t req_status = V_STATUS_FAILURE;
    v_status_t reply_status = V_STATUS_FAILURE;
    v_status_t overall = V_STATUS_FAILURE;
    v_status_t decoded = V_STATUS_FAILURE;
    v_status_t rc;
    const char *bad[3];
    int i;

    rc = vedam_init(NULL);
    if (rc != V_STATUS_SUCCESS) {
        return fail("serve path init", rc);
    }
    ws = vti_codec_ws_create();
    if (ws == NULL) {
        vedam_deinit();
        return fail("serve path workspace", V_STATUS_NO_MEMORY);
    }
    memset(&mem, 0, sizeof(mem));
    mem.ws = ws;

    memset(&direct_attr, 0, sizeof(direct_attr));
    memset(&direct_vim, 0, sizeof(direct_vim));
    direct_attr.id = VI_SYSTEM_ATTR_PROTOCOL_VERSION;
    direct_vim.attr_count = 1;
    direct_vim.attr_list = &direct_attr;
    direct_vim.status_list = &direct_status;
    rc = vi_system_get(&direct_vim);
    if (rc != V_STATUS_SUCCESS) {
        vti_codec_ws_destroy(ws);
        vedam_deinit();
        return fail("serve path local get", rc);
    }

    memset(&req_attr, 0, sizeof(req_attr));
    memset(&req_vim, 0, sizeof(req_vim));
    req_attr.id = VI_SYSTEM_ATTR_PROTOCOL_VERSION;
    req_vim.attr_count = 1;
    req_vim.attr_list = &req_attr;
    req_vim.status_list = &req_status;
    system_msg(&req_msg, &req_vim, V_VERB_GET);
    rc = vti_codec_encode(&req_msg, V_STATUS_SUCCESS, 0, req, sizeof(req), &req_len, ws);
    if (rc != V_STATUS_SUCCESS) {
        vti_codec_ws_destroy(ws);
        vedam_deinit();
        return fail("serve path encode", rc);
    }

    rc = vti_codec_serve_path("/vedam.system.v1.SystemService/Get", req, req_len, reply,
                              sizeof(reply), &reply_len, &overall, &mem);
    if (rc != V_STATUS_SUCCESS) {
        vti_codec_ws_destroy(ws);
        vedam_deinit();
        return fail("serve path get", rc);
    }

    memset(&reply_attr, 0, sizeof(reply_attr));
    memset(&reply_vim, 0, sizeof(reply_vim));
    reply_vim.attr_count = 1;
    reply_vim.attr_list = &reply_attr;
    reply_vim.status_list = &reply_status;
    system_msg(&reply_msg, &reply_vim, V_VERB_GET);
    rc = vti_codec_decode(reply, reply_len, &reply_msg, &decoded, ws, NULL);
    if (rc != V_STATUS_SUCCESS || decoded != direct_status || reply_vim.attr_count != 1 ||
        reply_attr.id != VI_SYSTEM_ATTR_PROTOCOL_VERSION || reply_status != direct_status ||
        reply_attr.value.s32 != direct_attr.value.s32) {
        vti_codec_ws_destroy(ws);
        vedam_deinit();
        return fail("serve path decode", rc != V_STATUS_SUCCESS ? rc : decoded);
    }

    bad[0] = "/x";
    bad[1] = "/vedam.nope.v1.Nope/Get";
    bad[2] = "/vedam.system.v1.SystemService/Notify";
    for (i = 0; i < 3; i++) {
        rc =
            vti_codec_serve_path(bad[i], NULL, 0, reply, sizeof(reply), &reply_len, &overall, &mem);
        if (rc != V_STATUS_NOT_IMPLEMENTED) {
            vti_codec_ws_destroy(ws);
            vedam_deinit();
            return fail(bad[i], rc);
        }
    }

    vti_codec_ws_destroy(ws);
    vedam_deinit();
    return 0;
}
