/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
extern "C" {
#include "api/vi/class/system.h"
#include "api/vi/vedam.h"
#include "core/node.h"
#include "vii/class/system.h"
#include "vti/codec.h"
#include "vti/host.h"
#include "vti/uds.h"
#include "vti/vti.h"
}

#include <gtest/gtest.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <poll.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

extern char **environ;

namespace
{

int write_all(int fd, const uint8_t *buf, size_t len)
{
    size_t off = 0;

    while (off < len) {
        ssize_t n = send(fd, buf + off, len - off, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        off += static_cast<size_t>(n);
    }
    return 0;
}

int read_all(int fd, uint8_t *buf, size_t len)
{
    size_t off = 0;

    while (off < len) {
        ssize_t n = read(fd, buf + off, len - off);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        off += static_cast<size_t>(n);
    }
    return 0;
}

int child_system_get(void)
{
    vti_codec_ws_t *ws = nullptr;
    vii_msg_t msg;
    vi_msg_t vim;
    v_attr_t attr;
    v_status_t status = V_STATUS_FAILURE;
    v_status_t overall = V_STATUS_FAILURE;
    uint8_t raw[256];
    uint8_t frame[512];
    uint8_t reply[512];
    char path[108];
    struct sockaddr_un addr;
    struct timeval tv;
    size_t raw_len = 0;
    size_t frame_len = 0;
    size_t reply_len = 0;
    vuint32_t body = 0;
    int fd = -1;
    v_status_t st;

    std::memset(&msg, 0, sizeof(msg));
    std::memset(&vim, 0, sizeof(vim));
    std::memset(&attr, 0, sizeof(attr));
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

    ws = vti_codec_ws_create();
    if (ws == nullptr) {
        return 1;
    }
    st = vti_codec_encode(&msg, V_STATUS_SUCCESS, 0, raw, sizeof(raw), &raw_len, ws);
    if (st != V_STATUS_SUCCESS || raw_len + 22 > sizeof(frame)) {
        vti_codec_ws_destroy(ws);
        return 1;
    }
    std::memcpy(frame, vi_system_uuid, 16);
    frame[16] = static_cast<uint8_t>(V_VERB_GET);
    std::memcpy(frame + 22, raw, raw_len);
    if (vti_codec_grpc_frame(frame + 17, sizeof(frame) - 17, raw_len, &frame_len) !=
        V_STATUS_SUCCESS) {
        vti_codec_ws_destroy(ws);
        return 1;
    }
    frame_len += 17;
    if (vti_uds_path(path, sizeof(path)) != 0 || std::strlen(path) >= sizeof(addr.sun_path)) {
        vti_codec_ws_destroy(ws);
        return 1;
    }

    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        vti_codec_ws_destroy(ws);
        return 1;
    }
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    std::memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path, std::strlen(path) + 1);
    if (connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0) {
        close(fd);
        vti_codec_ws_destroy(ws);
        return 1;
    }
    if (write_all(fd, frame, frame_len) != 0 || read_all(fd, reply, 22) != 0) {
        close(fd);
        vti_codec_ws_destroy(ws);
        return 1;
    }
    body = (static_cast<vuint32_t>(reply[18]) << 24) | (static_cast<vuint32_t>(reply[19]) << 16) |
           (static_cast<vuint32_t>(reply[20]) << 8) | reply[21];
    if (reply[17] != 0 || body > sizeof(raw) || (body > 0 && read_all(fd, reply + 22, body) != 0)) {
        close(fd);
        vti_codec_ws_destroy(ws);
        return 1;
    }
    reply_len = body;
    std::memcpy(raw, reply + 22, reply_len);
    st = vti_codec_decode(raw, body, &msg, &overall, ws, nullptr);
    close(fd);
    vti_codec_ws_destroy(ws);
    if (st != V_STATUS_SUCCESS || overall != V_STATUS_SUCCESS) {
        return 1;
    }
    return 0;
}

