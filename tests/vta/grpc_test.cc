/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
extern "C" {
#include "api/vi/class/identity.h"
#include "api/vi/class/system.h"
#include "api/vi/vedam.h"
#include "core/node.h"
#include "util/attr.h"
#include "vii/class.h"
#include "vii/class/identity.h"
#include "vii/class/system.h"
#include "vti/grpc.h"
#include "vti/link.h"
#include "vti/vti.h"
}

#include "api/vti/vedam/system/v1/system.grpc.pb.h"
#include "api/vti/vedam/v1/types.pb.h"

#include <grpcpp/grpcpp.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

extern char **environ;

namespace
{

vti_desc_t *carrier_rx(int link, vti_carrier_kind_t kind)
{
    vint32_t slot;

    if (vedam_node() == nullptr) {
        return nullptr;
    }
    slot = vti_link_find(&vedam_node()->link[link], kind);
    if (slot < 0) {
        return nullptr;
    }
    return vedam_node()->link[link].carrier[slot]->rx;
}

v_status_t local_profile(vint32_t *profile)
{
    v_attr_t attr = {};
    v_status_t status = V_STATUS_FAILURE;
    vi_msg_t vim = {};

    attr.id = VI_SYSTEM_ATTR_NODE_PROFILE;
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    if (vi_system_get(&vim) != V_STATUS_SUCCESS) {
        return V_STATUS_FAILURE;
    }
    *profile = attr.value.s32;
    return status;
}

v_status_t remote_profile(vti_desc_t *tx, vint32_t *profile)
{
    v_attr_t attr = {};
    v_status_t status = V_STATUS_FAILURE;
    vi_msg_t vim = {};
    vii_msg_t msg = {};

    attr.id = VI_SYSTEM_ATTR_NODE_PROFILE;
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    msg.class_id = V_CLASS_SYSTEM;
    msg.origin = V_ORIGIN_EXTERNAL;
    msg.verb = V_VERB_GET;
    msg.major = VII_SYSTEM_MAJOR;
    msg.minor = VII_SYSTEM_MINOR;
    msg.msg = &vim;
    if (vti_call(tx, &msg) != V_STATUS_SUCCESS) {
        return V_STATUS_FAILURE;
    }
    *profile = attr.value.s32;
    return status;
}

vti_desc_t *dial(vti_carrier_kind_t kind, const char *address)
{
    vti_desc_t *tx;
    int link;

    link = kind == VTI_CARRIER_KIND_GRPC_UDS ? VTI_LINK_IPC : VTI_LINK_REMOTE;
    tx = vti_open(link, kind);
    if (tx == nullptr) {
        return nullptr;
    }
    if (vti_connect(tx, address) != V_STATUS_SUCCESS) {
        vti_close(tx);
        return nullptr;
    }
    return tx;
}

std::shared_ptr<grpc::Channel> channel_to(const std::string &address)
{
    grpc::ChannelArguments args;

    args.SetMaxReceiveMessageSize(8192);
    args.SetMaxSendMessageSize(8192);
    args.SetInt(GRPC_ARG_USE_LOCAL_SUBCHANNEL_POOL, 1);
    return grpc::CreateCustomChannel(address, grpc::InsecureChannelCredentials(), args);
}

extern "C" v_status_t oversize_get(vuint32_t major, vuint32_t minor, vi_msg_t *msg,
                                   struct vii_row *row)
{
    static const char text[] = "0123456789abcdef0123456789abcdef01234567";
    vuint32_t i;

    (void)major;
    (void)minor;
    (void)row;
    for (i = 0; i < msg->attr_count; i++) {
        v_status_t st = V_STATUS_SUCCESS;

        if (msg->attr_list[i].id == VI_SYSTEM_ATTR_RELEASE_COMMIT) {
            st = vattr_put_text(&msg->attr_list[i], text, 40);
        }
        msg->status_list[i] = st;
    }
    return V_STATUS_SUCCESS;
}

} // namespace

