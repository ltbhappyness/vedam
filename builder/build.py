#!/usr/bin/env python3
# Copyright (C) 2026 LTBH Vedam project
# SPDX-License-Identifier: AGPL-3.0-only
# A changed copy of Vedam is not called Vedam.
# An application that only calls Vedam keeps its own license. See LICENSE.
"""Release build for one target YAML and one Vedam config file."""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[1]
BUILDER = Path(__file__).resolve().parent
CACHE_TC = Path.home() / ".cache" / "vedam" / "toolchains"
CACHE_SYS = Path.home() / ".cache" / "vedam" / "sysroots"
VERSION = "0.0.0"


def fail(text: str) -> None:
    """Print one error and stop."""
    print(text, file=sys.stderr)
    raise SystemExit(1)


ALLOWED_FIELDS = {
    "name",
    "triple",
    "package",
    "profile",
    "toolchain",
    "sysroot",
    "ndk_path",
    "emscripten",
}
PACKAGES = {"deb", "rpm", "aar", "tar"}
PROFILES = {"A", "B", "C", "D", "E"}


def require_string(data: dict, key: str, where: str) -> str:
    """Return a string field, or stop."""
    value = data.get(key)
    if not isinstance(value, str) or value == "":
        fail(f"{where}: {key} must be a non-empty string")
    return value


def validate_target(data: object, where: Path) -> dict:
    """Reject a target file that does not match builder/targets/target.schema.yaml."""
    if not isinstance(data, dict):
        fail(f"{where}: a target file is a map")
    unknown = sorted(set(data) - ALLOWED_FIELDS)
    if unknown:
        fail(f"{where}: unknown field {unknown}")
    for key in ("name", "triple", "package", "profile"):
        if key not in data:
            fail(f"{where}: {key} is required")
    require_string(data, "name", str(where))
    require_string(data, "triple", str(where))
    package = data["package"]
    if package not in PACKAGES:
        fail(f"{where}: package {package!r} is not one of {sorted(PACKAGES)}")
    profile = data["profile"]
    if profile not in PROFILES:
        fail(f"{where}: profile {profile!r} is not one of {sorted(PROFILES)}")
    tool = data.get("toolchain")
    if tool is None:
        if "ndk_path" not in data and "emscripten" not in data:
            fail(f"{where}: toolchain is required unless ndk_path or emscripten is set")
    elif not isinstance(tool, dict):
        fail(f"{where}: toolchain must be a map")
    elif tool.get("kind") == "host":
        extra = set(tool) - {"kind", "cc", "cxx"}
        if extra or "cc" not in tool or "cxx" not in tool:
            fail(f"{where}: a host toolchain needs kind, cc, and cxx")
        if not isinstance(tool["cc"], str) or not tool["cc"]:
            fail(f"{where}: toolchain.cc must be a non-empty string")
        if not isinstance(tool["cxx"], str) or not tool["cxx"]:
            fail(f"{where}: toolchain.cxx must be a non-empty string")
    else:
        if set(tool) != {"url", "path"}:
            fail(f"{where}: a fetched toolchain needs url and path")
        if not isinstance(tool["url"], str) or not isinstance(tool["path"], str):
            fail(f"{where}: toolchain url and path must be strings")
    sysroot = data.get("sysroot")
    if isinstance(sysroot, str):
        pass
    elif isinstance(sysroot, dict):
        if set(sysroot) != {"url", "path"}:
            fail(f"{where}: sysroot object needs url and path")
        if not isinstance(sysroot["url"], str) or not isinstance(sysroot["path"], str):
            fail(f"{where}: sysroot url and path must be strings")
    elif sysroot is not None:
        fail(f"{where}: sysroot must be a path or a url and path")
    for key in ("ndk_path", "emscripten"):
        if key in data and not isinstance(data[key], str):
            fail(f"{where}: {key} must be a string")
    return data


def load_target(name: str) -> dict:
    """Read the target file at the path that was passed. Do not search."""
    if not name:
        fail("cbuild needs --target")
    path = Path(name)
    if not path.is_file():
        fail(f"target file not found: {name}")
    data = yaml.safe_load(path.read_text(encoding="utf-8"))
    return validate_target(data, path)


