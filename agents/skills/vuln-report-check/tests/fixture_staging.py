# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Shared test helpers for staging `.js.txt` PoC fixtures under real names."""

import pathlib
import shutil

STORED_JS_SUFFIX = '.js.txt'


def staged_filename(stored_name: str) -> str:
    """Returns the real file name for a stored test fixture.

    JavaScript fixtures are stored as `<name>.js.txt`. The checks look at the
    file name, so the copy must use the `<name>.js` name a researcher would
    attach. Other names are returned unchanged.

    Args:
        stored_name: File name of the fixture as stored in `testdata/`.

    Returns:
        The name to use when copying the fixture for a test.
    """
    if stored_name.endswith(STORED_JS_SUFFIX):
        return f'{stored_name[: -len(STORED_JS_SUFFIX)]}.js'
    return stored_name


def stage_fixture_file(
    src_path: pathlib.Path | str,
    dst_dir: pathlib.Path | str,
    *,
    target_name: str | None = None,
) -> pathlib.Path:
    """Copies one fixture file into a folder under its real name.

    The copy is byte-for-byte the same, so the checks see exactly the stored
    content. Only the name changes (for example `poc.js.txt` to `poc.js`).

    Args:
        src_path: Path of the stored fixture file.
        dst_dir: Folder to copy the file into.
        target_name: Optional name to use instead of the real name. Lets a
            test submit the same fixture under a wrong name on purpose.

    Returns:
        Path of the copied file.
    """
    source = pathlib.Path(src_path)
    destination_dir = pathlib.Path(dst_dir)
    resolved_name = (
        target_name if target_name is not None else staged_filename(source.name)
    )
    destination = destination_dir / resolved_name
    shutil.copyfile(source, destination)
    return destination


def stage_fixture_dir(
    case_dir: pathlib.Path | str,
    dst_dir: pathlib.Path | str,
) -> pathlib.Path:
    """Copies every file in a fixture folder into another folder.

    Each file keeps its bytes and gets its real name, as in
    `stage_fixture_file`. Subfolders are skipped. Files are copied in sorted
    order so runs are repeatable.

    Args:
        case_dir: Folder that holds one test case's stored fixtures.
        dst_dir: Folder to copy the files into.

    Returns:
        Path of the destination folder.
    """
    source_dir = pathlib.Path(case_dir)
    destination_dir = pathlib.Path(dst_dir)
    for item in sorted(source_dir.iterdir()):
        if item.is_file():
            stage_fixture_file(item, destination_dir)
    return destination_dir
