#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""This script is run by rust-analyzer whenever a Rust file is saved:

    check.py <GN label> <saved file>

It compiles the crate with that label, using the flags from its last build,
and prints the compiler's errors and warnings ("diagnostics") as JSON, one
per line, so rust-analyzer can display them to the user.

If the project file has changed, it instead triggers a reload of the project.
This ensures rust-analyzer sees the most recent version of the project. Note
that unfortunately this skips the check, so diagnostics won't show up until
the next save.

Any compiler outputs go in `//.cache/rust-analyzer/check`, so this is safe
to run during a build.
"""

import argparse
import glob
import json
import os
import re
import shutil
import subprocess
import sys
from typing import Any

import project

sys.path.append(os.path.join(project.SRC_ROOT, 'build', 'rust', 'gni_impl'))
import rustc_wrapper

# Compiler errors which mean that the build directory is out of date:
#   E0460: A crate was rebuilt, but something that depends on it wasn't.
#   E0514: A crate was built by a different version of the compiler.
#   E0786: A crate's metadata is invalid.
_STALE_BUILD_ERRORS = frozenset(('E0460', 'E0514', 'E0786'))

# "Can't find crate". This one can also be a real mistake in the code.
_MISSING_CRATE_ERROR = 'E0463'

# The code of the warning for a crate that can't be checked until something
# is built. People can hide the warning by adding this to the
# `rust-analyzer.check.ignore` setting.
_NEEDS_BUILD_CODE = 'chromium::needs_build'

Diagnostic = dict[str, Any]
Span = dict[str, Any]


def find_flags_file(label: str) -> str | None:
    """Return the file with the flags that `label` was last built with, or
    None if it hasn't been built. The path is relative to the build
    directory, which must be the cwd."""
    target_dir, _, target_name = label.lstrip('/').partition(':')
    flags_file = os.path.join(
        'obj', *target_dir.split('/'), target_name + '.rustflags.json'
    )
    if os.path.exists(flags_file):
        return flags_file
    # The label doesn't say which toolchain built it. The non-default ones
    # build into `<toolchain>/obj/`.
    in_toolchains = sorted(
        glob.glob(os.path.join('*', glob.escape(flags_file)))
    )
    return in_toolchains[0] if in_toolchains else None


def _build_runs_clippy(flags_file: str) -> bool:
    """Check whether building this target also runs Clippy on it. The lint
    flags are passed even if Clippy isn't run, so we look for the Clippy step
    in the target's `.ninja` file, where GN lists it as a validation (`|@`)."""
    ninja_file = flags_file[: -len('.rustflags.json')] + '.ninja'
    try:
        with open(ninja_file, encoding='utf-8') as f:
            return re.search(r'\|@ .*_clippy\b', f.read()) is not None
    except OSError:
        return False


def _run_compiler(
    sysroot: str, flags_file: str, scratch_dir: str
) -> tuple[int, str]:
    """Compile a crate using the flags in `flags_file`. Returns the exit code
    and stderr."""
    env, flags = rustc_wrapper.LoadRustEnvAndFlags(flags_file)
    rustc_wrapper.PrepareRustEnvForExecution(env)
    compiler = 'clippy-driver' if _build_runs_clippy(flags_file) else 'rustc'
    if sys.platform == 'win32':
        compiler += '.exe'
    # We reuse this directory rather than making a temporary one, because
    # rust-analyzer may kill us if the user saves again before we can clean up.
    shutil.rmtree(scratch_dir, ignore_errors=True)
    os.makedirs(scratch_dir, exist_ok=True)
    result = subprocess.run(
        [
            os.path.join(sysroot, 'bin', compiler),
            *flags,
            '--emit=metadata',
            '--out-dir',
            scratch_dir,
            '--error-format=json',
        ],
        env=env,
        capture_output=True,
        encoding='utf-8',
        errors='replace',
        check=False,
    )
    return result.returncode, result.stderr


def _make_span_paths_absolute(span: Span, out_dir: str) -> Span:
    fixed = dict(span)
    file_name = span.get('file_name')
    if (
        file_name
        and not file_name.startswith('<')
        and not os.path.isabs(file_name)
    ):
        fixed['file_name'] = os.path.normpath(os.path.join(out_dir, file_name))
    if span.get('expansion'):
        expansion = dict(span['expansion'])
        for key in ('span', 'def_site_span'):
            if expansion.get(key):
                expansion[key] = _make_span_paths_absolute(
                    expansion[key], out_dir
                )
        fixed['expansion'] = expansion
    return fixed


def _make_paths_absolute(diagnostic: Diagnostic, out_dir: str) -> Diagnostic:
    """Return a copy of `diagnostic` with all `file_name` paths made absolute.
    The compiler prints them relative to the build directory, but rust-analyzer
    would resolve them against the project root."""
    fixed = dict(diagnostic)
    if diagnostic.get('spans'):
        fixed['spans'] = [
            _make_span_paths_absolute(span, out_dir)
            for span in diagnostic['spans']
        ]
    if diagnostic.get('children'):
        fixed['children'] = [
            _make_paths_absolute(child, out_dir)
            for child in diagnostic['children']
        ]
    return fixed


def _parse_diagnostics(
    stderr: str, out_dir: str
) -> tuple[list[Diagnostic], list[str]]:
    """Parse the compiler's stderr. Returns the diagnostics and any lines that
    weren't JSON messages."""
    diagnostics: list[Diagnostic] = []
    other_lines: list[str] = []
    for line in stderr.splitlines():
        message = None
        if line.startswith('{'):
            try:
                message = json.loads(line)
            except ValueError:
                pass
        message_type = (
            message.get('$message_type') if isinstance(message, dict) else None
        )
        if message_type is None:
            if line.strip():
                other_lines.append(line.strip())
        elif message_type == 'diagnostic':
            diagnostics.append(_make_paths_absolute(message, out_dir))
    return diagnostics, other_lines


