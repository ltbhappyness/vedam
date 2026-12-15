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
#include "h3_client.h"
#include "vii/class/system.h"
#include "vti/codec.h"
#include "vti/connect.h"
#include "vti/link.h"
#include "vti/vti.h"
}

#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <netinet/in.h>
#include <spawn.h>
#include <string>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

extern char **environ;

namespace
{

bool have_program(const char *name)
{
    std::string cmd = std::string("command -v ") + name + " >/dev/null 2>&1";
    return std::system(cmd.c_str()) == 0;
}

bool make_cert(const std::string &dir)
{
    std::string cmd = "openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes "
                      "-days 1 -subj /CN=127.0.0.1 -addext subjectAltName=IP:127.0.0.1 "
                      "-keyout " +
                      dir + "/key.pem -out " + dir + "/cert.pem >/dev/null 2>&1";
    return std::system(cmd.c_str()) == 0;
}

std::string encode_get(void)
{
    v_attr_t attr = {};
    v_status_t status = V_STATUS_FAILURE;
    vi_msg_t vim = {};
    vii_msg_t msg = {};
    vti_codec_ws_t *ws;
    uint8_t raw[256];
    size_t raw_len = 0;

    attr.id = VI_SYSTEM_ATTR_NODE_PROFILE;
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    msg.class_id = V_CLASS_SYSTEM;
    msg.verb = V_VERB_GET;
    msg.major = VII_SYSTEM_MAJOR;
    msg.minor = VII_SYSTEM_MINOR;
    msg.msg = &vim;
    ws = vti_codec_ws_create();
    if (ws == nullptr) {
        return {};
    }
    if (vti_codec_encode(&msg, V_STATUS_SUCCESS, 0, raw, sizeof(raw), &raw_len, ws) !=
        V_STATUS_SUCCESS) {
        vti_codec_ws_destroy(ws);
        return {};
    }
    vti_codec_ws_destroy(ws);
    return std::string(reinterpret_cast<char *>(raw), raw_len);
}

bool decode_profile(const unsigned char *body, size_t len, vint32_t *profile)
{
    v_attr_t attr = {};
    v_status_t status = V_STATUS_FAILURE;
    vi_msg_t vim = {};
    vii_msg_t msg = {};
    vti_codec_ws_t *ws;
    v_status_t overall = V_STATUS_FAILURE;

    ws = vti_codec_ws_create();
    if (ws == nullptr) {
        return false;
    }
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    msg.class_id = V_CLASS_SYSTEM;
    msg.verb = V_VERB_GET;
    msg.major = VII_SYSTEM_MAJOR;
    msg.minor = VII_SYSTEM_MINOR;
    msg.msg = &vim;
    if (vti_codec_decode(body, len, &msg, &overall, ws, nullptr) != V_STATUS_SUCCESS ||
        overall != V_STATUS_SUCCESS) {
        vti_codec_ws_destroy(ws);
        return false;
    }
    vti_codec_ws_destroy(ws);
    *profile = attr.value.s32;
    return attr.id == static_cast<v_attr_id_t>(VI_SYSTEM_ATTR_NODE_PROFILE);
}

const char *bound_of(vti_carrier_kind_t kind)
{
    vint32_t slot;
    vti_desc_t *rx;

    slot = vti_link_find(&vedam_node()->link[VTI_LINK_REMOTE], kind);
    if (slot < 0 || vedam_node()->link[VTI_LINK_REMOTE].carrier[slot]->opened == 0) {
        return nullptr;
    }
    rx = vedam_node()->link[VTI_LINK_REMOTE].carrier[slot]->rx;
    if (kind == VTI_CARRIER_KIND_H3) {
        return vti_h3_bound(rx);
    }
    return vti_connect_bound(rx);
}

int run_curl(const std::vector<std::string> &args, std::string *output)
{
    std::vector<char *> argv;
    pid_t pid = 0;
    int status = 0;
    int pipes[2];
    char buf[256];
    ssize_t n;
    posix_spawn_file_actions_t actions;

    if (pipe(pipes) != 0) {
        return -1;
    }
    argv.push_back(const_cast<char *>("curl"));
    for (const auto &arg : args) {
        argv.push_back(const_cast<char *>(arg.c_str()));
    }
    argv.push_back(nullptr);
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, pipes[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&actions, pipes[0]);
    if (posix_spawnp(&pid, "curl", &actions, nullptr, argv.data(), environ) != 0) {
        posix_spawn_file_actions_destroy(&actions);
        close(pipes[0]);
        close(pipes[1]);
        return -1;
    }
    posix_spawn_file_actions_destroy(&actions);
    close(pipes[1]);
    output->clear();
    while ((n = read(pipes[0], buf, sizeof(buf))) > 0) {
        output->append(buf, static_cast<size_t>(n));
    }
    close(pipes[0]);
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status)) {
        return -1;
    }
    return WEXITSTATUS(status);
}

} // namespace

