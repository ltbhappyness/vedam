#!/usr/bin/env python3
# Copyright (C) 2026 LTBH Vedam project
# SPDX-License-Identifier: AGPL-3.0-only
# A changed copy of Vedam is not called Vedam.
# An application that only calls Vedam keeps its own license. See LICENSE.
"""Talk to vedamd with the Python gRPC stub on TCP and on a Unix socket."""

from __future__ import annotations

import os
import signal
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def fail(text: str) -> None:
    """Stop the client."""
    print(text, file=sys.stderr)
    raise SystemExit(1)


def free_port() -> int:
    """Bind an ephemeral port and release it for vedamd."""
    sock = socket.socket()
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.close()
    return int(port)


def main() -> None:
    """Generate the stub, start vedamd, and compare two Get replies."""
    if len(sys.argv) != 5:
        fail("usage: client.py <vedamd> <module> <build> <proto>")
    vedamd = sys.argv[1]
    module = sys.argv[2]
    build = Path(sys.argv[3])
    proto = Path(sys.argv[4])
    out = build / "grpc_py"
    out.mkdir(parents=True, exist_ok=True)
    for rel in ("vedam", "vedam/v1", "vedam/system", "vedam/system/v1"):
        (out / rel).mkdir(parents=True, exist_ok=True)
        (out / rel / "__init__.py").touch()
    protoc = [
        sys.executable,
        "-m",
        "grpc_tools.protoc",
        f"-I{proto}",
        f"--python_out={out}",
        f"--grpc_python_out={out}",
        str(proto / "vedam/v1/types.proto"),
        str(proto / "vedam/system/v1/system.proto"),
    ]
    subprocess.check_call(protoc)
    sys.path.insert(0, str(out))
    import grpc  # noqa: E402
    from vedam.system.v1 import system_pb2_grpc  # noqa: E402
    from vedam.v1 import types_pb2  # noqa: E402

    runtime = tempfile.mkdtemp(prefix="vedam-py-")
    port = free_port()
    uds = str(Path(runtime) / "vedamd-grpc.sock")
    init = Path(runtime) / "init.yaml"
    init.write_text(
        "listen:\n"
        "  grpc:\n"
        "    host: 127.0.0.1\n"
        f"    port: {port}\n"
        f"    uds: {uds}\n",
        encoding="utf-8",
    )
    env = os.environ.copy()
    env["XDG_RUNTIME_DIR"] = runtime
    env["VEDAM_GRPC_MODULE"] = module
    proc = subprocess.Popen(
        [vedamd, "-f", "--init", str(init)],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        env=env,
        text=True,
    )
    h2 = f"127.0.0.1:{port}"
    try:
        deadline = time.time() + 5
        last = ""
        ready = False
        while time.time() < deadline:
            if proc.poll() is not None:
                err = proc.stderr.read() if proc.stderr is not None else ""
                fail(f"vedamd stopped before it listened: {err}")
            try:
                channel = grpc.insecure_channel(h2)
                grpc.channel_ready_future(channel).result(timeout=0.2)
                ready = True
                break
            except Exception as exc:  # noqa: BLE001 - the listener may still be starting
                last = str(exc)
                time.sleep(0.05)
        if not ready:
            fail(f"vedamd did not listen: {last}")
        req = types_pb2.Message()
        attr = req.attrs.add()
        attr.id = 2

        def one_get(target: str) -> bytes:
            channel = grpc.insecure_channel(target)
            stub = system_pb2_grpc.SystemServiceStub(channel)
            resp = stub.Get(req)
            if resp.status.code != types_pb2.STATUS_OK:
                fail(f"{target} status {resp.status.code}")
            return resp.SerializeToString()

        tcp = one_get(h2)
        unix = one_get("unix://" + uds)
        if tcp != unix:
            fail("tcp and unix replies differ")
        channel = grpc.insecure_channel(h2)
        stub = system_pb2_grpc.SystemServiceStub(channel)
        try:
            next(stub.Notify(req))
            fail("notify did not fail")
        except grpc.RpcError as exc:
            if exc.code() != grpc.StatusCode.UNIMPLEMENTED:
                fail(f"notify status {exc.code()}")
    finally:
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=5)


if __name__ == "__main__":
    main()