def _get_error_code(diagnostic: Diagnostic) -> str | None:
    """Return the diagnostic's error code (e.g. 'E0308'), or None."""
    return (diagnostic.get('code') or {}).get('code')


def _make_help_message(text: str) -> Diagnostic:
    """Return a message to add to a diagnostic's `children`, which will be
    shown under the diagnostic's own message."""
    return {
        # Use a blank line to separate the two messages.
        'message': '\n' + text,
        'code': None,
        'level': 'help',
        'spans': [],
        'children': [],
        'rendered': None,
    }


def _make_warning(saved_file: str, text: str) -> Diagnostic:
    """Return a warning that covers all of `saved_file`. A diagnostic is
    the only way for a check to show a message in the editor."""
    return {
        '$message_type': 'diagnostic',
        'message': text,
        'code': {'code': _NEEDS_BUILD_CODE, 'explanation': None},
        'level': 'warning',
        'spans': [
            {
                'file_name': saved_file,
                'byte_start': 0,
                'byte_end': 1,
                # If you're trying to work with a million-line file, you have
                # bigger problems.
                'line_start': 1,
                'line_end': 1_000_000,
                'column_start': 1,
                'column_end': 1,
                'is_primary': True,
                'text': [],
            }
        ],
        'children': [
            _make_help_message(
                f'To hide this warning, add "{_NEEDS_BUILD_CODE}" to the '
                '`rust-analyzer.check.ignore` setting.'
            )
        ],
        'rendered': f'warning: {text}\n',
    }


def check(paths: project.Paths, label: str) -> list[Diagnostic]:
    """Compile the crate `label` and return the compiler's diagnostics.
    Raises `project.UserError` if it can't be checked."""
    out_dir_name = project.get_last_out_dir(paths)
    old_stamp = project.read_stamp_file(paths)
    fixed_up_rust_project = project.sync_rust_analyzer(paths, out_dir_name)
    if old_stamp is not None and project.read_stamp_file(paths) != old_stamp:
        # Rewriting the stamp file triggers a reload in rust-analyzer, which
        # cancels this check and clears its diagnostics, so skip compiling.
        return []
    out_dir = paths.resolve_out_dir(out_dir_name)
    # The recorded flags use paths relative to the build directory.
    os.chdir(out_dir)

    target = label.lstrip('/')
    if target.endswith('__proc_macro'):
        # These targets are internal; refresh.py builds all the proc macros.
        how_to_build = (
            'Refresh, then save again. To refresh, run task '
            '"12-refresh_rust_analyzer" (in VSCode), or run:\n\n'
            f'python3 build/rust/rust_analyzer/refresh.py {out_dir_name}'
        )
    else:
        how_to_build = (
            f'Build it and save again:\n\nautoninja -C {out_dir_name} {target}'
        )
    flags_file = find_flags_file(label)
    if not flags_file:
        raise project.UserError(
            f'{label} has not been built in {out_dir_name} yet. {how_to_build}'
        )

    sysroot = fixed_up_rust_project.get('sysroot') or os.path.join(
        paths.src_root, 'third_party', 'rust-toolchain'
    )
    scratch_dir = os.path.join(paths.state_dir, 'check')
    exit_code, stderr = _run_compiler(sysroot, flags_file, scratch_dir)
    diagnostics, other_lines = _parse_diagnostics(stderr, out_dir)

    error_codes = {_get_error_code(d) for d in diagnostics}
    if error_codes & _STALE_BUILD_ERRORS:
        raise project.UserError(
            f'The libraries that {label} depends on in {out_dir_name} are '
            f'missing or out of date. {how_to_build}'
        )
    for diagnostic in diagnostics:
        # This error could be real or merely require a rebuild, so append
        # a hint to the normal error message.
        if _get_error_code(diagnostic) == _MISSING_CRATE_ERROR:
            diagnostic['children'].append(
                _make_help_message(
                    f'The libraries in {out_dir_name} may be missing or out '
                    f'of date. {how_to_build}'
                )
            )

    def is_error(diagnostic: Diagnostic) -> bool:
        return (diagnostic.get('level') or '').startswith('error')

    # rust-analyzer ignores diagnostics that don't point at code. Those are
    # mostly summaries like "aborting due to 2 previous errors". If the compile
    # failed and _none_ of the errors had a location, rust-analyzer wouldn't
    # print anything, so we need to construct some error message for users.
    located = [d for d in diagnostics if d.get('spans')]
    if exit_code != 0 and not any(is_error(d) for d in located):
        # Report the first error the compiler printed, or just the first line
        # of output if there weren't any.
        unlocated = [d for d in diagnostics if not d.get('spans')]
        errors = [d for d in unlocated if is_error(d)]
        reasons = [str(d.get('message')) for d in errors + unlocated]
        reasons += other_lines + [f'exit code {exit_code}']
        raise project.UserError(f'{label} could not be checked: {reasons[0]}')
    return located


def _parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description='Checks a Rust crate for rust-analyzer. See the top of '
        'this file.'
    )
    parser.add_argument(
        'label', help='GN label of the crate, without toolchain'
    )
    parser.add_argument('saved_file', help='the file that was saved')
    return parser.parse_args()


def main() -> int:
    args = _parse_args()
    try:
        diagnostics = check(project.Paths(), args.label)
    except project.UserError as e:
        diagnostics = [
            _make_warning(args.saved_file, f'No compiler diagnostics: {e}')
        ]
    for diagnostic in diagnostics:
        print(json.dumps(diagnostic))
    return 0


if __name__ == '__main__':
    sys.exit(main())