extern "C" v_status_t host_send(const vuint8_t *frame, vuint32_t len, void *user)
{
    auto *mem = static_cast<uint8_t *>(user);
    auto *slot = reinterpret_cast<uint32_t *>(mem);
    uint8_t *bytes = mem + sizeof(uint32_t);

    if (len > 8192) {
        return V_STATUS_BUFFER_OVERFLOW;
    }
    std::memcpy(bytes, frame, len);
    *slot = len;
    return V_STATUS_SUCCESS;
}

extern "C" v_status_t host_recv(vuint8_t *frame, vuint32_t cap, vuint32_t *len, void *user)
{
    auto *mem = static_cast<uint8_t *>(user);
    uint32_t have = *reinterpret_cast<uint32_t *>(mem);
    uint8_t *bytes = mem + sizeof(uint32_t);

    if (len == nullptr || have > cap) {
        return V_STATUS_INVALID_PARAMETER;
    }
    std::memcpy(frame, bytes, have);
    *len = have;
    return V_STATUS_SUCCESS;
}

} // namespace

TEST(UdsCarrier, BasicIndex)
{
    struct vti_link *local;
    struct vti_link *ipc;

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    local = &vedam_node()->link[VTI_LINK_LOCAL];
    ipc = &vedam_node()->link[VTI_LINK_IPC];
    EXPECT_EQ(local->count, 1u);
    EXPECT_EQ(local->carrier[0]->carrier_kind, VTI_CARRIER_KIND_DIRECT);
    EXPECT_EQ(local->carrier[0]->opened, 1);
    EXPECT_LT(vti_link_find(local, VTI_CARRIER_KIND_UDS), 0);
    EXPECT_GE(ipc->count, 1u);
    EXPECT_EQ(vti_link_find(ipc, VTI_CARRIER_KIND_UDS), 0);
    EXPECT_EQ(ipc->carrier[0]->ops, &vti_uds_ops);
    EXPECT_EQ(ipc->carrier[0]->opened, 1);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(UdsCarrier, TwoProcess)
{
    char exe[4096];
    char filter[] = "--gtest_filter=UdsCarrier.TwoProcess";
    char *argv[3];
    pid_t pid = 0;
    int status = 0;
    ssize_t n;
    int rc;

    if (std::getenv("VEDAM_UDS_CHILD") != nullptr) {
        EXPECT_EQ(child_system_get(), 0);
        return;
    }

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    ASSERT_GT(n, 0);
    exe[n] = '\0';
    argv[0] = exe;
    argv[1] = filter;
    argv[2] = nullptr;
    ASSERT_EQ(setenv("VEDAM_UDS_CHILD", "1", 1), 0);
    rc = posix_spawn(&pid, exe, nullptr, nullptr, argv, environ);
    unsetenv("VEDAM_UDS_CHILD");
    ASSERT_EQ(rc, 0);
    ASSERT_EQ(waitpid(pid, &status, 0), pid);
    EXPECT_TRUE(WIFEXITED(status));
    EXPECT_EQ(WEXITSTATUS(status), 0);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(UdsFrame, BytesMatchPeerDecode)
{
    vti_codec_ws_t *ws = nullptr;
    vti_desc_t *desc = nullptr;
    vii_msg_t msg;
    vi_msg_t vim;
    v_attr_t attr;
    v_status_t status = V_STATUS_FAILURE;
    v_status_t call_st = V_STATUS_FAILURE;
    uint8_t raw[256];
    uint8_t expect[512];
    uint8_t got[512];
    char dir[] = "/tmp/vedam-byte-XXXXXX";
    char path[108];
    struct sockaddr_un addr;
    size_t raw_len = 0;
    size_t expect_len = 0;
    vuint32_t body = 0;
    int lfd = -1;
    int cfd = -1;

    std::memset(&msg, 0, sizeof(msg));
    std::memset(&vim, 0, sizeof(vim));
    std::memset(&attr, 0, sizeof(attr));
    attr.id = VI_SYSTEM_ATTR_NODE_PROFILE;
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    msg.class_id = V_CLASS_SYSTEM;
    msg.origin = V_ORIGIN_EXTERNAL;
    msg.verb = V_VERB_SET;
    msg.major = VII_SYSTEM_MAJOR;
    msg.minor = VII_SYSTEM_MINOR;
    msg.msg = &vim;

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    ws = vti_codec_ws_create();
    ASSERT_NE(ws, nullptr);
    ASSERT_EQ(vti_codec_encode(&msg, V_STATUS_SUCCESS, 0, raw, sizeof(raw), &raw_len, ws),
              V_STATUS_SUCCESS);
    ASSERT_LE(raw_len + 22, sizeof(expect));
    std::memcpy(expect, vi_system_uuid, 16);
    expect[16] = static_cast<uint8_t>(V_VERB_SET);
    std::memcpy(expect + 22, raw, raw_len);
    ASSERT_EQ(vti_codec_grpc_frame(expect + 17, sizeof(expect) - 17, raw_len, &expect_len),
              V_STATUS_SUCCESS);
    expect_len += 17;

    ASSERT_NE(mkdtemp(dir), nullptr);
    ASSERT_LT(std::snprintf(path, sizeof(path), "%s/s", dir), static_cast<int>(sizeof(path)));
    lfd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    ASSERT_GE(lfd, 0);
    std::memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path, std::strlen(path) + 1);
    ASSERT_EQ(bind(lfd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)), 0);
    ASSERT_EQ(listen(lfd, 1), 0);

    std::thread client([&] {
        desc = vti_open(VTI_LINK_IPC, VTI_CARRIER_KIND_UDS);
        if (desc == nullptr || vti_connect(desc, path) != V_STATUS_SUCCESS) {
            call_st = V_STATUS_FAILURE;
            return;
        }
        call_st = vti_call(desc, &msg);
    });
    cfd = accept(lfd, nullptr, nullptr);
    ASSERT_GE(cfd, 0);
    ASSERT_EQ(read_all(cfd, got, 22), 0);
    body = (static_cast<vuint32_t>(got[18]) << 24) | (static_cast<vuint32_t>(got[19]) << 16) |
           (static_cast<vuint32_t>(got[20]) << 8) | got[21];
    ASSERT_EQ(got[17], 0);
    ASSERT_EQ(got[16], static_cast<uint8_t>(V_VERB_SET));
    EXPECT_EQ(std::memcmp(got, vi_system_uuid, 16), 0);
    ASSERT_LE(22u + body, sizeof(got));
    if (body > 0) {
        ASSERT_EQ(read_all(cfd, got + 22, body), 0);
    }
    EXPECT_EQ(22u + body, expect_len);
    EXPECT_EQ(std::memcmp(got, expect, expect_len), 0);
    ASSERT_EQ(write_all(cfd, got, 22u + body), 0);
    client.join();
    EXPECT_EQ(call_st, V_STATUS_SUCCESS);
    vti_close(desc);
    close(cfd);
    close(lfd);
    unlink(path);
    rmdir(dir);
    vti_codec_ws_destroy(ws);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(UdsHost, BasicFrameUnchanged)
{
    alignas(uint32_t) uint8_t mem[sizeof(uint32_t) + 8192];
    vti_codec_ws_t *ws = nullptr;
    vti_desc_t *desc = nullptr;
    vii_msg_t msg;
    vi_msg_t vim;
    v_attr_t attr;
    v_status_t status = V_STATUS_FAILURE;
    uint8_t raw[256];
    uint8_t expect[512];
    size_t raw_len = 0;
    size_t expect_len = 0;
    uint32_t sent = 0;
    vint32_t slot;

    std::memset(mem, 0, sizeof(mem));
    std::memset(&msg, 0, sizeof(msg));
    std::memset(&vim, 0, sizeof(vim));
    std::memset(&attr, 0, sizeof(attr));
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

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    ASSERT_EQ(vti_host_bind(host_send, host_recv, mem), V_STATUS_SUCCESS);
    slot = vti_link_find(&vedam_node()->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_HOST);
    ASSERT_GE(slot, 0);
    EXPECT_EQ(vedam_node()->link[VTI_LINK_REMOTE].carrier[slot]->carrier_kind,
              VTI_CARRIER_KIND_HOST);
    EXPECT_EQ(vti_link_find(&vedam_node()->link[VTI_LINK_LOCAL], VTI_CARRIER_KIND_DIRECT), 0);
    EXPECT_EQ(vedam_node()->link[VTI_LINK_LOCAL].count, 1u);

    ws = vti_codec_ws_create();
    ASSERT_NE(ws, nullptr);
    ASSERT_EQ(vti_codec_encode(&msg, V_STATUS_SUCCESS, 0, raw, sizeof(raw), &raw_len, ws),
              V_STATUS_SUCCESS);
    std::memcpy(expect, vi_system_uuid, 16);
    expect[16] = static_cast<uint8_t>(V_VERB_GET);
    std::memcpy(expect + 22, raw, raw_len);
    ASSERT_EQ(vti_codec_grpc_frame(expect + 17, sizeof(expect) - 17, raw_len, &expect_len),
              V_STATUS_SUCCESS);
    expect_len += 17;

    desc = vti_open(VTI_LINK_REMOTE, VTI_CARRIER_KIND_HOST);
    ASSERT_NE(desc, nullptr);
    ASSERT_EQ(vti_connect(desc, nullptr), V_STATUS_SUCCESS);
    EXPECT_EQ(vti_call(desc, &msg), V_STATUS_SUCCESS);
    sent = *reinterpret_cast<uint32_t *>(mem);
    EXPECT_EQ(sent, static_cast<uint32_t>(expect_len));
    EXPECT_EQ(std::memcmp(mem + sizeof(uint32_t), expect, sent), 0);

    vti_close(desc);
    vti_codec_ws_destroy(ws);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

struct host_hold {
    std::atomic<int> gate;
    uint8_t bytes[8192];
    uint32_t len;
};

extern "C" v_status_t host_send_hold(const vuint8_t *frame, vuint32_t len, void *user)
{
    auto *hold = static_cast<host_hold *>(user);

    if (len > sizeof(hold->bytes)) {
        return V_STATUS_BUFFER_OVERFLOW;
    }
    std::memcpy(hold->bytes, frame, len);
    hold->len = len;
    hold->gate.store(1);
    while (hold->gate.load() == 1) {
    }
    if (std::memcmp(frame, hold->bytes, len) != 0) {
        return V_STATUS_FAILURE;
    }
    return V_STATUS_SUCCESS;
}

extern "C" v_status_t host_recv_hold(vuint8_t *frame, vuint32_t cap, vuint32_t *len, void *user)
{
    auto *hold = static_cast<host_hold *>(user);

    if (len == nullptr || hold->len > cap) {
        return V_STATUS_INVALID_PARAMETER;
    }
    std::memcpy(frame, hold->bytes, hold->len);
    *len = hold->len;
    return V_STATUS_SUCCESS;
}

TEST(UdsHost, CornerSecondCall)
{
    host_hold hold;
    vti_desc_t *desc = nullptr;
    vii_msg_t msg;
    vi_msg_t vim;
    v_attr_t attr;
    v_status_t status = V_STATUS_FAILURE;
    v_status_t first = V_STATUS_FAILURE;
    v_status_t second = V_STATUS_FAILURE;

    hold.gate.store(0);
    hold.len = 0;
    std::memset(&msg, 0, sizeof(msg));
    std::memset(&vim, 0, sizeof(vim));
    std::memset(&attr, 0, sizeof(attr));
    attr.id = VI_SYSTEM_ATTR_NODE_PROFILE;
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    msg.class_id = V_CLASS_SYSTEM;
    msg.verb = V_VERB_GET;
    msg.major = VII_SYSTEM_MAJOR;
    msg.minor = VII_SYSTEM_MINOR;
    msg.msg = &vim;

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    ASSERT_EQ(vti_host_bind(host_send_hold, host_recv_hold, &hold), V_STATUS_SUCCESS);
    desc = vti_open(VTI_LINK_REMOTE, VTI_CARRIER_KIND_HOST);
    ASSERT_NE(desc, nullptr);
    ASSERT_EQ(vti_connect(desc, nullptr), V_STATUS_SUCCESS);
    std::thread worker([&] { first = vti_call(desc, &msg); });
    for (int i = 0; i < 1000 && hold.gate.load() == 0; i++) {
        poll(nullptr, 0, 1);
    }
    ASSERT_EQ(hold.gate.load(), 1);
    second = vti_call(desc, &msg);
    EXPECT_EQ(second, V_STATUS_TRY_AGAIN);
    hold.gate.store(2);
    worker.join();
    EXPECT_EQ(first, V_STATUS_SUCCESS);
    vti_close(desc);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(UdsDispatch, SetIsNotGet)
{
    vii_msg_t msg;
    vi_msg_t vim;
    v_attr_t attr;
    v_status_t status = V_STATUS_FAILURE;
    v_status_t overall = V_STATUS_SUCCESS;
    vti_codec_ws_t *ws = nullptr;
    uint8_t raw[256];
    uint8_t frame[512];
    uint8_t reply[512];
    char path[108];
    struct sockaddr_un addr;
    struct timeval tv;
    size_t raw_len = 0;
    size_t frame_len = 0;
    vuint32_t body = 0;
    int fd = -1;

    std::memset(&msg, 0, sizeof(msg));
    std::memset(&vim, 0, sizeof(vim));
    std::memset(&attr, 0, sizeof(attr));
    attr.id = VI_SYSTEM_ATTR_NODE_PROFILE;
    attr.value.s32 = 1;
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    msg.class_id = V_CLASS_SYSTEM;
    msg.origin = V_ORIGIN_EXTERNAL;
    msg.verb = V_VERB_SET;
    msg.major = VII_SYSTEM_MAJOR;
    msg.minor = VII_SYSTEM_MINOR;
    msg.msg = &vim;

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    ws = vti_codec_ws_create();
    ASSERT_NE(ws, nullptr);
    ASSERT_EQ(vti_codec_encode(&msg, V_STATUS_SUCCESS, 0, raw, sizeof(raw), &raw_len, ws),
              V_STATUS_SUCCESS);
    std::memcpy(frame, vi_system_uuid, 16);
    frame[16] = static_cast<uint8_t>(V_VERB_SET);
    std::memcpy(frame + 22, raw, raw_len);
    ASSERT_EQ(vti_codec_grpc_frame(frame + 17, sizeof(frame) - 17, raw_len, &frame_len),
              V_STATUS_SUCCESS);
    frame_len += 17;
    ASSERT_EQ(vti_uds_path(path, sizeof(path)), 0);
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    ASSERT_GE(fd, 0);
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    std::memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    ASSERT_LT(std::strlen(path), sizeof(addr.sun_path));
    std::memcpy(addr.sun_path, path, std::strlen(path) + 1);
    ASSERT_EQ(connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)), 0);
    ASSERT_EQ(write_all(fd, frame, frame_len), 0);
    ASSERT_EQ(read_all(fd, reply, 22), 0);
    body = (static_cast<vuint32_t>(reply[18]) << 24) | (static_cast<vuint32_t>(reply[19]) << 16) |
           (static_cast<vuint32_t>(reply[20]) << 8) | reply[21];
    ASSERT_GT(body, 0u);
    ASSERT_EQ(read_all(fd, reply + 22, body), 0);
    ASSERT_EQ(vti_codec_decode(reply + 22, body, &msg, &overall, ws, nullptr), V_STATUS_SUCCESS);
    EXPECT_EQ(overall, V_STATUS_NOT_IMPLEMENTED);
    close(fd);
    vti_codec_ws_destroy(ws);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}
