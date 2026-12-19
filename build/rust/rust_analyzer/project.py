#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Shared helpers for managing the rust-analyzer build directory and reading
GN's `rust-project.json` file.

Its primary responsibilities are:

1. Caching and reading the last-used build directory in
   `//.cache/rust-analyzer`.
2. Translating GN's generated project into a format rust-analyzer can consume
   (see `fix_up_rust_project`).
3. Telling rust-analyzer to reload when the project changes, by rewriting a
   stamp file that it watches (see `sync_rust_analyzer`).
4. Feeding the translated project to rust-analyzer, which runs this file as a
   script (see `main`).

refresh.py also uses this file as a library.
"""

import hashlib
import json
import os
import sys
from typing import Any

_HERE = os.path.dirname(os.path.realpath(__file__))
SRC_ROOT = os.path.normpath(
    os.path.join(_HERE, os.pardir, os.pardir, os.pardir)
)

# Where the crates vendored from crates.io live, relative to `//`.
_VENDORED_CRATES_DIR = os.path.join(
    'third_party', 'rust', 'chromium_crates_io', 'vendor'
)

_HOW_TO_REFRESH = (
    'In VSCode, run task "12-refresh_rust_analyzer", or run '
    '`python3 build/rust/rust_analyzer/refresh.py <build directory>`.'
)

# The configuration options for a single crate. This is a json
# object, so the keys are fields like `root_module` and `deps`.
Crate = dict[str, Any]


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
        # rust-analyzer reloads the project when this file changes. It's
        # also referenced by the `filesToWatch` editor setting.
        self.stamp_file = os.path.join(self.state_dir, 'reload.stamp')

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


def _fix_up_crate(
    crate: Crate, out_dir: str, non_member_dirs: list[str], stamp_file: str
) -> Crate:
    """Return a copy of GN's description of `crate` that rust-analyzer can
    use."""
    fixed_up_crate = dict(crate)
    crate_root = os.path.normpath(crate['root_module'])

    # Workspace members are the crates people actually work on, i.e.
    # non-vendored code. rust-analyzer indexes them at startup and watches
    # their files thereafter.
    is_member = not any(_is_under(crate_root, d) for d in non_member_dirs)
    fixed_up_crate['is_workspace_member'] = is_member
    if is_member:
        fixed_up_crate['build'] = {
            'label': crate['label'],
            # Since we handle building through GN, the only important
            # property is that rust-analyzer reloads whenever this changes.
            'build_file': stamp_file,
            # rust-analyzer also accepts `bin` and `test`, but those don't
            # apply to chromium, so just always pass `lib`.
            'target_kind': 'lib',
        }
    else:
        # `cfg(test)` is hardly used in Chromium, but GN always lists it for
        # some reason. For members, rust-analyzer handles `test` itself.
        fixed_up_crate['cfg'] = [c for c in crate.get('cfg', ()) if c != 'test']

    env = dict(crate.get('env', {}))
    source = crate.get('source', {})
    # rust-analyzer uses the crate root's directory by default.
    include_dirs = list(
        source.get('include_dirs') or [os.path.dirname(crate_root) + os.sep]
    )
    if env.get('OUT_DIR'):
        # GN writes `OUT_DIR` relative to the build directory, but
        # rust-analyzer needs an absolute path.
        gen_dir = os.path.normpath(os.path.join(out_dir, env['OUT_DIR']))
        env['OUT_DIR'] = gen_dir
        normalized_include_dirs = {
            os.path.normcase(os.path.normpath(d)) for d in include_dirs
        }
        # rust-analyzer only reads files under a crate's `include_dirs`. GN
        # seems to omit `OUT_DIR` for crates with bindgen output, so we add it.
        if os.path.normcase(gen_dir) not in normalized_include_dirs:
            include_dirs.append(gen_dir + os.sep)
    # rust-analyzer doesn't watch directories that are missing when it loads
    # the project, so it won't notice when a later build creates them. By only
    # listing directories that exist now, we change the project when they get
    # generated, forcing a reload (see `sync_rust_analyzer`).
    fixed_up_crate['source'] = {
        'include_dirs': [d for d in include_dirs if os.path.isdir(d)],
        'exclude_dirs': source.get('exclude_dirs', []),
    }
    if env:
        fixed_up_crate['env'] = env
    return fixed_up_crate


def _drop_missing_crates(crates: list[Crate]) -> list[Crate]:
    """Filter out entries in `crates` that have a missing root .rs file.

    We need this because rust-analyzer disables live diagnostics while editing
    if any root files are missing. This is mostly a concern for generated code
    that hasn't been built yet."""
    return [
        crate
        for crate in crates
        if os.path.isfile(os.path.normpath(crate['root_module']))
    ]