def config_profile(path: Path) -> str:
    """Read VEDAM_NODE_PROFILE from a Vedam config file."""
    for line in path.read_text(encoding="utf-8").splitlines():
        text = line.split("#", 1)[0].strip()
        if text.startswith("VEDAM_NODE_PROFILE="):
            return text.split("=", 1)[1].strip()
    fail(f"{path}: VEDAM_NODE_PROFILE is missing")


def profiles_agree(spec: dict, config: Path) -> None:
    """Stop when the target letter and the Vedam config letter differ."""
    chosen = config_profile(config)
    if spec["profile"] != chosen:
        fail(
            f"target profile {spec['profile']} does not match "
            f"VEDAM_NODE_PROFILE={chosen} in {config}"
        )


def work_dir(spec: dict) -> Path:
    """Private work tree for this target. It is not the source tree."""
    return BUILDER / "work" / str(spec["name"])


def cache_path(root: Path, spec: dict) -> Path:
    """Cache directory keyed by the target name."""
    return root / str(spec["name"])


def is_url(value: object) -> bool:
    """True when @p value is an http or https URL."""
    text = str(value or "")
    return text.startswith("http://") or text.startswith("https://")


def maybe_download(url: object, dest: Path, label: str) -> None:
    """Download @p url into @p dest only when the cache directory is empty."""
    if not is_url(url):
        print(f"{label}: no download")
        return
    dest.mkdir(parents=True, exist_ok=True)
    if any(dest.iterdir()):
        print(f"{label}: cache already holds {dest}")
        return
    archive = dest / "download"
    print(f"{label}: downloading {url}")
    subprocess.check_call(["curl", "-fsSL", "-o", str(archive), str(url)])


def do_tc(spec: dict) -> None:
    """Fill the host cache when the yaml gives a URL and the cache is empty."""
    CACHE_TC.mkdir(parents=True, exist_ok=True)
    CACHE_SYS.mkdir(parents=True, exist_ok=True)
    tool = spec.get("toolchain") or {}
    sysroot = spec.get("sysroot")
    if isinstance(tool, dict):
        maybe_download(tool.get("url"), cache_path(CACHE_TC, spec), "toolchain")
    else:
        print("toolchain: no download")
    if isinstance(sysroot, dict):
        maybe_download(sysroot.get("url"), cache_path(CACHE_SYS, spec), "sysroot")
    else:
        print("sysroot: no download")


def compilers(spec: dict) -> tuple[str, str]:
    """CC and CXX for this target."""
    tool = spec.get("toolchain") or {}
    if isinstance(tool, dict) and tool.get("cc") and tool.get("cxx"):
        return str(tool["cc"]), str(tool["cxx"])
    if spec.get("package") == "aar":
        ndk = str(spec.get("ndk_path") or os.environ.get("ANDROID_NDK_HOME") or "")
        if not ndk:
            fail("android-arm64 needs ndk_path or ANDROID_NDK_HOME. The NDK is not downloaded.")
        prebuilt = Path(ndk) / "toolchains" / "llvm" / "prebuilt"
        hosts = list(prebuilt.glob("*/bin/clang")) if prebuilt.is_dir() else []
        if not hosts:
            fail(f"NDK clang was not found under {ndk}")
        clang = hosts[0]
        return str(clang), str(clang.with_name("clang++"))
    if spec.get("emscripten"):
        root = Path(str(spec["emscripten"]))
        emcc = root / "upstream" / "emscripten" / "emcc"
        if not emcc.is_file():
            fail(f"emcc was not found at {emcc}")
        return str(emcc), str(root / "upstream" / "emscripten" / "em++")
    fail("the target yaml has no compiler path")


def sysroot_of(spec: dict) -> str:
    """Sysroot path. A URL is not used until the owner fills a path."""
    sysroot = spec.get("sysroot")
    if isinstance(sysroot, str) and sysroot:
        return sysroot
    if isinstance(sysroot, dict):
        path = str(sysroot.get("path") or "")
        if path:
            return path
    return ""


def write_toolchain(spec: dict, dest: Path, cc: str, cxx: str) -> None:
    """Write the CMake toolchain file for this target."""
    triple = str(spec.get("triple") or "")
    proc = triple.split("-", 1)[0] or "x86_64"
    root = sysroot_of(spec) or "/"
    system = "Linux"
    if spec.get("package") == "aar":
        system = "Android"
    if spec.get("package") == "tar" and "emscripten" in str(spec.get("triple")):
        system = "Emscripten"
    lines = [
        f"set(CMAKE_SYSTEM_NAME {system})",
        f"set(CMAKE_SYSTEM_PROCESSOR {proc})",
        f"set(CMAKE_C_COMPILER {cc})",
        f"set(CMAKE_CXX_COMPILER {cxx})",
        f"set(CMAKE_SYSROOT {root})",
        f"set(CMAKE_FIND_ROOT_PATH {root})",
        "set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)",
        "set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)",
        "set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)",
        "set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)",
        "",
    ]
    dest.write_text("\n".join(lines), encoding="utf-8")


