# -*- bazel-starlark -*-
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Siso configuration for Linux sysroot."""

load("@builtin//lib/gn.star", "gn")
load("@builtin//path.star", "path")
load("@builtin//runtime.star", "runtime")
load("@builtin//struct.star", "module")
load("./gn_logs.star", "gn_logs")

target_cpus = ["amd64", "i386", "arm64", "armhf"]

__gn_cpu_to_sysroot = {
    "x64": "amd64",
    "x86": "i386",
    "arm64": "arm64",
    "arm": "armhf",
}

def __target_cpus(ctx):
    if "args.gn" not in ctx.metadata:
        return target_cpus
    if runtime.arch not in target_cpus:
        return target_cpus

    gn_args = gn.args(ctx)
    target_os = gn_args.get("target_os", "").strip('"')
    target_cpu = gn_args.get("target_cpu", "").strip('"')

    cpus = []
    if runtime.os == "linux":
        cpus.append(runtime.arch)
    if target_os in ("linux", "chromeos") or (
        target_os == "" and runtime.os == "linux"
    ):
        sysroot_cpu = __gn_cpu_to_sysroot.get(target_cpu)
        if not sysroot_cpu and target_cpu == "":
            sysroot_cpu = runtime.arch
        if sysroot_cpu and sysroot_cpu not in cpus:
            cpus.append(sysroot_cpu)

    # 32-bit targets on a Linux x64 host use an x86 host toolchain for V8
    # snapshots (see v8/gni/snapshot_toolchain.gni). Android builds with a
    # secondary ABI (defaulting to is_official_build in
    # build/config/android/abi.gni) also compile a 32-bit ABI on 64-bit targets.
    # Certain standalone V8 flags also invoke clang_x86 toolchains under x64.
    enable_secondary_abi = gn_args.get("enable_android_secondary_abi")
    has_android_secondary_abi = target_os == "android" and (
        enable_secondary_abi == "true" or
        (
            gn_args.get("is_official_build") == "true" and
            enable_secondary_abi != "false"
        )
    )
    has_v8_i386 = (
        gn_args.get("v8_multi_arch_build") == "true" or
        gn_args.get("v8_verify_builtins_compatibility") == "true" or
        gn_args.get("v8_verify_torque_generation_invariance") == "true"
    )
    needs_i386 = (
        target_cpu in ("x86", "arm", "riscv32") or
        has_android_secondary_abi or
        has_v8_i386
    )
    if (
        runtime.os == "linux" and
        runtime.arch == "amd64" and
        needs_i386 and
        "i386" not in cpus
    ):
        cpus.append("i386")
    return cpus

def __enabled(ctx):
    if "args.gn" in ctx.metadata:
        gn_args = gn.args(ctx)
        if gn_args.get("target_os") == '"linux"':
            return True
    return runtime.os == "linux"

def __filegroups(ctx):
    gn_logs_data = gn_logs.read(ctx)
    root = gn_logs_data.get("source_root", "")
    fg = {}

    # Scope :libs to standard linker search directories (plus symlink/RUNPATH
    # targets such as mit-krb5 and pulseaudio) to avoid uploading runtime
    # plugins (gconv, perl, gtk, qt, security, dri, spa-0.2, etc.) and systemd
    # *.socket units.
    lib_dirs = [
        "lib",
        "lib64",
        "lib/*-linux-gnu*",
        "usr/lib",
        "usr/lib/*-linux-gnu*",
        "usr/lib/*-linux-gnu*/mit-krb5",
        "usr/lib/*-linux-gnu*/pulseaudio",
        "usr/lib/gcc/*/*",
    ]
    lib_includes = [
        "%s/%s" % (d, ext)
        for d in lib_dirs
        for ext in ["*.so", "*.so.*", "*.o", "*.a"]
    ]

    def __add_sysroot_for_target_cpu(fg, cpu):
        fg.update({
            # for precomputed subtrees
            path.join(root, "build/linux/debian_bullseye_%s-sysroot/usr/include" % cpu) + ":include": {
                "type": "glob",
                "includes": ["*"],
                # need bits/stab.def, c++/*
            },
            path.join(root, "build/linux/debian_bullseye_%s-sysroot/usr/lib" % cpu) + ":headers": {
                "type": "glob",
                "includes": ["*.h", "crtbegin.o"],
            },
            path.join(root, "build/linux/debian_bullseye_%s-sysroot" % cpu) + ":libs": {
                "type": "glob",
                "includes": lib_includes,
            },
        })
        return fg

    for cpu in __target_cpus(ctx):
        fg = __add_sysroot_for_target_cpu(fg, cpu)
    return fg

def __input_deps(ctx):
    gn_logs_data = gn_logs.read(ctx)
    root = gn_logs_data.get("source_root", "")
    inputs = {}

    def __add_sysroot_for_target_cpu(inputs, cpu):
        inputs.update({
            # sysroot headers for precomputed subtrees
            path.join(root, "build/linux/debian_bullseye_%s-sysroot" % cpu) + ":headers": [
                path.join(root, "build/linux/debian_bullseye_%s-sysroot/usr/include" % cpu) + ":include",
                path.join(root, "build/linux/debian_bullseye_%s-sysroot/usr/lib" % cpu) + ":headers",
            ],
            path.join(root, "build/linux/debian_bullseye_%s-sysroot" % cpu) + ":link": [
                path.join(root, "build/linux/debian_bullseye_%s-sysroot" % cpu) + ":libs",
                path.join(root, "third_party/llvm-build/Release+Asserts/bin") + ":llddeps",
                # The following inputs are used for sanitizer builds.
                # It might be better to add them only for sanitizer builds if there is a performance issue.
                path.join(root, "third_party/llvm-build/Release+Asserts/lib/clang") + ":libs",
            ],
        })
        return inputs

    for cpu in __target_cpus(ctx):
        inputs = __add_sysroot_for_target_cpu(inputs, cpu)
    return inputs

linux_sysroot = module(
    "linux_sysroot",
    enabled = __enabled,
    filegroups = __filegroups,
    input_deps = __input_deps,
)
