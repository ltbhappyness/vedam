/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
extern "C" {
#include "api/vi/vedam.h"
#include "core/node.h"
#include "vti/grpc.h"
#include "vti/link.h"
#include "vti/vti.h"
}

#include "api/vti/vedam/system/v1/system.grpc.pb.h"
#include "api/vti/vedam/v1/types.pb.h"

#include <grpcpp/grpcpp.h>

#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <spawn.h>
#include <sstream>
#include <string>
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
                      "-days 1 -subj /CN=localhost -addext subjectAltName=IP:127.0.0.1 "
                      "-keyout " +
                      dir + "/key.pem -out " + dir + "/cert.pem >/dev/null 2>&1";
    return std::system(cmd.c_str()) == 0;
}

void write_init(const std::string &path, const std::string &cert, const std::string &key,
                const std::string &ca)
{
    std::ofstream out(path);

    out << "tls:\n  cert: \"" << cert << "\"\n  key: \"" << key << "\"\n  ca: \"" << ca << "\"\n";
}

const char *h2_bound(void)
{
    vint32_t slot;

    slot = vti_link_find(&vedam_node()->link[VTI_LINK_REMOTE], VTI_CARRIER_KIND_H2);
    if (slot < 0) {
        return nullptr;
    }
    return vti_grpc_bound(vedam_node()->link[VTI_LINK_REMOTE].carrier[slot]->rx);
}

std::shared_ptr<grpc::Channel> dial(const std::string &address, bool tls, const std::string &ca,
                                    const std::string &cert, const std::string &key)
{
    grpc::ChannelArguments args;
    std::shared_ptr<grpc::ChannelCredentials> creds;

    args.SetMaxReceiveMessageSize(8192);
    args.SetMaxSendMessageSize(8192);
    args.SetInt(GRPC_ARG_USE_LOCAL_SUBCHANNEL_POOL, 1);
    if (!tls) {
        creds = grpc::InsecureChannelCredentials();
    } else {
        grpc::SslCredentialsOptions opts;
        std::ifstream in(ca);
        std::ostringstream body;
        body << in.rdbuf();
        opts.pem_root_certs = body.str();
        if (!cert.empty() && !key.empty()) {
            std::ifstream cin(cert);
            std::ifstream kin(key);
            std::ostringstream cbody;
            std::ostringstream kbody;
            cbody << cin.rdbuf();
            kbody << kin.rdbuf();
            opts.pem_cert_chain = cbody.str();
            opts.pem_private_key = kbody.str();
        }
        creds = grpc::SslCredentials(opts);
    }
    return grpc::CreateCustomChannel(address, creds, args);
}

} // namespace

TEST(TlsDoor, GrpcAndConnect)
{
    char pattern[] = "/tmp/vedam-tls-XXXXXX";
    std::string dir;
    std::string init_path;
    const char *bound;
    std::string code;
    pid_t pid = 0;
    int status = 0;
    int pipes[2];

    if (!have_program("openssl") || !have_program("curl")) {
        GTEST_SKIP() << "openssl or curl is not on PATH";
    }
    ASSERT_NE(mkdtemp(pattern), nullptr);
    dir = pattern;
    init_path = dir + "/init.yaml";
    ASSERT_TRUE(make_cert(dir));

    write_init(init_path, dir + "/cert.pem", dir + "/key.pem", "");
    ASSERT_EQ(vedam_init(init_path.c_str()), V_STATUS_SUCCESS);
    bound = h2_bound();
    ASSERT_NE(bound, nullptr);
    {
        auto plain = dial(bound, false, "", "", "");
        EXPECT_FALSE(
            plain->WaitForConnected(std::chrono::system_clock::now() + std::chrono::seconds(2)));
    }
    {
        auto secure = dial(bound, true, dir + "/cert.pem", "", "");
        ASSERT_TRUE(
            secure->WaitForConnected(std::chrono::system_clock::now() + std::chrono::seconds(2)));
        auto stub = vedam::system::v1::SystemService::NewStub(secure);
        vedam::v1::Message req;
        vedam::v1::Message resp;
        grpc::ClientContext ctx;
        req.add_attrs()->set_id(2);
        auto st = stub->Get(&ctx, req, &resp);
        EXPECT_TRUE(st.ok());
        EXPECT_EQ(resp.status().code(), vedam::v1::STATUS_OK);
    }
    ASSERT_EQ(pipe(pipes), 0);
    {
        std::string url = std::string("https://") + bound + "/vedam.system.v1.SystemService/Get";
        std::string cacert = dir + "/cert.pem";
        std::vector<std::string> args = {"curl",
                                         "--cacert",
                                         cacert,
                                         "--http2",
                                         "-sS",
                                         "-o",
                                         "/dev/null",
                                         "-w",
                                         "%{http_code}",
                                         "-X",
                                         "POST",
                                         "-H",
                                         "content-type: application/proto",
                                         "-H",
                                         "connect-protocol-version: 1",
                                         "--data-binary",
                                         "",
                                         url};
        std::vector<char *> cargs;
        posix_spawn_file_actions_t actions;
        for (auto &arg : args) {
            cargs.push_back(arg.data());
        }
        cargs.push_back(nullptr);
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_adddup2(&actions, pipes[1], STDOUT_FILENO);
        posix_spawn_file_actions_addclose(&actions, pipes[0]);
        ASSERT_EQ(posix_spawnp(&pid, "curl", &actions, nullptr, cargs.data(), environ), 0);
        posix_spawn_file_actions_destroy(&actions);
        close(pipes[1]);
        char buf[64];
        ssize_t n;
        while ((n = read(pipes[0], buf, sizeof(buf))) > 0) {
            code.append(buf, static_cast<size_t>(n));
        }
        close(pipes[0]);
        ASSERT_EQ(waitpid(pid, &status, 0), pid);
        EXPECT_NE(code.find("200"), std::string::npos);
    }
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);

    write_init(init_path, dir + "/cert.pem", dir + "/key.pem", dir + "/cert.pem");
    ASSERT_EQ(vedam_init(init_path.c_str()), V_STATUS_SUCCESS);
    bound = h2_bound();
    ASSERT_NE(bound, nullptr);
    {
        auto accepted = dial(bound, true, dir + "/cert.pem", dir + "/cert.pem", dir + "/key.pem");
        ASSERT_TRUE(
            accepted->WaitForConnected(std::chrono::system_clock::now() + std::chrono::seconds(2)));
        auto stub = vedam::system::v1::SystemService::NewStub(accepted);
        vedam::v1::Message req;
        vedam::v1::Message resp;
        grpc::ClientContext ctx;
        req.add_attrs()->set_id(2);
        auto st = stub->Get(&ctx, req, &resp);
        EXPECT_TRUE(st.ok());
        EXPECT_EQ(resp.status().code(), vedam::v1::STATUS_OK);
    }
    {
        auto refused = dial(bound, true, dir + "/cert.pem", "", "");
        EXPECT_FALSE(
            refused->WaitForConnected(std::chrono::system_clock::now() + std::chrono::seconds(2)));
    }
    EXPECT_EQ(vedam_deinit(), V_STATUS_SUCCESS);

    std::string rm = "rm -rf " + dir;
    std::system(rm.c_str());
}
