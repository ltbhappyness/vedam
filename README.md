# Vedam

C library and the `vedamd` daemon. An application includes `vi/` and links `-lvedam`.

Design: [docs](https://github.com/ltbhappyness/docs), starting at [vedam.md](https://github.com/ltbhappyness/docs/blob/master/vedam.md). Messages: [vedam-interface](https://github.com/ltbhappyness/vedam-interface).

## Dependencies

Install a C11 and C++17 compiler, CMake, and Python 3 with PyYAML, Jinja2, and jsonschema. Also install the shared libraries this build turns on. Their upstream names are protobuf, the C++ gRPC library, OpenSSL, libyaml, and nghttp2. A build with HTTP/3 also needs ngtcp2, nghttp3, and GnuTLS.

Each distribution packages those under its own names. `.config` is the selection for this tree. Samples are in `config/examples/`.

## Build

```bash
python3 tools/codegen/generate.py --root .
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build
```

`cmake` reads `.config`. To try another selection without replacing that file, pass `-DVEDAM_CONFIG_FILE=<path>`. Profile E needs `emcc` and builds `libvedam.wasm` plus `libvedam.js`.

## Install

Files go to `install/` beside `build/`, unless you set `CMAKE_INSTALL_PREFIX`.

| Path | What it is |
|---|---|
| `include/vi/` | In-process API, including `init_schema.yaml` |
| `include/vti/` | Protobuf headers for a peer |
| `lib/libvedam.so.0` | Shared library |
| `lib/libvedam.so` | Name the linker uses for `-lvedam` |
| `lib/libvedam.a` | Static archive |
| `bin/vedamd` | Daemon |

Both libraries are built so another shared library can link them. wwlock is already inside `libvedam.so`. The program loader still has to find the shared libraries you compiled against. If one is missing, it says so before `main`.

```bash
install/bin/vedamd -f
```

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

## Packages

`builder/` packs this source for one machine. See [builder/README.md](builder/README.md).
