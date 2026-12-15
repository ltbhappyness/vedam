# Vedam

C library and the `vedamd` daemon. An application includes `vi/` and links `-lvedam`.

Design: [docs](https://github.com/ltbhappyness/docs), starting at [vedam.md](https://github.com/ltbhappyness/docs/blob/master/vedam.md). Messages: [vedam-interface](https://github.com/ltbhappyness/vedam-interface).

## Build

On Ubuntu 24.04, install `build-essential`, `cmake`, `ninja-build`, `pkg-config`, `protobuf-compiler`, `protobuf-compiler-grpc`, `libprotobuf-dev`, `libgrpc++-dev`, `libssl-dev`, `libyaml-dev`, `libnghttp2-dev`, `libngtcp2-dev`, `libnghttp3-dev`, `libngtcp2-crypto-gnutls-dev`, `libgnutls28-dev`, and Python 3 with `PyYAML`, `Jinja2`, and `jsonschema`.

```bash
cd vedam
python3 tools/codegen/generate.py --root .
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
cmake --install build
```

Configure reads `.config`. `-DVEDAM_CONFIG_FILE=<path>` uses another file for that configure and does not replace `.config`. Samples are `config/examples/`. Profile E needs `emcc` and builds `libvedam.wasm`.

## Install

The prefix is `install/` beside `build/`.

| Path | What it is |
|---|---|
| `include/vi/` | In-process API, including `init_schema.yaml` |
| `include/vti/` | Protobuf headers for a peer |
| `lib/libvedam.so.0` | Shared library. SONAME `libvedam.so.0` |
| `lib/libvedam.so` | Linker name |
| `lib/libvedam.a` | Static archive |
| `bin/vedamd` | Daemon |

Both libraries are built with `-fPIC`. An application or another shared library can link either one. The link line is `-lvedam`. wwlock is already inside `libvedam.so`.

On this Ubuntu 24.04 build the loader also needs `libssl3t64`, `libprotobuf32t64`, `libyaml-0-2`, `libnghttp2-14`, and `libgrpc++1.51t64`. When HTTP/3 is compiled in, it also needs `libngtcp2-9`, `libnghttp3-3`, and `libngtcp2-crypto-gnutls2`. A missing library is a loader error before `main`.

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

`builder/` builds a package for one machine. See [builder/README.md](builder/README.md).