TEST(ConnectH3, GetMatchesLocalAndHttp2StaysUp)
{
    std::string dir = "/tmp/vedam-h3-cert";
    std::string init = dir + "/init.yaml";
    std::string payload;
    std::string req = dir + "/req";
    const char *h3;
    const char *h2;
    const char *colon;
    unsigned long port;
    unsigned char reply[256];
    size_t reply_len = 0;
    int http_status = 0;
    vint32_t local = 0;
    vint32_t remote = 0;
    v_attr_t attr = {};
    v_status_t status = V_STATUS_FAILURE;
    vi_msg_t vim = {};
    std::string code;

    if (!have_program("openssl")) {
        GTEST_SKIP() << "openssl is not on PATH";
    }
    ASSERT_EQ(std::system(("mkdir -p " + dir).c_str()), 0);
    ASSERT_TRUE(make_cert(dir));
    {
        std::ofstream out(init);
        out << "tls:\n  cert: \"" << dir << "/cert.pem\"\n  key: \"" << dir << "/key.pem\"\n";
    }
    ASSERT_EQ(vedam_init(init.c_str()), V_STATUS_SUCCESS);
    attr.id = VI_SYSTEM_ATTR_NODE_PROFILE;
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    ASSERT_EQ(vi_system_get(&vim), V_STATUS_SUCCESS);
    local = attr.value.s32;
    h3 = bound_of(VTI_CARRIER_KIND_H3);
    h2 = bound_of(VTI_CARRIER_KIND_CONNECT);
    ASSERT_NE(h3, nullptr);
    ASSERT_NE(h2, nullptr);
    colon = std::strrchr(h3, ':');
    ASSERT_NE(colon, nullptr);
    port = std::strtoul(colon + 1, nullptr, 10);
    payload = encode_get();
    ASSERT_FALSE(payload.empty());
    ASSERT_EQ(h3_post("127.0.0.1", static_cast<unsigned>(port),
                      "/vedam.system.v1.SystemService/Get",
                      reinterpret_cast<const unsigned char *>(payload.data()), payload.size(),
                      (dir + "/cert.pem").c_str(), &http_status, reply, sizeof(reply), &reply_len),
              0);
    EXPECT_EQ(http_status, 200);
    ASSERT_TRUE(decode_profile(reply, reply_len, &remote));
    EXPECT_EQ(remote, local);
    if (have_program("curl")) {
        std::ofstream out(req, std::ios::binary);
        out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
        out.close();
        ASSERT_EQ(run_curl({"-sk", "--http2", "-o", "/dev/null", "-w", "%{http_code}", "-X", "POST",
                            "-H", "content-type: application/proto", "-H",
                            "connect-protocol-version: 1", "--data-binary", "@" + req,
                            std::string("https://") + h2 + "/vedam.system.v1.SystemService/Get"},
                           &code),
                  0);
        EXPECT_NE(code.find("200"), std::string::npos) << code;
    }
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(ConnectH3, BindFailureKeepsInit)
{
    std::string dir = "/tmp/vedam-h3-bind";
    std::string init = dir + "/init.yaml";
    int fd;
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    unsigned port;
    vint32_t slot;

    if (!have_program("openssl")) {
        GTEST_SKIP() << "openssl is not on PATH";
    }
    ASSERT_EQ(std::system(("mkdir -p " + dir).c_str()), 0);
    ASSERT_TRUE(make_cert(dir));
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_GE(fd, 0);
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    ASSERT_EQ(bind(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)), 0);
    ASSERT_EQ(getsockname(fd, reinterpret_cast<struct sockaddr *>(&addr), &len), 0);
    port = ntohs(addr.sin_port);
    {
        std::ofstream out(init);
        out << "listen:\n  h3:\n    host: 127.0.0.1\n    port: " << port << "\ntls:\n  cert: \""
            << dir << "/cert.pem\"\n  key: \"" << dir << "/key.pem\"\n";
    }
    ASSERT_EQ(vedam_init(init.c_str()), V_STATUS_SUCCESS);
    slot = vti_link_find(&vedam_node()->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_H3);
    ASSERT_GE(slot, 0);
    EXPECT_EQ(vedam_node()->link[VTI_LINK_REMOTE].carrier[slot]->opened, 0);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
    close(fd);
}
