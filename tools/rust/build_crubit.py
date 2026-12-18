#!/usr/bin/env python3
# Copyright 2022 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
'''Builds the Crubit tools.

Builds the Crubit tools for generating Rust/C++ FFI bindings.

This script must be run after //tools/rust/build_rust.py as it uses the outputs
of that script in the compilation of Crubit. In particular it uses:
- The rust toolchain binaries and libraries in `RUST_TOOLCHAIN_OUT_DIR`.
- The LLVM and Clang libraries and headers in `RUST_HOST_LLVM_INSTALL_DIR`.
- The `//third_party/llvm` checkout that those libraries were built from (its
  `git-commit-info` file provides `CRUBIT_LLVM_DEV_DATE`).
- On Windows, the `zlib.lib` and `libxml2s.lib` that the same run produced.
- On Linux, the Debian sysroot that the same run downloaded.

This script:
- Clones the Crubit repository, checks out a defined revision.
- Builds Crubit's `cc_bindings_from_rs` and `rs_bindings_from_cc` using Cargo.
- Copies the built tools into `RUST_TOOLCHAIN_OUT_DIR`, along with Crubit's
  support library.
'''

import argparse
import contextlib
import os
import re
import shutil
import subprocess
import sys
import tempfile

# Get variables and helpers from `//tools/clang/scripts/build.py`.
sys.path.append(
    os.path.join(
        os.path.dirname(os.path.abspath(__file__)), '..', 'clang', 'scripts'
    )
)
from build import (
    DEFAULT_MACOSX_DEPLOYMENT_TARGET,
    GIT_COMMIT_INFO_FILENAME,
    LLVM_DIR,
    AddZlibToPath,
    CheckoutGitRepo,
    GetLatestCommit,
    GetLibXml2Dirs,
)

from build_rust import GetMacSdkPath, RUST_HOST_LLVM_INSTALL_DIR
from host_tools import (
    EXE,
    GetHostCargoEnv,
    RunHostCargo,
)
from update_rust import CHROMIUM_DIR, CRUBIT_REVISION, RUST_TOOLCHAIN_OUT_DIR

########################################################################
# Constants.

CRUBIT_GIT = (
    'https://chromium.googlesource.com/external/github.com/google/crubit'
)

CRUBIT_SRC_DIR = os.path.join(
    CHROMIUM_DIR, 'third_party', 'rust-toolchain-intermediate', 'crubit'
)

# The Crubit binaries that this script builds and installs.  All are members
# of the root cargo workspace (see Crubit's `Cargo.toml`).
CRUBIT_BINS = ['cc_bindings_from_rs', 'rs_bindings_from_cc']

# One argument per binary that makes it start, print a short text, and exit
# with 0 (see `SmokeTestCrubit`).
SMOKE_TEST_ARGS = {
    'cc_bindings_from_rs': '--help',
    'rs_bindings_from_cc': '--version',
}

########################################################################
# Platform helpers.

IS_WIN = sys.platform == 'win32'
IS_MAC = sys.platform == 'darwin'
IS_LINUX = sys.platform.startswith('linux')


########################################################################
# Crubit repository helpers.


def GetLatestCrubitCommit():
    """Get the latest commit hash in the Crubit repo."""
    return GetLatestCommit(CRUBIT_GIT, 'refs/heads/upstream/main')


########################################################################
# Rustflags.


def GetRustcDriverRpathFlags():
    """Returns rustflags that help `cc_bindings_from_rs` find `rustc_driver`.

    We need to help the runtime linker find the path to
    `librustc_driver-xxxxxxxxxxxxxxxx.so`.  This mimics how `rustc` is built
    as seen in
    https://github.com/rust-lang/rust/blob/b889870082dd0b0e3594bbfbebb4545d54710829/src/bootstrap/src/core/builder/cargo.rs#L285-L306
    See also https://crbug.com/460482110#comment14 - #comment16

    `rs_bindings_from_cc` does not link `rustc_driver`, so for that binary
    these flags are inert.
    """
    if IS_WIN:
        return []
    if IS_MAC:
        return [
            '-Zosx-rpath-install-name',
            '-Clink-args=-Wl,-rpath,@loader_path/../lib',
        ]
    return [
        '-Clink-args=-Wl,-z,origin',
        '-Clink-args=-Wl,-rpath,$ORIGIN/../lib',
    ]