def copy_config(spec: dict, config: Path) -> Path:
    """Copy the passed config into the work tree. No other config file is read."""
    dest_dir = work_dir(spec)
    dest_dir.mkdir(parents=True, exist_ok=True)
    copied = dest_dir / ".config"
    shutil.copyfile(config, copied)
    return copied


def configure_and_build(spec: dict, config: Path) -> Path:
    """Point CMake at the copied config and build libvedam.so."""
    cc, cxx = compilers(spec)
    tree = work_dir(spec)
    tree.mkdir(parents=True, exist_ok=True)
    toolchain = tree / "toolchain.cmake"
    write_toolchain(spec, toolchain, cc, cxx)
    build = tree / "build"
    generator = ["-G", "Ninja"] if shutil.which("ninja") else []
    env = os.environ.copy()
    env["CC"] = cc
    env["CXX"] = cxx
    cmd = [
        "cmake",
        "-S",
        str(ROOT),
        "-B",
        str(build),
        *generator,
        "-DCMAKE_BUILD_TYPE=Release",
        f"-DCMAKE_TOOLCHAIN_FILE={toolchain}",
        f"-DVEDAM_CONFIG_FILE={config}",
    ]
    subprocess.check_call(cmd, env=env)
    subprocess.check_call(["cmake", "--build", str(build)], env=env)
    return build


def shlib_depends(stage: Path) -> str:
    """Depends line from dpkg-shlibdeps, without a self dependency."""
    binaries = [stage / "usr" / "bin" / "vedamd", stage / "usr" / "lib" / "libvedam.so.0"]
    (stage / "debian").mkdir(exist_ok=True)
    (stage / "DEBIAN").mkdir(exist_ok=True)
    (stage / "debian" / "control").write_text(
        "Source: vedam\n"
        "\n"
        "Package: libvedam0\n"
        "Architecture: any\n"
        "Description: An application links -lvedam\n"
        " Shared library.\n",
        encoding="utf-8",
    )
    cmd = ["dpkg-shlibdeps", "-O", "--ignore-missing-info", f"-l{stage / 'usr' / 'lib'}"]
    for path in binaries:
        if path.exists():
            cmd.extend(["-e", str(path)])
    out = subprocess.check_output(cmd, cwd=stage, text=True, stderr=subprocess.STDOUT)
    depends = ""
    for line in out.splitlines():
        if line.startswith("shlibs:Depends="):
            depends = line.split("=", 1)[1].strip()
    parts = [part.strip() for part in depends.split(",") if part.strip()]
    parts = [part for part in parts if not part.startswith("libvedam")]
    return ", ".join(parts)


