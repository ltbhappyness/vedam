# Release builder

This packs the current Vedam source for one machine. A day-to-day build stays `cmake -S . -B build` in the vedam directory.

Pass two files. They can live anywhere. This tool does not search for them.

```bash
python3 builder/build.py cbuild --target <target.yaml> --config <selection>
```

`<target.yaml>` names the machine and the package kind. Its syntax is [targets/target.schema.yaml](targets/target.schema.yaml). `<selection>` names what to compile. Its syntax is [../config/config.schema.yaml](../config/config.schema.yaml). Samples sit in `targets/examples/` and `../config/examples/`. The profile letter in the target file must match `VEDAM_NODE_PROFILE` in the selection.

1. A toolchain or sysroot URL in the target file is downloaded once, into `$HOME/.cache/vedam/`, when that cache is empty.
2. The selection is copied to `builder/work/<name>/.config`. CMake compiles this source with the compiler named in the target file.
3. The result is written only to `release/<name>/`. `<name>` is the `name` field of the target file.

## One example

```bash
python3 builder/build.py cbuild \
  --target builder/targets/examples/ubuntu-24.04-amd64.yaml \
  --config config/examples/defconfig.profile-c
```

That target file says `package: deb` and uses the compiler already on the machine. The run writes `release/ubuntu-24.04-amd64/libvedam0_*.deb` and `libvedam-dev_*.deb`. The first holds `libvedam.so.0` and `vedamd`. The second holds the headers and `vedam.pc`. An application links `-lvedam`. The `.deb` dependency list uses the names of the distribution that built it.

## What `package` writes

| Kind | Finished output | This tree |
|---|---|---|
| `deb` | Two `.deb` files | Written, when `dpkg-deb` is installed |
| `rpm` | One `.rpm` | Compiled when a toolchain and sysroot are set. The `.rpm` is not written yet |
| `aar` | Headers and `libvedam.so` for that CPU, for an Android app | Compiled when an NDK path is set. The `.aar` is not written yet |
| `tar` | `libvedam.wasm` and `libvedam.js`, for a web page | Compiled when `emcc` is set and the selection is profile E. The tar is not written yet |

Other samples are `targets/examples/rhel-9-x86_64.yaml`, `android-arm64.yaml`, and `wasm-emscripten.yaml`. Each needs its own `cbuild` command. The page loads `libvedam.js`, which starts `libvedam.wasm`. Profile E does not link gRPC or HTTP/3. An Android app carries `libvedam.so` in its package.

```bash
docker build -t vedam-build-container builder
```

The image holds the build tools. It does not hold a compiler for a target machine.