def GetCxxRuntimeRustFlags():
    """Returns rustflags that link the C++ standard library.

    `rs_bindings_from_cc` has C++ code, and it links the static Clang libraries
    from `RUST_HOST_LLVM_INSTALL_DIR`.  Note that Chromium's host LLVM is built
    against libstdc++ on Linux, unlike Crubit's OSS build, which uses libc++.
    `cc_bindings_from_rs` has no C++ code, so these flags are inert for it.

    `-stdlib=` is not needed here: `rustc` passes `-nodefaultlibs` to the
    linker driver, so the driver adds no C++ library.
    """
    if IS_LINUX:
        # Link libstdc++ statically, like `rustc` (`static-libstdcpp` in
        # `config.toml.template`) and Clang (`LLVM_STATIC_LINK_CXX_STDLIB` in
        # `build.py`).  `-static-libstdc++` would have no effect, because of
        # `-nodefaultlibs`.  `SetUpCargoEnv` stops the `cc` crate from linking
        # the shared libstdc++ (via `CXXSTDLIB`).
        return ['-Clink-arg=-l:libstdc++.a']
    if IS_MAC:
        # The system libc++ (the macOS SDK has no static libc++), like
        # `rustc` and Clang.
        return ['-Clink-arg=-lc++']
    # On Windows, the objects built with `/MT` already ask for the static
    # MSVC STL (`/DEFAULTLIB`), and `lld-link` finds it through `LIB`.
    return []


def GetNativeLibsRustFlags():
    """Returns rustflags needed to link native libs on Windows.

    See https://crbug.com/481661885 to learn why adding `zlib.lib` and
    `libxml2s.lib` paths is required to build Crubit binaries on Windows when
    using a Chromium-built Rust sysroot.

    Both libraries are built by the prerequisite `build_rust.py` run (zlib
    directly, libxml2 as part of the LLVM build), so we only compute their
    paths here.  In particular `AddZlibToPath(dry_run=False)` must not be used:
    it deletes and rebuilds zlib, and leaves the process CWD inside `zlib_dir`.
    """
    if not IS_WIN:
        # No native libs needed on other platforms:
        return []

    libxml2_lib_dir = GetLibXml2Dirs().lib_dir
    zlib_lib_dir = AddZlibToPath(dry_run=True)
    # Neither `dry_run=True` nor `GetLibXml2Dirs` checks that the libraries are
    # really there, so verify here - otherwise a missing prerequisite shows up
    # much later as an obscure linker error.
    for lib in [
        os.path.join(zlib_lib_dir, 'zlib.lib'),
        os.path.join(libxml2_lib_dir, 'libxml2s.lib'),
    ]:
        if not os.path.exists(lib):
            raise RuntimeError(
                f'{lib} not found.  Run `tools/rust/build_rust.py` first.'
            )

    return [
        f'-Clink-arg=/LIBPATH:{libxml2_lib_dir}',
        f'-Clink-arg=/LIBPATH:{zlib_lib_dir}',
    ]


def GetCrubitRustFlags():
    """Returns the Crubit-specific rustflags.

    `BuildCrubitBinaries` adds them to the rustflags that `GetHostCargoEnv`
    uses for all host tools.

    `cc_bindings_from_rs` and `rs_bindings_from_cc` are members of the same
    cargo workspace and share many dependencies (clap, syn, quote, ...).  Cargo
    keys its fingerprints on `RUSTFLAGS`, so building the two with different
    flags would compile every shared dependency twice.  We therefore use one
    flag set for both, which also lets a single `cargo build` produce both
    binaries.  Each group of flags is needed by both binaries, or is inert for
    one of them.
    """
    return (
        GetRustcDriverRpathFlags()
        + GetCxxRuntimeRustFlags()
        + GetNativeLibsRustFlags()
    )


########################################################################
# Build environment.


