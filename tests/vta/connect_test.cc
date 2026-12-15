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

const char *connect_address(void)
{
    vint32_t slot;
    vti_desc_t *rx;

    slot = vti_link_find(&vedam_node()->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_CONNECT);
    if (slot < 0) {
        return nullptr;
    }
    rx = vedam_node()->link[VTI_LINK_REMOTE].carrier[slot]->rx;
    return vti_connect_bound(rx);
}

bool write_get(const std::string &path)
{
    v_attr_t attr = {};
    v_status_t status = V_STATUS_FAILURE;
    vi_msg_t vim = {};
    vii_msg_t msg = {};
    vti_codec_ws_t *ws;
    uint8_t raw[256];
    size_t raw_len = 0;
    std::ofstream out;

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
        return false;
    }
    if (vti_codec_encode(&msg, V_STATUS_SUCCESS, 0, raw, sizeof(raw), &raw_len, ws) !=
        V_STATUS_SUCCESS) {
        vti_codec_ws_destroy(ws);
        return false;
    }
    vti_codec_ws_destroy(ws);
    out.open(path, std::ios::binary);
    out.write(reinterpret_cast<char *>(raw), static_cast<std::streamsize>(raw_len));
    return out.good();
}

int run_curl(const std::vector<std::string> &args, std::string *output)
{
    std::vector<char *> argv;
    pid_t pid = 0;
    int status = 0;
    int pipes[2];
    char buf[256];
    ssize_t n;

    if (pipe(pipes) != 0) {
        return -1;
    }
    argv.push_back(const_cast<char *>("curl"));
    for (const auto &arg : args) {
        argv.push_back(const_cast<char *>(arg.c_str()));
    }
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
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

std::string url_for(const char *bound, const char *path)
{
    return std::string("http://") + bound + path;
}

} // namespace

