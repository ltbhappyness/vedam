# Release builder

Day-to-day builds stay in the vedam tree (`cmake -S . -B build`). This directory builds a package. It does not search for inputs. Pass both paths. A missing path is an error.

```bash
python3 builder/build.py cbuild \
  --target builder/targets/examples/ubuntu-24.04-amd64.yaml \
  --config config/examples/defconfig.profile-c
```

Those paths are examples. A target file may live anywhere if it matches [targets/target.schema.yaml](targets/target.schema.yaml). A config file may live anywhere if it matches [../config/config.schema.yaml](../config/config.schema.yaml). Samples of each are `targets/examples/` and `../config/examples/`. The `profile` letter in the target file must match `VEDAM_NODE_PROFILE` in the config file. Compile flags come only from the config file.

1. If the target file has a toolchain or sysroot URL and that cache is empty, it is downloaded under `$HOME/.cache/vedam/`.
2. The config file is copied to `builder/work/<name>/.config`. CMake builds the current source with `CC` and `CXX` from the target file.
3. The package is written only to `release/<name>/`. `<name>` is the `name` field. The command above writes `release/ubuntu-24.04-amd64/`.

A Debian run writes `libvedam0` (`libvedam.so.0` and `vedamd`) and `libvedam-dev` (headers, `init_schema.yaml`, the linker symlink, and `vedam.pc`). `Depends` comes from `dpkg-shlibdeps`. An application links `-lvedam`.

Other samples: `targets/examples/rhel-9-x86_64.yaml`, `android-arm64.yaml`, and `wasm-emscripten.yaml`. Android and WebAssembly are not built by the Ubuntu command.

```bash
docker build -t vedam-build-container builder
```

The image holds the build tools. It does not hold a toolchain.
