#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Verifies that WebUI custom elements and mixins have matching unit tests.

Reads one or more production `build_ts_manifest.json` files produced by
`build_webui()`'s `:build_ts` target, finds every custom element (compiled
`.js` files calling `customElements.define()`) and mixin (`*_mixin.js` /
`*_mixin_lit.js`), and checks that each has a corresponding `<name>_test.ts`
and/or `<name>_focus_test.ts` file in the test target's `files` list (or is
explicitly listed in `excluded_files`).

When multiple production files share a basename (e.g. `a/foo.ts` and
`b/foo.ts`), disambiguated test paths are required: either mirroring the
relative directory (`a/foo_test.ts`) or flattened with underscores
(`a_foo_test.ts`). Fails on duplicate manifests, colliding relative paths
across manifests, or invalid/duplicate/stale entries in `excluded_files`.
"""

import argparse
from collections import Counter
from dataclasses import dataclass
import json
import posixpath
import re
import shlex
import sys

# Match strings and line comments in group 1 (preserved) and block comments
# outside group 1 (stripped) so '/*' inside a string literal is not treated as
# the start of a block comment.
_COMMENT_OR_STRING_RE = re.compile(
  r'("(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|`(?:\\.|[^`\\])*`|//[^\n]*)'
  r'|/\*.*?\*/',
  re.DOTALL,
)
_CUSTOM_ELEMENT_RE = re.compile(
  r'^[ \t]*(?:window\.)?customElements\.define\s*\(', re.MULTILINE
)


@dataclass(frozen=True)
class RequiredUnit:
  rel_ts: str
  rel_stem: str
  basename_stem: str
  kind: str


def _normalize_rel_path(path: str) -> str:
  return posixpath.normpath(path.replace('\\', '/'))


def _collect_required_units(
  manifest_paths: list[str],
) -> tuple[list[RequiredUnit], list[str]]:
  required: list[RequiredUnit] = []
  errors: list[str] = []
  seen_manifests: set[str] = set()
  seen_rel_ts: dict[str, str] = {}

  for manifest_path in manifest_paths:
    norm_manifest = _normalize_rel_path(manifest_path)
    if norm_manifest in seen_manifests:
      errors.append(
        f'Duplicate manifest in check_unit_tests_deps: {norm_manifest}'
      )
      continue
    seen_manifests.add(norm_manifest)

    with open(manifest_path, 'r', encoding='utf-8') as f:
      manifest = json.load(f)

    base_dir = _normalize_rel_path(manifest['base_dir'])
    js_files = sorted(
      {
        _normalize_rel_path(entry)
        for entry in manifest.get('files', [])
        if entry.endswith('.js')
        and not entry.endswith(('.html.js', '.css.js', '.mojom-webui.js'))
      }
    )

    for rel_js in js_files:
      rel_stem = rel_js[: -len('.js')]
      basename_stem = posixpath.basename(rel_stem)

      if basename_stem.endswith(('_mixin', '_mixin_lit')):
        kind = 'mixin'
      else:
        js_path = posixpath.join(base_dir, rel_js)
        with open(js_path, 'r', encoding='utf-8') as f:
          content = _COMMENT_OR_STRING_RE.sub(
            lambda m: m.group(1) or '', f.read()
          )
          if not _CUSTOM_ELEMENT_RE.search(content):
            continue
        kind = 'element'

      rel_ts = f'{rel_stem}.ts'
      if rel_ts in seen_rel_ts:
        errors.append(
          f'Colliding file path "{rel_ts}" across check_unit_tests_deps '
          f'manifests ({seen_rel_ts[rel_ts]} and {norm_manifest}).'
        )
        continue
      seen_rel_ts[rel_ts] = norm_manifest

      required.append(
        RequiredUnit(
          rel_ts=rel_ts,
          rel_stem=rel_stem,
          basename_stem=basename_stem,
          kind=kind,
        )
      )

  return sorted(required, key=lambda u: u.rel_ts), errors


def _expected_test_candidates(
  unit: RequiredUnit, require_rel_path: bool
) -> tuple[str, ...]:
  if not require_rel_path:
    return (
      f'{unit.basename_stem}_test.ts',
      f'{unit.basename_stem}_focus_test.ts',
    )
  candidates = [f'{unit.rel_stem}_test.ts', f'{unit.rel_stem}_focus_test.ts']
  if '/' in unit.rel_stem:
    flat_stem = unit.rel_stem.replace('/', '_')
    candidates.extend([f'{flat_stem}_test.ts', f'{flat_stem}_focus_test.ts'])
  return tuple(candidates)


def _validate_exclusions(
  excluded_files: list[str], required_paths: set[str]
) -> tuple[set[str], list[str]]:
  normalized = [_normalize_rel_path(f) for f in excluded_files]
  counts = Counter(normalized)
  excluded_set = set(normalized)
  errors: list[str] = []

  duplicates = sorted(f for f, count in counts.items() if count > 1)
  if duplicates:
    errors.append(
      'Duplicate entries in check_unit_tests_excluded_files:\n  '
      + '\n  '.join(duplicates)
    )

  unknown = sorted(f for f in excluded_set if f not in required_paths)
  if unknown:
    errors.append(
      'Invalid or obsolete entries in check_unit_tests_excluded_files '
      '(not found as a required element/mixin in the production manifests):\n  '
      + '\n  '.join(unknown)
    )

  return excluded_set, errors


def check_unit_tests(
  manifest_paths: list[str],
  test_files: list[str],
  excluded_files: list[str],
) -> list[str]:
  required_units, errors = _collect_required_units(manifest_paths)
  normalized_test_paths = {_normalize_rel_path(f) for f in test_files}
  test_basenames = {posixpath.basename(p) for p in normalized_test_paths}
  stem_counts = Counter(u.basename_stem for u in required_units)

  excluded_set, exclusion_errors = _validate_exclusions(
    excluded_files, {u.rel_ts for u in required_units}
  )
  errors.extend(exclusion_errors)

  missing_lines: list[str] = []
  stale_exclusions: list[str] = []

  for unit in required_units:
    require_rel_path = stem_counts[unit.basename_stem] > 1
    candidates = _expected_test_candidates(unit, require_rel_path)
    haystack = normalized_test_paths if require_rel_path else test_basenames
    has_test = any(c in haystack for c in candidates)

    if unit.rel_ts in excluded_set:
      if has_test:
        stale_exclusions.append(unit.rel_ts)
    elif not has_test:
      expected = f'{candidates[0]} and/or {candidates[1]}'
      if len(candidates) > 2:
        expected += f' (or {candidates[2]} / {candidates[3]})'
      missing_lines.append(
        f'{unit.rel_ts} ({unit.kind}) -> expected {expected}'
      )

  if stale_exclusions:
    errors.append(
      'Stale entries in check_unit_tests_excluded_files (matching unit test '
      'already exists; please remove from exclusions):\n  '
      + '\n  '.join(stale_exclusions)
    )

  if missing_lines:
    errors.append(
      'Missing unit test files for the following WebUI elements/mixins:\n  '
      + '\n  '.join(missing_lines)
      + '\nEach custom element and mixin must have a corresponding '
      '<name>_test.ts and/or <name>_focus_test.ts file listed in '
      'build_webui_tests.files (or be explicitly listed in '
      'check_unit_tests_excluded_files).'
    )

  return errors


def main(argv: list[str]) -> None:
  parser = argparse.ArgumentParser()
  parser.add_argument('--prod_manifests', nargs='+', required=True)
  parser.add_argument('--test_files_file')
  parser.add_argument('--excluded_files', nargs='*', default=[])
  parser.add_argument('--out_file', required=True)
  args = parser.parse_args(argv)

  test_files: list[str] = []
  if args.test_files_file:
    with open(args.test_files_file, 'r', encoding='utf-8') as f:
      test_files = shlex.split(f.read())

  errors = check_unit_tests(
    args.prod_manifests, test_files, args.excluded_files
  )
  if errors:
    for error in errors:
      print(f'Error: {error}', file=sys.stderr)
    sys.exit(1)

  with open(args.out_file, 'w', newline='\n', encoding='utf-8') as f:
    f.write('OK')


if __name__ == '__main__':
  main(sys.argv[1:])
