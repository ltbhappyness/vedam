# Vedam

C libraries and the `vedamd` daemon. Design lives in the [docs](https://github.com/ltbhappyness/docs) repository (start at [vedam.md](https://github.com/ltbhappyness/docs/blob/master/vedam.md)). The public messages are the `proto/` submodule, published as [vedam-interface](https://github.com/ltbhappyness/vedam-interface).

## Call

An application includes `vi/` only. A call is one `vi_msg_t`: object key, attribute array, and one status per attribute. `vi_system_get` and the other public verbs pass that pointer straight into the node. The same arrays come back filled. A singleton passes a null key and a zero length.

On this process that pointer is the object the checks and the library see. There is no pack step. The record socket encodes that same `vi_msg_t` once into a buffer the connection already owns, then writes the class UUID, the verb, and the length prefix in that buffer. The reply is decoded back into the caller's message. gRPC on HTTP/2 converts once into `vedam.v1.Message` and back, on TCP and on a unix socket. Connect on HTTP/2 posts that message with no length prefix. The caller's address is not sent.

Library bodies (`vlib_*`) return success and do not store values yet.

## Layout

```
model/                   Class and shared-type YAML, and the JSON Schema that checks them
tools/codegen/           Generator and one Jinja template per output kind
include/vi/              In-process C API (installed under install/include/vi)
include/vii/             Internal contract, including older UUID lines
include/lib/             vlib_* declarations
include/core/            Process node
include/lock/            Wait-Die wrapper
include/vti/             Transport headers; install/include/vti ships the protobuf headers
third_party/wwlock/      Wait-Die library submodule (MIT). Vedam links its static archive
src/va/                  Public verbs: pointer in, vii_dispatch
src/via/                 vii_dispatch, the class table, contract checks, then vlib_*
src/lib/                 Empty vertical bodies
src/core/core.c          vedam_init / vedam_deinit
src/lock/                Object and attribute locks, or nolock.c when wwlock is off
src/ds/                  In-memory indexes used by the lock map
src/params/              YAML settings. Links shared libyaml
src/vta/inproc/          Local door: caller thread, no pack
src/vta/uds/             Record socket: UUID, verb, and one length-prefixed message
src/vta/grpc/            vedam_grpc: C++ gRPC on HTTP/2, TCP and a unix socket
src/vta/connect/         Connect on HTTP/2 through shared nghttp2
src/vedamd/              Daemon: public headers only, then wait
proto/                   vedam-interface submodule (proto/vedam/<class>/v1/<class>.proto)
examples/                Programs that include only vi/
```

Adding a vertical is a YAML file in `model/classes/` plus a row in `model/types.yaml`. The generator checks both against `model/schema/`, then writes the headers, the thin bodies, the class table row, and `proto/vedam/<name>/v1/<name>.proto`.

## Transports at init

`vedam_init` takes a YAML path, or NULL for the schema defaults. The syntax of that file is `include/api/vi/init_schema.yaml`. A path that cannot be read is an error. `vedamd --init` passes the path. With no `--init`, the call receives NULL.

The local link is in-process. The record socket is a stream unix socket at `$XDG_RUNTIME_DIR/vedam/vedamd.sock`, or `/tmp/vedam-<uid>/vedamd.sock` when that directory variable is unset. The record is the 16-byte class UUID, the verb, and one length-prefixed `vedam.v1.Message`.

The `vedam_grpc` module is C++ gRPC on HTTP/2 over TCP and on a unix socket. Connect on HTTP/2 uses shared nghttp2. Its body is `vedam.v1.Message` posted as `application/proto`, with no length prefix. libyaml and libnghttp2 are shared install dependencies. They are not copies under `third_party/`.

Profile E does not listen on the unix socket. Init does not read a transport choice from the environment. Listen addresses come from the settings. The defaults keep gRPC and Connect on `127.0.0.1` with port 0.

A gRPC client connects once. Further calls on that descriptor reuse the channel.

## Codegen and build

Needs: CMake, a C11 compiler, C++17, `protoc`, `libprotobuf`, the C++ gRPC library, shared `libyaml`, shared `libnghttp2`, OpenSSL, and Python 3 with `PyYAML`, `Jinja2`, and `jsonschema`.

```bash
cd vedam
python3 tools/codegen/generate.py --root .
cmake -B build
cmake --build build
cmake --install build
ctest --test-dir build --output-on-failure
```

Configure reads the committed `.config` and fails if that file is missing. `VEDAM_CONFIG_FILE` selects another file for that configure only and does not write `.config`. Profiles A–D build the host libraries. Profile E builds `libvedam.wasm` and requires `emcc`. `ctest --test-dir build -R ProfileSample` rebuilds the same `build` directory once per profile sample.

The install prefix is `install/` beside `build/`. `install/include/vi` is the in-process API. `install/include/vti` is the generated protobuf headers for an IPC or remote peer. `install/lib` holds `libvedam.so`, `libvedam.a`, `libvedam_grpc.so`, and `libwwlock.a`. It does not hold `libwwlock.so`. `install/bin` holds `vedamd`, which links `libvedam.so`. `ldd` on `libvedam.so` lists `libprotobuf`, `libyaml`, `libnghttp2`, and `libssl`. It does not list wwlock. `ldd` on `libvedam_grpc.so` lists `libgrpc++`. An app that links the static archives passes `-lvedam -lwwlock` plus those shared libraries.

`src/lock` adds the `third_party/wwlock` directory. wwlock builds a position-independent static archive and a shared library. Vedam links the static archive into `libvedam.so`. Built on its own, wwlock still builds its test binaries.

CMake reruns the generator when YAML or templates change. `python3 tools/codegen/generate.py --root . --check` compares the tree with a fresh render and writes nothing.

## Tests

| Test | What it checks |
|------|----------------|
| `vedam_ds_test` | In-memory hash and list indexes |
| `vedam_util_test` | Attribute helpers |
| `vedam_api_system_test` | Init and a public get |
| `vedam_lock_test` | Distinct objects and keys under the lock map |
| `vedam_vta_uds_test` | The record socket |
| `vedam_vta_grpc_test` | C++ gRPC on HTTP/2 over TCP and on a unix socket |
| `vedam_vta_connect_test` | Connect on HTTP/2 |
| `vedam_api_verticals_test` | UUID bytes and a get on each vertical |
| `vedam_vta_codec_test` | Encode and decode of one `vedam.v1.Message` |

## Run

```bash
install/bin/vedamd -f
```

Without `-f` the process calls `daemon(3)` and then waits for SIGINT or SIGTERM. `vedam_init` has already started the local door and each IPC or remote door this build compiled in.

```c
#include "vi/vedam.h"
#include "vi/class/system.h"

int main(void)
{
    v_attr_t attr;
    v_status_t status;
    vi_msg_t msg;

    vedam_init(NULL);
    attr.id = VI_SYSTEM_ATTR_PROTOCOL_VERSION;
    msg.key = NULL;
    msg.key_len = 0;
    msg.attr_count = 1;
    msg.attr_list = &attr;
    msg.status_list = &status;
    vi_system_get(&msg);
    vedam_deinit();
    return 0;
}
```