TEST(GrpcCarrier, Slots)
{
    struct vti_link *ipc;
    vint32_t uds;
    vint32_t grpc_uds;
    vint32_t h2;

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    ipc = &vedam_node()->link[VTI_LINK_IPC];
    uds = vti_link_find(ipc, VTI_CARRIER_KIND_UDS);
    grpc_uds = vti_link_find(ipc, VTI_CARRIER_KIND_GRPC_UDS);
    h2 = vti_link_find(&vedam_node()->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_H2);
    EXPECT_EQ(VTI_CARRIER_KIND_UDS, 1);
    EXPECT_EQ(VTI_CARRIER_KIND_H2, 2);
    EXPECT_EQ(VTI_CARRIER_KIND_CONNECT, 6);
    EXPECT_EQ(VTI_CARRIER_KIND_GRPC_UDS, 7);
    ASSERT_EQ(uds, 0);
    EXPECT_EQ(ipc->carrier[0]->opened, 1);
    ASSERT_GE(grpc_uds, 0);
    EXPECT_EQ(ipc->carrier[grpc_uds]->opened, 1);
    ASSERT_GE(h2, 0);
    EXPECT_EQ(vedam_node()->link[VTI_LINK_REMOTE].carrier[h2]->opened, 1);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(GrpcCarrier, TcpGetMatchesLocal)
{
    vint32_t local = 0;
    vint32_t remote = 0;
    const char *bound;
    vti_desc_t *tx;

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    ASSERT_EQ(local_profile(&local), V_STATUS_SUCCESS);
    bound = vti_grpc_bound(carrier_rx(VTI_LINK_REMOTE, VTI_CARRIER_KIND_H2));
    ASSERT_NE(bound, nullptr);
    tx = dial(VTI_CARRIER_KIND_H2, bound);
    ASSERT_NE(tx, nullptr);
    ASSERT_EQ(remote_profile(tx, &remote), V_STATUS_SUCCESS);
    EXPECT_EQ(remote, local);
    vti_close(tx);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(GrpcCarrier, UdsGetMatchesLocal)
{
    vint32_t local = 0;
    vint32_t remote = 0;
    const char *bound;
    vti_desc_t *tx;

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    ASSERT_EQ(local_profile(&local), V_STATUS_SUCCESS);
    bound = vti_grpc_bound(carrier_rx(VTI_LINK_IPC, VTI_CARRIER_KIND_GRPC_UDS));
    ASSERT_NE(bound, nullptr);
    tx = dial(VTI_CARRIER_KIND_GRPC_UDS, bound);
    ASSERT_NE(tx, nullptr);
    ASSERT_EQ(remote_profile(tx, &remote), V_STATUS_SUCCESS);
    EXPECT_EQ(remote, local);
    vti_close(tx);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(GrpcCarrier, GeneratedStub)
{
    v_version_t local = {};
    v_attr_t attr = {};
    v_status_t status = V_STATUS_FAILURE;
    vi_msg_t vim = {};
    const char *bound;
    vedam::v1::Message req;
    vedam::v1::Message resp;
    grpc::ClientContext ctx;
    grpc::Status st;

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    attr.id = VI_SYSTEM_ATTR_PROTOCOL_VERSION;
    attr.value.ptr = &local;
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    ASSERT_EQ(vi_system_get(&vim), V_STATUS_SUCCESS);
    bound = vti_grpc_bound(carrier_rx(VTI_LINK_REMOTE, VTI_CARRIER_KIND_H2));
    ASSERT_NE(bound, nullptr);
    auto channel = channel_to(bound);
    ASSERT_TRUE(
        channel->WaitForConnected(std::chrono::system_clock::now() + std::chrono::seconds(2)));
    auto stub = vedam::system::v1::SystemService::NewStub(channel);
    req.add_attrs()->set_id(VI_SYSTEM_ATTR_PROTOCOL_VERSION);
    st = stub->Get(&ctx, req, &resp);
    EXPECT_TRUE(st.ok());
    ASSERT_EQ(resp.status().code(), vedam::v1::STATUS_OK);
    if (resp.attrs_size() == 1 && resp.attrs(0).value().has_version()) {
        EXPECT_EQ(resp.attrs(0).value().version().major(), local.major);
        EXPECT_EQ(resp.attrs(0).value().version().minor(), local.minor);
    }
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(GrpcCarrier, TwoProcess)
{
    const char *child = std::getenv("VEDAM_GRPC_CHILD_ADDR");
    char exe[4096];
    char filter[] = "--gtest_filter=GrpcCarrier.TwoProcess";
    char *argv[3];
    pid_t pid = 0;
    int status = 0;
    ssize_t n;
    const char *bound;

    if (child != nullptr) {
        vedam::v1::Message req;
        vedam::v1::Message resp;
        grpc::ClientContext ctx;
        auto channel = channel_to(child);
        ASSERT_TRUE(
            channel->WaitForConnected(std::chrono::system_clock::now() + std::chrono::seconds(2)));
        auto stub = vedam::system::v1::SystemService::NewStub(channel);
        req.add_attrs()->set_id(VI_SYSTEM_ATTR_PROTOCOL_VERSION);
        auto st = stub->Get(&ctx, req, &resp);
        EXPECT_TRUE(st.ok());
        EXPECT_EQ(resp.status().code(), vedam::v1::STATUS_OK);
        return;
    }

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    bound = vti_grpc_bound(carrier_rx(VTI_LINK_REMOTE, VTI_CARRIER_KIND_H2));
    ASSERT_NE(bound, nullptr);
    n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    ASSERT_GT(n, 0);
    exe[n] = '\0';
    argv[0] = exe;
    argv[1] = filter;
    argv[2] = nullptr;
    ASSERT_EQ(setenv("VEDAM_GRPC_CHILD_ADDR", bound, 1), 0);
    ASSERT_EQ(posix_spawn(&pid, exe, nullptr, nullptr, argv, environ), 0);
    unsetenv("VEDAM_GRPC_CHILD_ADDR");
    ASSERT_EQ(waitpid(pid, &status, 0), pid);
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(GrpcCarrier, NotifyUnimplemented)
{
    const char *bound;
    vedam::v1::Message req;
    grpc::ClientContext ctx;

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    bound = vti_grpc_bound(carrier_rx(VTI_LINK_REMOTE, VTI_CARRIER_KIND_H2));
    ASSERT_NE(bound, nullptr);
    auto channel = channel_to(bound);
    ASSERT_TRUE(
        channel->WaitForConnected(std::chrono::system_clock::now() + std::chrono::seconds(2)));
    auto stub = vedam::system::v1::SystemService::NewStub(channel);
    auto reader = stub->Notify(&ctx, req);
    vedam::v1::Message got;
    (void)reader->Read(&got);
    auto st = reader->Finish();
    EXPECT_EQ(st.error_code(), grpc::StatusCode::UNIMPLEMENTED);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(GrpcCarrier, OneConnectionTwoCalls)
{
    const char *bound;
    vti_desc_t *first;
    vti_desc_t *second;
    vint32_t value = 0;
    char peer_a[64];
    char peer_b[64];
    char peer_c[64];
    vti_desc_t *listen;

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    listen = carrier_rx(VTI_LINK_REMOTE, VTI_CARRIER_KIND_H2);
    bound = vti_grpc_bound(listen);
    ASSERT_NE(bound, nullptr);
    first = dial(VTI_CARRIER_KIND_H2, bound);
    ASSERT_NE(first, nullptr);
    ASSERT_EQ(remote_profile(first, &value), V_STATUS_SUCCESS);
    ASSERT_EQ(vti_grpc_last_peer(listen, peer_a, sizeof(peer_a)), V_STATUS_SUCCESS);
    ASSERT_EQ(remote_profile(first, &value), V_STATUS_SUCCESS);
    ASSERT_EQ(vti_grpc_last_peer(listen, peer_b, sizeof(peer_b)), V_STATUS_SUCCESS);
    EXPECT_STREQ(peer_a, peer_b);
    second = dial(VTI_CARRIER_KIND_H2, bound);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(remote_profile(second, &value), V_STATUS_SUCCESS);
    ASSERT_EQ(vti_grpc_last_peer(listen, peer_c, sizeof(peer_c)), V_STATUS_SUCCESS);
    EXPECT_STRNE(peer_a, peer_c);
    vti_close(second);
    vti_close(first);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(GrpcCarrier, OversizeTextThenGet)
{
    struct vii_class *cls;
    const struct vii_class_ops *saved;
    struct vii_class_ops test_ops;
    const char *bound;
    vti_desc_t *tx;
    char buf[8];
    char room[64];
    v_attr_t attr = {};
    v_status_t status = V_STATUS_FAILURE;
    vi_msg_t vim = {};
    vii_msg_t msg = {};

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    cls = vii_class_get(vedam_node(), V_CLASS_SYSTEM);
    ASSERT_NE(cls, nullptr);
    saved = cls->ops;
    test_ops = *saved;
    test_ops.verb[V_VERB_GET] = oversize_get;
    cls->ops = &test_ops;
    bound = vti_grpc_bound(carrier_rx(VTI_LINK_REMOTE, VTI_CARRIER_KIND_H2));
    ASSERT_NE(bound, nullptr);
    tx = dial(VTI_CARRIER_KIND_H2, bound);
    ASSERT_NE(tx, nullptr);
    std::memset(buf, 'x', sizeof(buf));
    attr.id = VI_SYSTEM_ATTR_RELEASE_COMMIT;
    attr.value.text.buf = buf;
    attr.value.text.len = sizeof(buf);
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    msg.class_id = V_CLASS_SYSTEM;
    msg.verb = V_VERB_GET;
    msg.major = VII_SYSTEM_MAJOR;
    msg.minor = VII_SYSTEM_MINOR;
    msg.msg = &vim;
    EXPECT_EQ(vti_call(tx, &msg), V_STATUS_BUFFER_OVERFLOW);
    EXPECT_EQ(status, V_STATUS_BUFFER_OVERFLOW);
    std::memset(room, 0, sizeof(room));
    attr.value.text.buf = room;
    attr.value.text.len = sizeof(room);
    status = V_STATUS_FAILURE;
    EXPECT_EQ(vti_call(tx, &msg), V_STATUS_SUCCESS);
    EXPECT_EQ(status, V_STATUS_SUCCESS);
    EXPECT_EQ(attr.value.text.len, 40u);
    vti_close(tx);
    cls->ops = saved;
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(GrpcCarrier, DialNobodyIsOffline)
{
    vti_desc_t *tx;

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    tx = vti_open(VTI_LINK_REMOTE, VTI_CARRIER_KIND_H2);
    ASSERT_NE(tx, nullptr);
    EXPECT_EQ(vti_connect(tx, "127.0.0.1:1"), V_STATUS_OFFLINE);
    vti_close(tx);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(GrpcCarrier, NonLoopbackRefused)
{
    std::string path = std::string(VEDAM_INIT_SAMPLES) + "/nonloopback.yaml";
    vint32_t h2;
    vint32_t connect;

    ASSERT_EQ(vedam_init(path.c_str()), V_STATUS_SUCCESS);
    h2 = vti_link_find(&vedam_node()->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_H2);
    connect = vti_link_find(&vedam_node()->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_CONNECT);
    ASSERT_GE(h2, 0);
    EXPECT_EQ(vedam_node()->link[VTI_LINK_REMOTE].carrier[h2]->opened, 0);
    ASSERT_GE(connect, 0);
    EXPECT_EQ(vedam_node()->link[VTI_LINK_REMOTE].carrier[connect]->opened, 1);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(GrpcModule, MissingModuleKeepsInit)
{
    const char *saved;
    std::string keep;
    vint32_t h2;
    vint32_t grpc_uds;
    vint32_t connect;
    vti_desc_t *tx;

    saved = std::getenv("VEDAM_GRPC_MODULE");
    if (saved != nullptr) {
        keep = saved;
    }
    ASSERT_EQ(setenv("VEDAM_GRPC_MODULE", "/nonexistent/libvedam_grpc.so", 1), 0);
    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    h2 = vti_link_find(&vedam_node()->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_H2);
    grpc_uds = vti_link_find(&vedam_node()->link[VTI_LINK_IPC], VTI_CARRIER_KIND_GRPC_UDS);
    connect = vti_link_find(&vedam_node()->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_CONNECT);
    ASSERT_GE(h2, 0);
    ASSERT_GE(grpc_uds, 0);
    EXPECT_EQ(vedam_node()->link[VTI_LINK_REMOTE].carrier[h2]->opened, 0);
    EXPECT_EQ(vedam_node()->link[VTI_LINK_IPC].carrier[grpc_uds]->opened, 0);
    EXPECT_EQ(vedam_node()->link[VTI_LINK_IPC].carrier[0]->opened, 1);
    ASSERT_GE(connect, 0);
    EXPECT_EQ(vedam_node()->link[VTI_LINK_REMOTE].carrier[connect]->opened, 1);
    tx = vti_open(VTI_LINK_REMOTE, VTI_CARRIER_KIND_H2);
    ASSERT_NE(tx, nullptr);
    EXPECT_NE(vti_call(tx, nullptr), V_STATUS_SUCCESS);
    vti_close(tx);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
    if (keep.empty()) {
        unsetenv("VEDAM_GRPC_MODULE");
    } else {
        setenv("VEDAM_GRPC_MODULE", keep.c_str(), 1);
    }
}

namespace
{

std::atomic<int> hold_release{0};
std::atomic<int> hold_entered{0};
vii_body_fn hold_saved = nullptr;

extern "C" v_status_t hold_get(vuint32_t major, vuint32_t minor, vi_msg_t *msg, struct vii_row *row)
{
    hold_entered.store(1);
    while (hold_release.load() == 0) {
        usleep(1000);
    }
    return hold_saved(major, minor, msg, row);
}

v_status_t call_verb(vti_desc_t *tx, v_class_id_t id, v_verb_t verb, vuint32_t major,
                     vuint32_t minor, v_attr_id_t attr_id, const void *key, vuint32_t key_len,
                     vint32_t *value)
{
    v_attr_t attr = {};
    v_status_t status = V_STATUS_FAILURE;
    vi_msg_t vim = {};
    vii_msg_t msg = {};
    v_status_t st;

    attr.id = attr_id;
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    vim.key = key;
    vim.key_len = key_len;
    if (tx == nullptr) {
        if (id == V_CLASS_SYSTEM && verb == V_VERB_GET) {
            st = vi_system_get(&vim);
        } else if (id == V_CLASS_SYSTEM && verb == V_VERB_SUBSCRIBE) {
            st = vi_system_subscribe(&vim);
        } else if (id == V_CLASS_SYSTEM && verb == V_VERB_UNSUBSCRIBE) {
            st = vi_system_unsubscribe(&vim);
        } else if (id == V_CLASS_IDENTITY && verb == V_VERB_GET) {
            st = vi_identity_get(&vim);
        } else if (id == V_CLASS_IDENTITY && verb == V_VERB_SUBSCRIBE) {
            st = vi_identity_subscribe(&vim);
        } else if (id == V_CLASS_IDENTITY && verb == V_VERB_UNSUBSCRIBE) {
            st = vi_identity_unsubscribe(&vim);
        } else {
            st = V_STATUS_NOT_IMPLEMENTED;
        }
    } else {
        msg.class_id = id;
        msg.origin = V_ORIGIN_EXTERNAL;
        msg.verb = verb;
        msg.major = major;
        msg.minor = minor;
        msg.msg = &vim;
        st = vti_call(tx, &msg);
    }
    if (value != nullptr) {
        *value = attr.value.s32;
    }
    return st;
}

} // namespace

TEST(GrpcCarrier, SystemAndIdentityGet)
{
    vint32_t local = 0;
    vint32_t remote = 0;
    const char *bound;
    vti_desc_t *tx;
    const char key[] = "id-a";
    v_status_t local_id;
    v_status_t remote_id;

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    ASSERT_EQ(call_verb(nullptr, V_CLASS_SYSTEM, V_VERB_GET, VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR,
                        VI_SYSTEM_ATTR_NODE_PROFILE, nullptr, 0, &local),
              V_STATUS_SUCCESS);
    bound = vti_grpc_bound(carrier_rx(VTI_LINK_REMOTE, VTI_CARRIER_KIND_H2));
    ASSERT_NE(bound, nullptr);
    tx = dial(VTI_CARRIER_KIND_H2, bound);
    ASSERT_NE(tx, nullptr);
    ASSERT_EQ(call_verb(tx, V_CLASS_SYSTEM, V_VERB_GET, VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR,
                        VI_SYSTEM_ATTR_NODE_PROFILE, nullptr, 0, &remote),
              V_STATUS_SUCCESS);
    EXPECT_EQ(remote, local);
    local_id = call_verb(nullptr, V_CLASS_IDENTITY, V_VERB_GET, VII_IDENTITY_MAJOR,
                         VII_IDENTITY_MINOR, VI_IDENTITY_ATTR_KIND, key, sizeof(key) - 1, nullptr);
    remote_id = call_verb(tx, V_CLASS_IDENTITY, V_VERB_GET, VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                          VI_IDENTITY_ATTR_KIND, key, sizeof(key) - 1, nullptr);
    EXPECT_EQ(remote_id, local_id);
    EXPECT_EQ(local_id, V_STATUS_ITEM_NOT_FOUND);
    vti_close(tx);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(GrpcCarrier, SubscribeMatchesLocal)
{
    const vti_carrier_kind_t kinds[] = {VTI_CARRIER_KIND_H2, VTI_CARRIER_KIND_GRPC_UDS};
    const v_verb_t verbs[] = {V_VERB_SUBSCRIBE, V_VERB_UNSUBSCRIBE};
    const char key[] = "id-b";
    unsigned i;
    unsigned j;

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    for (i = 0; i < 2; i++) {
        int link = kinds[i] == VTI_CARRIER_KIND_H2 ? VTI_LINK_REMOTE : VTI_LINK_IPC;
        const char *bound = vti_grpc_bound(carrier_rx(link, kinds[i]));
        vti_desc_t *tx;

        ASSERT_NE(bound, nullptr);
        tx = dial(kinds[i], bound);
        ASSERT_NE(tx, nullptr);
        for (j = 0; j < 2; j++) {
            v_status_t local;
            v_status_t remote;

            local = call_verb(nullptr, V_CLASS_SYSTEM, verbs[j], VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR,
                              VI_SYSTEM_ATTR_PROTOCOL_VERSION, nullptr, 0, nullptr);
            remote = call_verb(tx, V_CLASS_SYSTEM, verbs[j], VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR,
                               VI_SYSTEM_ATTR_PROTOCOL_VERSION, nullptr, 0, nullptr);
            EXPECT_EQ(remote, local);
            EXPECT_EQ(local, V_STATUS_SUCCESS);
            local = call_verb(nullptr, V_CLASS_IDENTITY, verbs[j], VII_IDENTITY_MAJOR,
                              VII_IDENTITY_MINOR, VI_IDENTITY_ATTR_STATE, key, sizeof(key) - 1,
                              nullptr);
            remote =
                call_verb(tx, V_CLASS_IDENTITY, verbs[j], VII_IDENTITY_MAJOR, VII_IDENTITY_MINOR,
                          VI_IDENTITY_ATTR_STATE, key, sizeof(key) - 1, nullptr);
            EXPECT_EQ(remote, local);
            EXPECT_NE(local, V_STATUS_SUCCESS);
        }
        vti_close(tx);
    }
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(GrpcCarrier, SecondCallWhileBusy)
{
    struct vii_class *cls;
    const struct vii_class_ops *saved;
    struct vii_class_ops test_ops;
    const char *bound;
    vti_desc_t *tx;
    std::atomic<v_status_t> first{V_STATUS_FAILURE};
    vint32_t ignored = 0;

    hold_release.store(0);
    hold_entered.store(0);
    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    cls = vii_class_get(vedam_node(), V_CLASS_SYSTEM);
    ASSERT_NE(cls, nullptr);
    saved = cls->ops;
    hold_saved = saved->verb[V_VERB_GET];
    test_ops = *saved;
    test_ops.verb[V_VERB_GET] = hold_get;
    cls->ops = &test_ops;
    bound = vti_grpc_bound(carrier_rx(VTI_LINK_REMOTE, VTI_CARRIER_KIND_H2));
    ASSERT_NE(bound, nullptr);
    tx = dial(VTI_CARRIER_KIND_H2, bound);
    ASSERT_NE(tx, nullptr);
    std::thread worker([&] {
        first.store(call_verb(tx, V_CLASS_SYSTEM, V_VERB_GET, VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR,
                              VI_SYSTEM_ATTR_NODE_PROFILE, nullptr, 0, &ignored));
    });
    for (int i = 0; i < 3000 && hold_entered.load() == 0; i++) {
        usleep(1000);
    }
    if (hold_entered.load() == 0) {
        hold_release.store(1);
        worker.join();
        cls->ops = saved;
        vti_close(tx);
        vedam_deinit();
        FAIL() << "the first call did not reach the verb";
    }
    EXPECT_EQ(call_verb(tx, V_CLASS_SYSTEM, V_VERB_GET, VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR,
                        VI_SYSTEM_ATTR_NODE_PROFILE, nullptr, 0, nullptr),
              V_STATUS_OBJECT_IN_USE);
    hold_release.store(1);
    worker.join();
    EXPECT_EQ(first.load(), V_STATUS_SUCCESS);
    EXPECT_EQ(call_verb(tx, V_CLASS_SYSTEM, V_VERB_GET, VII_SYSTEM_MAJOR, VII_SYSTEM_MINOR,
                        VI_SYSTEM_ATTR_NODE_PROFILE, nullptr, 0, nullptr),
              V_STATUS_SUCCESS);
    vti_close(tx);
    cls->ops = saved;
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}