def write_control(path: Path, package: str, arch: str, depends: str, extra: str) -> None:
    """Write one Debian control file. The description names the link line."""
    text = (
        f"Package: {package}\n"
        f"Version: {VERSION}\n"
        "Section: libs\n"
        "Priority: optional\n"
        f"Architecture: {arch}\n"
        "Maintainer: LTBH Vedam project <vedam@localhost>\n"
        f"Depends: {depends}\n"
        "Description: An application links -lvedam\n"
        f" {extra}\n"
    )
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def package_deb(spec: dict, stage: Path) -> None:
    """Build libvedam0 and libvedam-dev from the staged install."""
    arch = subprocess.check_output(["dpkg", "--print-architecture"], text=True).strip()
    depends = shlib_depends(stage)
    if not depends:
        fail("dpkg-shlibdeps returned an empty Depends line")
    out = ROOT / "release" / str(spec["name"])
    out.mkdir(parents=True, exist_ok=True)
    runtime = stage.parent / "deb-libvedam0"
    dev = stage.parent / "deb-libvedam-dev"
    if runtime.exists():
        shutil.rmtree(runtime)
    if dev.exists():
        shutil.rmtree(dev)
    lib_rt = runtime / "usr" / "lib"
    bin_rt = runtime / "usr" / "bin"
    lib_dev = dev / "usr" / "lib"
    lib_rt.mkdir(parents=True)
    bin_rt.mkdir(parents=True)
    lib_dev.mkdir(parents=True)
    shutil.copy2(stage / "usr" / "lib" / "libvedam.so.0", lib_rt / "libvedam.so.0")
    shutil.copy2(stage / "usr" / "bin" / "vedamd", bin_rt / "vedamd")
    os.symlink("libvedam.so.0", lib_dev / "libvedam.so")
    shutil.copytree(stage / "usr" / "include", dev / "usr" / "include")
    pc_dir = lib_dev / "pkgconfig"
    pc_dir.mkdir()
    (pc_dir / "vedam.pc").write_text(
        "prefix=/usr\n"
        "exec_prefix=${prefix}\n"
        "libdir=${exec_prefix}/lib\n"
        "includedir=${prefix}/include\n"
        "\n"
        "Name: vedam\n"
        "Description: An application links -lvedam\n"
        f"Version: {VERSION}\n"
        "Libs: -L${libdir} -lvedam\n"
        "Cflags: -I${includedir}\n",
        encoding="utf-8",
    )
    write_control(
        runtime / "DEBIAN" / "control",
        "libvedam0",
        arch,
        depends,
        "Shared library libvedam.so.0 and the vedamd daemon.",
    )
    write_control(
        dev / "DEBIAN" / "control",
        "libvedam-dev",
        arch,
        f"libvedam0 (= {VERSION})",
        "Headers, init_schema.yaml, the libvedam.so symlink, and vedam.pc.",
    )
    subprocess.check_call(
        ["dpkg-deb", "--root-owner-group", "-Zgzip", "--build", str(runtime), str(out / f"libvedam0_{VERSION}_{arch}.deb")]
    )
    subprocess.check_call(
        [
            "dpkg-deb",
            "--root-owner-group",
            "-Zgzip",
            "--build",
            str(dev),
            str(out / f"libvedam-dev_{VERSION}_{arch}.deb"),
        ]
    )
    print(f"packages: {out}")


def do_install(spec: dict) -> None:
    """Install into a stage directory and write release/<target-name>/."""
    build = work_dir(spec) / "build"
    if not build.is_dir():
        fail("run cbuild or make target before make install")
    stage = work_dir(spec) / "stage"
    if stage.exists():
        shutil.rmtree(stage)
    stage.mkdir(parents=True)
    env = os.environ.copy()
    env["DESTDIR"] = str(stage)
    subprocess.check_call(["cmake", "--install", str(build), "--prefix", "/usr"], env=env)
    kind = str(spec.get("package") or "")
    release = ROOT / "release" / str(spec["name"])
    release.mkdir(parents=True, exist_ok=True)
    if kind == "deb":
        package_deb(spec, stage)
        return
    if kind == "rpm":
        if shutil.which("rpmbuild") is None:
            print("rpmbuild is absent; the staged tree is left in the work directory")
            return
        print("rpmbuild is present; packaging an rpm is left for a later test")
        return
    if kind == "aar":
        print("AAR packaging is later. Android has no apt; the archive must declare native libraries.")
        return
    if kind == "tar":
        print("wasm tar packaging is later. Transport stays with the host page.")
        return
    fail(f"unknown package kind {kind}")


def require_config(path: str) -> Path:
    """Use the config path that was passed. An empty path is an error."""
    if not path:
        fail("cbuild needs --config")
    chosen = Path(path)
    if not chosen.is_file():
        fail(f"config file not found: {path}")
    return chosen.resolve()


def main() -> None:
    """Dispatch tc, target, install, or cbuild."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("tc", "target", "install", "cbuild"))
    parser.add_argument("--target", required=True)
    parser.add_argument("--config", default="")
    args = parser.parse_args()
    spec = load_target(args.target)
    if args.action == "tc":
        do_tc(spec)
        return
    config = require_config(args.config)
    if args.action == "cbuild":
        profiles_agree(spec, config)
        do_tc(spec)
        copied = copy_config(spec, config)
        configure_and_build(spec, copied)
        do_install(spec)
        return
    if args.action == "target":
        profiles_agree(spec, config)
        copied = copy_config(spec, config)
        configure_and_build(spec, copied)
        return
    do_install(spec)


if __name__ == "__main__":
    main()