TEST(ConnectCarrier, H2cGetMatchesLocal)
{
    vint32_t local = 0;
    v_attr_t attr = {};
    v_status_t status = V_STATUS_FAILURE;
    vi_msg_t vim = {};
    const char *bound;
    std::string code;
    std::string req = "/tmp/vedam-connect-req";
    std::string resp = "/tmp/vedam-connect-resp";
    uint8_t raw[256];
    size_t raw_len = 0;
    vti_codec_ws_t *ws;
    vii_msg_t msg = {};
    v_status_t overall = V_STATUS_FAILURE;

    if (!have_program("curl")) {
        GTEST_SKIP() << "curl is not on PATH";
    }
    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    attr.id = VI_SYSTEM_ATTR_NODE_PROFILE;
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    ASSERT_EQ(vi_system_get(&vim), V_STATUS_SUCCESS);
    local = attr.value.s32;
    bound = connect_address();
    ASSERT_NE(bound, nullptr);
    ASSERT_TRUE(write_get(req));
    ASSERT_EQ(run_curl({"-sS", "--http2-prior-knowledge", "-X", "POST", "-H",
                        "content-type: application/proto", "-H", "connect-protocol-version: 1",
                        "--data-binary", "@" + req, "-o", resp, "-w", "%{http_code}",
                        url_for(bound, "/vedam.system.v1.SystemService/Get")},
                       &code),
              0);
    EXPECT_NE(code.find("200"), std::string::npos);
    {
        std::ifstream in(resp, std::ios::binary);
        in.read(reinterpret_cast<char *>(raw), sizeof(raw));
        raw_len = static_cast<size_t>(in.gcount());
    }
    ws = vti_codec_ws_create();
    ASSERT_NE(ws, nullptr);
    std::memset(&attr, 0, sizeof(attr));
    std::memset(&vim, 0, sizeof(vim));
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    msg.class_id = V_CLASS_SYSTEM;
    msg.verb = V_VERB_GET;
    msg.major = VII_SYSTEM_MAJOR;
    msg.minor = VII_SYSTEM_MINOR;
    msg.msg = &vim;
    ASSERT_EQ(vti_codec_decode(raw, raw_len, &msg, &overall, ws, nullptr), V_STATUS_SUCCESS);
    EXPECT_EQ(overall, V_STATUS_SUCCESS);
    EXPECT_EQ(attr.id, static_cast<v_attr_id_t>(VI_SYSTEM_ATTR_NODE_PROFILE));
    EXPECT_EQ(attr.value.s32, local);
    vti_codec_ws_destroy(ws);
    std::remove(req.c_str());
    std::remove(resp.c_str());
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(ConnectCarrier, UnknownPath501)
{
    const char *bound;
    std::string body;
    std::string empty = "/tmp/vedam-connect-empty";

    if (!have_program("curl")) {
        GTEST_SKIP() << "curl is not on PATH";
    }
    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    bound = connect_address();
    ASSERT_NE(bound, nullptr);
    {
        std::ofstream out(empty, std::ios::binary);
    }
    ASSERT_EQ(run_curl({"-sS", "--http2-prior-knowledge", "-X", "POST", "-H",
                        "content-type: application/proto", "-H", "connect-protocol-version: 1",
                        "--data-binary", "@" + empty, "-w", "\n%{http_code}", url_for(bound, "/x")},
                       &body),
              0);
    EXPECT_NE(body.find("501"), std::string::npos);
    EXPECT_NE(body.find("{\"code\":\"unimplemented\"}"), std::string::npos);
    std::remove(empty.c_str());
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(ConnectCarrier, JsonIs415)
{
    const char *bound;
    std::string body;

    if (!have_program("curl")) {
        GTEST_SKIP() << "curl is not on PATH";
    }
    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    bound = connect_address();
    ASSERT_NE(bound, nullptr);
    ASSERT_EQ(run_curl({"-sS", "--http2-prior-knowledge", "-D", "-", "-o", "/dev/null", "-X",
                        "POST", "-H", "content-type: application/json", "--data-binary", "{}",
                        url_for(bound, "/vedam.system.v1.SystemService/Get")},
                       &body),
              0);
    EXPECT_NE(body.find("415"), std::string::npos);
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(ConnectCarrier, OversizeIs429)
{
    const char *bound;
    std::string body;
    std::string big = "/tmp/vedam-connect-big";

    if (!have_program("curl")) {
        GTEST_SKIP() << "curl is not on PATH";
    }
    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    bound = connect_address();
    ASSERT_NE(bound, nullptr);
    {
        std::ofstream out(big, std::ios::binary);
        std::string bytes(9000, 'a');
        out << bytes;
    }
    ASSERT_EQ(
        run_curl({"-sS", "--http2-prior-knowledge", "-D", "-", "-o", "/dev/null", "-X", "POST",
                  "-H", "content-type: application/proto", "-H", "connect-protocol-version: 1",
                  "--data-binary", "@" + big, url_for(bound, "/vedam.system.v1.SystemService/Get")},
                 &body),
        0);
    EXPECT_NE(body.find("429"), std::string::npos);
    std::remove(big.c_str());
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(ConnectCarrier, TwoStreamsOneConnection)
{
    const char *bound;
    std::string code;
    std::string req = "/tmp/vedam-connect-req2";
    std::string a = "/tmp/vedam-connect-a";
    std::string b = "/tmp/vedam-connect-b";

    if (!have_program("curl")) {
        GTEST_SKIP() << "curl is not on PATH";
    }
    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    bound = connect_address();
    ASSERT_NE(bound, nullptr);
    ASSERT_TRUE(write_get(req));
    ASSERT_EQ(run_curl({"-sS", "--http2-prior-knowledge", "-X", "POST", "-H",
                        "content-type: application/proto", "-H", "connect-protocol-version: 1",
                        "--data-binary", "@" + req, "-o", a, "-o", b, "-w", "%{http_code}\n",
                        url_for(bound, "/vedam.system.v1.SystemService/Get"),
                        url_for(bound, "/vedam.system.v1.SystemService/Get")},
                       &code),
              0);
    auto first = code.find("200");
    auto second = first == std::string::npos ? first : code.find("200", first + 3);
    EXPECT_NE(first, std::string::npos) << code;
    EXPECT_NE(second, std::string::npos) << code;
    std::remove(req.c_str());
    std::remove(a.c_str());
    std::remove(b.c_str());
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

bool read_http(int fd, std::string *head, std::string *body)
{
    char buf[256];
    std::string raw;
    ssize_t n;
    size_t mark;
    size_t length = 0;
    const char *cl;

    while ((mark = raw.find("\r\n\r\n")) == std::string::npos) {
        n = read(fd, buf, sizeof(buf));
        if (n <= 0) {
            return false;
        }
        raw.append(buf, static_cast<size_t>(n));
    }
    *head = raw.substr(0, mark);
    *body = raw.substr(mark + 4);
    cl = std::strstr(head->c_str(), "content-length:");
    if (cl != nullptr) {
        length =
            static_cast<size_t>(std::strtoul(cl + std::strlen("content-length:"), nullptr, 10));
    }
    while (body->size() < length) {
        n = read(fd, buf, sizeof(buf));
        if (n <= 0) {
            return false;
        }
        body->append(buf, static_cast<size_t>(n));
    }
    if (body->size() > length) {
        body->resize(length);
    }
    return true;
}

bool decode_profile(const std::string &body, vint32_t *profile)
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
    if (vti_codec_decode(reinterpret_cast<const uint8_t *>(body.data()), body.size(), &msg,
                         &overall, ws, nullptr) != V_STATUS_SUCCESS) {
        vti_codec_ws_destroy(ws);
        return false;
    }
    vti_codec_ws_destroy(ws);
    if (overall != V_STATUS_SUCCESS ||
        attr.id != static_cast<v_attr_id_t>(VI_SYSTEM_ATTR_NODE_PROFILE)) {
        return false;
    }
    *profile = attr.value.s32;
    return true;
}

TEST(ConnectCarrier, Http11GetMatchesLocal)
{
    vint32_t local = 0;
    v_attr_t attr = {};
    v_status_t status = V_STATUS_FAILURE;
    vi_msg_t vim = {};
    const char *bound;
    const char *colon;
    unsigned long port;
    int fd;
    struct sockaddr_in addr;
    struct timeval tv;
    std::string req_path = "/tmp/vedam-h1-req";
    std::ifstream in;
    std::string payload;
    std::string head;
    std::string body;
    vint32_t remote = 0;
    char request[512];
    int n;
    int i;

    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    attr.id = VI_SYSTEM_ATTR_NODE_PROFILE;
    vim.attr_count = 1;
    vim.attr_list = &attr;
    vim.status_list = &status;
    ASSERT_EQ(vi_system_get(&vim), V_STATUS_SUCCESS);
    local = attr.value.s32;
    bound = connect_address();
    ASSERT_NE(bound, nullptr);
    ASSERT_TRUE(write_get(req_path));
    in.open(req_path, std::ios::binary);
    payload.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    in.close();
    colon = std::strrchr(bound, ':');
    ASSERT_NE(colon, nullptr);
    port = std::strtoul(colon + 1, nullptr, 10);
    fd = socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_GE(fd, 0);
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    ASSERT_EQ(connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)), 0);
    for (i = 0; i < 2; i++) {
        const char *connection = i == 0 ? "keep-alive" : "close";

        n = std::snprintf(request, sizeof(request),
                          "POST /vedam.system.v1.SystemService/Get HTTP/1.1\r\n"
                          "Host: 127.0.0.1\r\n"
                          "content-type: application/proto\r\n"
                          "connect-protocol-version: 1\r\n"
                          "content-length: %zu\r\n"
                          "connection: %s\r\n"
                          "\r\n",
                          payload.size(), connection);
        ASSERT_GT(n, 0);
        ASSERT_LT(static_cast<size_t>(n), sizeof(request));
        ASSERT_EQ(write(fd, request, static_cast<size_t>(n)), static_cast<ssize_t>(n));
        ASSERT_EQ(write(fd, payload.data(), payload.size()), static_cast<ssize_t>(payload.size()));
        ASSERT_TRUE(read_http(fd, &head, &body)) << head;
        EXPECT_NE(head.find("200"), std::string::npos) << head;
        ASSERT_TRUE(decode_profile(body, &remote)) << body.size();
        EXPECT_EQ(remote, local);
    }
    close(fd);
    std::remove(req_path.c_str());
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(ConnectCarrier, GetIs405)
{
    const char *bound;
    std::string headers;

    if (!have_program("curl")) {
        GTEST_SKIP() << "curl is not on PATH";
    }
    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    bound = connect_address();
    ASSERT_NE(bound, nullptr);
    ASSERT_EQ(run_curl({"-sS", "--http2-prior-knowledge", "-D", "-", "-o", "/dev/null", "-X", "GET",
                        url_for(bound, "/vedam.system.v1.SystemService/Get")},
                       &headers),
              0);
    EXPECT_NE(headers.find("405"), std::string::npos) << headers;
    EXPECT_NE(headers.find("allow: POST"), std::string::npos) << headers;
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(ConnectCarrier, BadVersionIs400)
{
    const char *bound;
    std::string body;

    if (!have_program("curl")) {
        GTEST_SKIP() << "curl is not on PATH";
    }
    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    bound = connect_address();
    ASSERT_NE(bound, nullptr);
    ASSERT_EQ(run_curl({"-sS", "--http2-prior-knowledge", "-D", "-", "-X", "POST", "-H",
                        "content-type: application/proto", "-H", "connect-protocol-version: 2",
                        "--data-binary", "", url_for(bound, "/vedam.system.v1.SystemService/Get")},
                       &body),
              0);
    EXPECT_NE(body.find("400"), std::string::npos) << body;
    EXPECT_NE(body.find("invalid_argument"), std::string::npos) << body;
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}

TEST(ConnectCarrier, BadEncodingIs501)
{
    const char *bound;
    std::string body;

    if (!have_program("curl")) {
        GTEST_SKIP() << "curl is not on PATH";
    }
    ASSERT_EQ(vedam_init(NULL), V_STATUS_SUCCESS);
    bound = connect_address();
    ASSERT_NE(bound, nullptr);
    ASSERT_EQ(run_curl({"-sS", "--http2-prior-knowledge", "-D", "-", "-X", "POST", "-H",
                        "content-type: application/proto", "-H", "connect-protocol-version: 1",
                        "-H", "content-encoding: gzip", "--data-binary", "",
                        url_for(bound, "/vedam.system.v1.SystemService/Get")},
                       &body),
              0);
    EXPECT_NE(body.find("501"), std::string::npos) << body;
    EXPECT_NE(body.find("unimplemented"), std::string::npos) << body;
    EXPECT_NE(body.find("accept-encoding: identity"), std::string::npos) << body;
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);
}
