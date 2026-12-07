#!/usr/bin/env python3

# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import pathlib
import subprocess
import sys

from rustc_wrapper import (
    ExpandNestedRustStyleRspFiles,
    HandleReturnCode,
    LoadRustEnvAndFlags,
)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument(
        '--cpp-api-from-rust-exe-path', required=True, type=pathlib.Path
    )
    # `--rustc-env-and-flags` is not used when generating bindings for a
    # prebuilt stdlib in the sysroot.
    parser.add_argument('--rustc-env-and-flags', type=pathlib.Path)
    parser.add_argument('args', metavar='ARG', nargs='+')
    args = parser.parse_args()

    crubit_extra_args = []
    if args.rustc_env_and_flags:
        (_, rustflags) = LoadRustEnvAndFlags(args.rustc_env_and_flags)
        expanded_rustflags = ExpandNestedRustStyleRspFiles(rustflags)

        # Most `rustc_env_and_flags` are not needed when invoking Crubit in
        # `--enable-rmeta-interface=true` mode (which is always, unconditionally
        # done by `cpp_api_from_rust.gni`).  We only forward `-L` search paths
        # (not `--extern` or `rustenv`) to avoid the problems from
        # https://crbug.com/593513312.
        parser2 = argparse.ArgumentParser(add_help=False, allow_abbrev=False)
        parser2.add_argument('-L', action='append', default=[])
        known, _ = parser2.parse_known_args(expanded_rustflags)
        crubit_extra_args = [f'-L{x}' for x in known.L]

    crubit_args = [*args.args, *crubit_extra_args]

    r = subprocess.run(
        [args.cpp_api_from_rust_exe_path, *crubit_args],
        check=False,
    )
    HandleReturnCode(r)
    return 0


if __name__ == '__main__':
    sys.exit(main())
