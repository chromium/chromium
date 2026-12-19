# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Shared helpers for managing the rust-analyzer build directory and reading
GN's `rust-project.json` file.

Its major responsibilities are caching and reading the last-used build
directory in `//.cache/rust-analyzer` and reading GN's generated project file.
"""

import json
import os
from typing import Any

_HERE = os.path.dirname(os.path.realpath(__file__))
SRC_ROOT = os.path.normpath(
    os.path.join(_HERE, os.pardir, os.pardir, os.pardir)
)

_HOW_TO_REFRESH = (
    'In VSCode, run task "12-refresh_rust_analyzer", or run '
    '`python3 build/rust/rust_analyzer/refresh.py <build directory>`.'
)


class UserError(Exception):
    """An error that the user needs to fix."""


class Paths:
    """This class bundles together the locations of various files that these
    scripts read and write. See `__init__` for a full list.

    It can be easily reused for tests by passing a temporary directory as
    `src_root`."""

    def __init__(self, src_root: str = SRC_ROOT) -> None:
        self.src_root = src_root
        # Where the scripts keep their state. Git ignores `//.cache`.
        self.state_dir = os.path.join(src_root, '.cache', 'rust-analyzer')
        # Holds the build directory that was last passed to refresh.py.
        self.out_dir_file = os.path.join(self.state_dir, 'out_dir')

    def resolve_out_dir(self, out_dir_name: str) -> str:
        """Return the absolute path of the build directory recorded as
        `out_dir_name`. Symlinks are resolved, to match the paths GN writes."""
        return os.path.realpath(os.path.join(self.src_root, out_dir_name))


def _is_under(path: str, directory: str) -> bool:
    """Check if `path` is inside `directory`. Both must be absolute and
    normalized paths. Symlinks are not resolved."""
    path = os.path.normcase(path)
    directory = os.path.join(os.path.normcase(directory), '')
    return path.startswith(directory)


def record_out_dir(paths: Paths, out_dir: str) -> str:
    """Record `out_dir` as the build directory rust-analyzer should use going
    forward, and return its name without resolving symlinks.

    Raises `UserError` if `out_dir` isn't a build directory.
    """
    out_dir = os.path.abspath(out_dir)
    if not os.path.isfile(os.path.join(out_dir, 'args.gn')):
        raise UserError(
            f'{out_dir} is not a build directory. Create it first, for '
            'example with `gn gen`.'
        )

    out_dir_name = out_dir
    if _is_under(out_dir, paths.src_root):
        out_dir_name = os.path.relpath(out_dir, paths.src_root).replace(
            os.sep, '/'
        )

    os.makedirs(paths.state_dir, exist_ok=True)
    with open(paths.out_dir_file, 'w', encoding='utf-8') as f:
        f.write(out_dir_name + '\n')
    return out_dir_name


def get_last_out_dir(paths: Paths) -> str:
    """Return the name recorded by `record_out_dir`. Raises `UserError` if
    there isn't one yet."""
    try:
        with open(paths.out_dir_file, encoding='utf-8') as f:
            out_dir_name = f.read().strip()
    except OSError:
        out_dir_name = ''
    if not out_dir_name:
        raise UserError(
            'No build directory has been chosen yet. ' + _HOW_TO_REFRESH
        )
    return out_dir_name


def read_rust_project(paths: Paths, out_dir_name: str) -> dict[str, Any]:
    """Return the contents of `rust-project.json` in the build directory
    recorded as `out_dir_name`. Raises `UserError` if it can't be read."""
    rust_project_file = os.path.join(
        paths.resolve_out_dir(out_dir_name), 'rust-project.json'
    )
    try:
        with open(rust_project_file, encoding='utf-8') as f:
            return json.load(f)
    except (OSError, ValueError):
        raise UserError(
            f'{out_dir_name} has no rust-project.json that can be read. '
            + _HOW_TO_REFRESH
        ) from None
