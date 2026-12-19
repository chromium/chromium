#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""This script gets a build directory ready for rust-analyzer. Usage:

    python3 build/rust/rust_analyzer/refresh.py [build directory]

It is also run by the "12-refresh_rust_analyzer" task in VSCode. Its job is to:

1. Re-run `gn gen` with `--export-rust-project` in the build directory.
2. Build all proc macros in that directory.
3. Tell rust-analyzer to reload the project if anything changed (except for
   proc macros, which require a restart or the "Rebuild proc macros..."
   command in VSCode).

It needs to be re-run after a toolchain update, or if someone runs `gn gen`
or `gn args` by hand without `--export-rust-project`.
"""

import argparse
import os
import re
import subprocess
import sys
from typing import Any

import project

sys.path.append(os.path.join(project.SRC_ROOT, 'build'))
import gn_helpers


def get_gn_gen_command(build_ninja: str) -> str | None:
    """Return the command that GN stored in `build_ninja` for regenerating
    the build directory, with `--export-rust-project` added. Returns None if
    there isn't one."""
    # GN stores the regeneration command near the top of `build.ninja`.
    # See refresh_unittest.py for an example of the format.
    try:
        with open(build_ninja, encoding='utf-8') as f:
            head = [f.readline() for _ in range(20)]
    except OSError:
        return None
    for line, next_line in zip(head, head[1:]):
        key, _, gn_command = next_line.partition('=')
        if line.strip() == 'rule gn' and key.strip() == 'command':
            break
    else:
        return None
    # Ninja escapes "$" as "$$".
    gn_command = gn_command.strip().replace('$$', '$')
    # These are only meant for when Ninja runs the command.
    gn_command = re.sub(r' (-q|--regeneration)(?= |$)', '', gn_command)

    if not re.search(r' --export-rust-project( |$)', gn_command):
        gn_command += ' --export-rust-project'
    return gn_command


def get_proc_macro_libraries(
    rust_project: dict[str, Any], out_dir: str
) -> list[str]:
    """Return the paths of the proc macro libraries listed in `rust_project`,
    relative to `out_dir`. These are also the targets that build them."""
    libraries: set[str] = set()
    for crate in rust_project['crates']:
        library = crate.get('proc_macro_dylib_path')
        if library:
            libraries.add(os.path.relpath(library, out_dir))
    # Sort the libraries so the return value is deterministic.
    return sorted(libraries)


def refresh(paths: project.Paths, out_dir_name: str) -> None:
    """Regenerate `rust-project.json` and build the proc macros in the build
    directory recorded as `out_dir_name`, then tell rust-analyzer to reload
    if anything changed."""
    out_dir = paths.resolve_out_dir(out_dir_name)
    print(f'Refreshing rust-analyzer for {out_dir_name}.', flush=True)

    gn_command = get_gn_gen_command(os.path.join(out_dir, 'build.ninja'))
    if not gn_command:
        raise project.UserError(
            f'{out_dir_name} is missing build.ninja, or a generation '
            f'command. Run `gn gen {out_dir_name}` first.'
        )

    # The command uses paths relative to the build directory.
    os.chdir(out_dir)
    print('+ ' + gn_command, flush=True)
    # Run it the way Ninja would: through the shell, except on Windows.
    if subprocess.call(gn_command, shell=(os.name != 'nt')) != 0:
        raise project.UserError('gn gen failed.')

    rust_project = project.read_rust_project(paths, out_dir_name)
    targets = get_proc_macro_libraries(rust_project, out_dir)
    build_failed = False
    # With no targets, the build tool would build everything.
    if targets:
        print(f'Building {len(targets)} proc macros.', flush=True)
        # Pass `-k 0` so if one macro doesn't compile, we still build the rest.
        build_command = (
            gn_helpers.CreateBuildCommand(out_dir) + ['-k', '0'] + targets
        )
        build_failed = subprocess.call(build_command) != 0

    # The stamp file is created the first time rust-analyzer loads the project.
    never_loaded = project.read_stamp_file(paths) is None
    if not never_loaded:
        # We do this even if the build failed, so that rust-analyzer picks up
        # the project that `gn gen` just wrote.
        project.sync_rust_analyzer(paths, out_dir_name)
    if build_failed:
        raise project.UserError('Not everything could be built.')
    print('Done.')
    if never_loaded:
        print(
            'rust-analyzer will start watching for changes the next time you '
            'open a Rust file (or re-open an already-open one).'
        )
    else:
        print(
            'If a proc macro was rebuilt, restart rust-analyzer to use the '
            'new version.'
        )


def _parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description='Prepares a build directory for use with rust-analyzer. '
        'See the top of this file.'
    )
    parser.add_argument(
        'out_dir',
        nargs='?',
        help='build directory to use from now on, e.g. out/Default '
        '(default: the one given last time this script was run)',
    )
    return parser.parse_args()


def main() -> int:
    args = _parse_args()
    paths = project.Paths()
    try:
        if args.out_dir:
            out_dir_name = project.record_out_dir(paths, args.out_dir)
        else:
            out_dir_name = project.get_last_out_dir(paths)
        refresh(paths, out_dir_name)
    except project.UserError as e:
        print(f'refresh.py: {e}', file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130
    return 0


if __name__ == '__main__':
    sys.exit(main())