def GetLlvmDevDate():
    """Returns the UTC commit date (YYYYMMDD) of the LLVM used to build Crubit.

    Crubit's C++ code needs `-DCRUBIT_LLVM_DEV_DATE` to pick the right Clang
    APIs (see `rs_bindings_from_cc/clang_compat_macros.h`).

    The date describes the `//third_party/llvm` checkout - the same sources
    that `build_rust.py` used to build the Clang libraries in
    `RUST_HOST_LLVM_INSTALL_DIR`.  Note that this is deliberately *not*
    `CLANG_REVISION`: `build_rust.py --llvm-force-head-revision` leaves the
    checkout at a newer commit, and Crubit must agree with the headers that
    are actually in use.

    We read the date from the file that `//tools/clang/scripts/build.py`
    writes when it checks LLVM out, rather than from git or from a Gitiles
    query.  The checkout has no `.git` directory when it comes from a source
    tarball, and such builds may have no network access either.
    """
    info_file = os.path.join(LLVM_DIR, GIT_COMMIT_INFO_FILENAME)
    try:
        with open(info_file, encoding='utf-8') as f:
            # Line 3 is the UTC commit date in `YYYY-MM-DD` format.
            date = f.read().splitlines()[2]
    except (IndexError, OSError) as e:
        raise RuntimeError(
            f'Cannot read the LLVM commit date from {info_file}: {e}.  The '
            'file is written by `tools/clang/scripts/build.py` when it checks '
            'LLVM out, so re-run that script (without `--skip-checkout`) to '
            'create it.'
        ) from e
    if not re.fullmatch(r'\d{4}-\d{2}-\d{2}', date):
        raise RuntimeError(f'{info_file} has a malformed commit date: {date}')
    return date.replace('-', '')


########################################################################
# Building Crubit.


def SetUpCargoEnv(env):
    """Adds to `env` the settings that Crubit's cargo build scripts read.

    `env` comes from `GetHostCargoEnv`, which already makes the `cc` crate
    build the C++ parts of Crubit with the same compiler (`CC`/`CXX`/`AR`) and
    sysroot (`CFLAGS`/`CXXFLAGS`) that built the Clang libraries.

    The `CLANG_*` and `CRUBIT_LLVM_DEV_DATE` names below are Crubit's contract,
    not ours: they are read by `cargo/build/*.rs` in the Crubit checkout, and
    documented at
    https://crubit.rs/overview/cargo_build.html#rs_bindings_from_cc
    """
    # Where to find the Clang libraries that `rs_bindings_from_cc` links.
    env['CLANG_INCLUDE_PATH'] = os.path.join(
        RUST_HOST_LLVM_INSTALL_DIR, 'include'
    )
    env['CLANG_LIB_STATIC_PATH'] = os.path.join(
        RUST_HOST_LLVM_INSTALL_DIR, 'lib'
    )

    if IS_MAC:
        env['SDKROOT'] = GetMacSdkPath()
        env['MACOSX_DEPLOYMENT_TARGET'] = DEFAULT_MACOSX_DEPLOYMENT_TARGET

    if IS_LINUX:
        # Without this, the `cc` crate links the shared libstdc++.
        # `GetCxxRuntimeRustFlags` links the static one instead.
        env['CXXSTDLIB'] = ''

    llvm_dev_date = GetLlvmDevDate()
    print(f'Using CRUBIT_LLVM_DEV_DATE={llvm_dev_date}')
    cxxflags = [f'-DCRUBIT_LLVM_DEV_DATE={llvm_dev_date}']
    if IS_WIN:
        # The Clang and LLVM libraries are static, so their headers must not
        # declare the APIs as `__declspec(dllimport)`.  The Clang headers do
        # that unless `CLANG_BUILD_STATIC` is defined.  The LLVM headers do
        # that only if `llvm-config.h` defines
        # `LLVM_ENABLE_LLVM_EXPORT_ANNOTATIONS` (the Windows install does not
        # today) and `LLVM_BUILD_STATIC` is not defined.
        cxxflags += ['-DCLANG_BUILD_STATIC', '-DLLVM_BUILD_STATIC']
    env['CXXFLAGS'] += ' ' + ' '.join(cxxflags)