def _renumber_crates(crates: list[Crate]) -> list[Crate]:
    """Return copies of `crates` whose deps refer to crates by position in
    this list.

    This is the format rust-analyzer expects. Any missing deps are omitted
    entirely."""
    positions = {
        crate['crate_id']: position for (position, crate) in enumerate(crates)
    }
    renumbered = []
    for position, crate in enumerate(crates):
        deps = [
            dict(dep, crate=positions[dep['crate']])
            for dep in crate.get('deps', ())
            if dep['crate'] in positions
        ]
        renumbered.append(dict(crate, crate_id=position, deps=deps))
    return renumbered


def fix_up_rust_project(
    rust_project: dict[str, Any], out_dir: str, src_root: str, stamp_file: str
) -> dict[str, Any]:
    """Return a copy of `rust_project` (the JSON file) that rust-analyzer can
    use. `out_dir` must be absolute, with symlinks resolved.

    Specifically, this:
    - Drops crates whose `root_module` file is missing from disk and renumbers
      the remaining crate indices.
    - Normalizes the `sysroot` path.
    - Marks crates outside the vendored crates directory and `sysroot` as
      workspace members.
    - Gives workspace members `build` metadata pointing at `stamp_file` and
      their GN label, and drops `cfg(test)` from non-members.
    - Resolves `OUT_DIR` env vars using `out_dir`, and adds them to
      `source.include_dirs`.
    - Drops include directories that are missing from disk.

    The format is described at
    https://rust-analyzer.github.io/book/non_cargo_based_projects.html.
    """
    fixed_up_rust_project = dict(rust_project)
    # GN refers to crates by position. We're going to reorder them, so use
    # each crate's initial position as an ID instead.
    crates = [
        dict(crate, crate_id=position)
        for (position, crate) in enumerate(rust_project['crates'])
    ]
    crates = _drop_missing_crates(crates)
    non_member_dirs = [os.path.join(src_root, _VENDORED_CRATES_DIR)]
    # GN writes `sysroot` with `..` in it.
    if rust_project.get('sysroot'):
        # The toolchain directory. It also has a few libraries that
        # Chromium builds, like Crubit's support code.
        sysroot = os.path.normpath(rust_project['sysroot'])
        fixed_up_rust_project['sysroot'] = sysroot
        non_member_dirs.append(sysroot)
    fixed_up_rust_project['crates'] = [
        _fix_up_crate(crate, out_dir, non_member_dirs, stamp_file)
        for crate in _renumber_crates(crates)
    ]
    return fixed_up_rust_project


def read_stamp_file(paths: Paths) -> str | None:
    """Return the contents of the stamp file, or None if it doesn't exist."""
    try:
        with open(paths.stamp_file, encoding='utf-8') as f:
            return f.read().strip()
    except OSError:
        return None


def _write_stamp_file(paths: Paths, project_hash: str) -> None:
    # Overwrite the file in place. If we renamed a new file over it,
    # rust-analyzer would keep watching the old one (at least on Linux).
    os.makedirs(paths.state_dir, exist_ok=True)
    with open(paths.stamp_file, 'w', encoding='utf-8') as f:
        f.write(project_hash + '\n')


def sync_rust_analyzer(paths: Paths, out_dir_name: str) -> dict[str, Any]:
    """Return the fixed-up project for the build directory recorded as
    `out_dir_name`. If it has changed, also rewrite the stamp file, which
    makes rust-analyzer run this script again to reload it.

    Raises `UserError` if `rust-project.json` can't be read.
    """
    fixed_up_rust_project = fix_up_rust_project(
        read_rust_project(paths, out_dir_name),
        paths.resolve_out_dir(out_dir_name),
        paths.src_root,
        paths.stamp_file,
    )
    project_json = json.dumps(fixed_up_rust_project, sort_keys=True)
    project_hash = hashlib.sha256(project_json.encode('utf-8')).hexdigest()[:16]
    if read_stamp_file(paths) != project_hash:
        _write_stamp_file(paths, project_hash)
    return fixed_up_rust_project


def _reply(**message: Any) -> None:
    print(json.dumps(message), flush=True)


def main() -> int:
    paths = Paths()
    try:
        out_dir_name = get_last_out_dir(paths)
        fixed_up_rust_project = sync_rust_analyzer(paths, out_dir_name)
    except UserError as e:
        # rust-analyzer shows this to the user, but won't run this script
        # again until another Rust file is opened.
        _reply(
            kind='error',
            error=f'{e} Then restart rust-analyzer.',
            source=None,
        )
        return 1
    except Exception as e:
        # Without a reply, rust-analyzer would wait forever.
        _reply(kind='error', error=f'project.py failed: {e!r}', source=None)
        raise

    # `buildfile` identifies the project, and its directory becomes the
    # project root, where rust-analyzer keeps the output of the last check.
    # Using the stamp file puts that in `//.cache`.
    _reply(
        kind='finished',
        buildfile=paths.stamp_file,
        project=fixed_up_rust_project,
    )
    return 0


if __name__ == '__main__':
    sys.exit(main())