def BuildCrubitBinaries(env, target_dir):
    """Builds all of `CRUBIT_BINS`; exits if `cargo` fails.

    `env` comes from `GetHostCargoEnv` (and `SetUpCargoEnv`).
    """
    # All of `CRUBIT_BINS` are members of the root cargo workspace, so one
    # `cargo build` against the workspace manifest builds all of them.
    bins = ' and '.join(CRUBIT_BINS)
    print(f'Building {bins} ...')
    cargo_args = ['build', '--release', '--verbose']
    # Crubit checks in a `Cargo.lock`; build exactly the versions it pins.
    cargo_args += ['--locked']
    # `-p` stops cargo from enabling dependency features that only other
    # workspace members need.  Each binary has a package with the same name.
    for bin_name in CRUBIT_BINS:
        cargo_args += ['-p', bin_name, '--bin', bin_name]
    cargo_args += ['--target-dir', target_dir]
    workspace_cargo_toml = os.path.join(CRUBIT_SRC_DIR, 'Cargo.toml')
    cargo_args += ['--manifest-path', workspace_cargo_toml]
    env['RUSTFLAGS'] += ' ' + ' '.join(GetCrubitRustFlags())
    RunHostCargo(cargo_args, env)
    print(f'Building {bins} ... done.')


def InstallCrubit(release_dir):
    """Copies the built binaries and Crubit's support library into place."""
    print(f'Installing Crubit to {RUST_TOOLCHAIN_OUT_DIR} ...')
    os.makedirs(os.path.join(RUST_TOOLCHAIN_OUT_DIR, 'bin'), exist_ok=True)
    for bin_name in CRUBIT_BINS:
        bin_exe = bin_name + EXE
        print(f'    Copying {bin_exe} ...')
        shutil.copy(
            os.path.join(release_dir, bin_exe),
            os.path.join(RUST_TOOLCHAIN_OUT_DIR, 'bin', bin_exe),
        )

    # `crubit_target_dir` below helps ensure that Chromium can use the same
    # `#include` paths as other Crubit clients like google3 - e.g.
    # `#include "third_party/crubit/support/rs_std/slice_ref.h"`.
    print(f'Installing `crubit/support` to {RUST_TOOLCHAIN_OUT_DIR} ...')
    crubit_target_dir = os.path.join(
        RUST_TOOLCHAIN_OUT_DIR, 'lib', 'third_party', 'crubit'
    )
    for item in ['BUILD.gn', 'LICENSE', 'crubit.gni', 'support']:
        source_path = os.path.join(CRUBIT_SRC_DIR, item)
        target_path = os.path.join(crubit_target_dir, item)
        os.makedirs(os.path.dirname(target_path), exist_ok=True)
        if os.path.isdir(source_path):
            shutil.copytree(source_path, target_path, dirs_exist_ok=True)
        else:
            shutil.copy2(source_path, target_path)


def SmokeTestCrubit():
    """Runs each installed binary once, to find loader and start-up errors."""
    for bin_name in CRUBIT_BINS:
        exe = os.path.join(RUST_TOOLCHAIN_OUT_DIR, 'bin', bin_name + EXE)
        # Keep stderr: loader errors go there.
        subprocess.run(
            [exe, SMOKE_TEST_ARGS[bin_name]],
            stdout=subprocess.DEVNULL,
            check=True,
        )


def BuildCrubit(out_dir):
    target_dir = os.path.abspath(os.path.join(out_dir, 'target'))
    release_dir = os.path.join(target_dir, 'release')
    home_dir = os.path.join(target_dir, 'cargo_home')

    env = GetHostCargoEnv(cargo_home=home_dir)
    SetUpCargoEnv(env)

    BuildCrubitBinaries(env, target_dir)
    InstallCrubit(release_dir)
    SmokeTestCrubit()


def main():
    parser = argparse.ArgumentParser(
        description='Build and package Crubit tools'
    )
    parser.add_argument(
        '--skip-checkout',
        action='store_true',
        help=('skip checking out source code. Useful for trying localchanges'),
    )
    parser.add_argument(
        '--out-dir',
        help='cache artifacts in specified directory instead of a temp dir.',
    )
    parser.add_argument(
        '--crubit-force-head-revision',
        action='store_true',
        help=(
            'build the most recent commit of crubit '
            'instead of the current pinned version'
        ),
    )
    args = parser.parse_args()

    if args.crubit_force_head_revision:
        crubit_revision = GetLatestCrubitCommit()
    else:
        crubit_revision = CRUBIT_REVISION

    if not args.skip_checkout:
        CheckoutGitRepo('crubit', CRUBIT_GIT, crubit_revision, CRUBIT_SRC_DIR)

    with contextlib.ExitStack() as stack:
        out_dir = args.out_dir or stack.enter_context(
            tempfile.TemporaryDirectory()
        )
        BuildCrubit(out_dir)
    return 0


if __name__ == '__main__':
    sys.exit(main())
