#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import contextlib
import io
import json
import os
import tempfile
import unittest

import check_unit_tests

_ELEMENT_JS = "customElements.define('test-el', class extends HTMLElement {});"
_UTILITY_JS = 'export function helper() { return 42; }'


class CheckUnitTestsTest(unittest.TestCase):
  def setUp(self):
    self._temp_dir = tempfile.TemporaryDirectory()

  def tearDown(self):
    self._temp_dir.cleanup()

  def _write_manifest(
    self, name: str, file_contents: dict[str, str], subdir: str = 'tsc'
  ) -> str:
    base_dir = os.path.join(self._temp_dir.name, subdir)
    for rel_path, content in file_contents.items():
      full_path = os.path.join(base_dir, rel_path.replace('\\', '/'))
      os.makedirs(os.path.dirname(full_path), exist_ok=True)
      with open(full_path, 'w', encoding='utf-8') as f:
        f.write(content)

    manifest_path = os.path.join(self._temp_dir.name, name)
    with open(manifest_path, 'w', encoding='utf-8') as f:
      json.dump({'base_dir': base_dir, 'files': list(file_contents.keys())}, f)
    return manifest_path

  def test_passing_elements_and_mixins(self):
    manifest = self._write_manifest(
      'build_ts_manifest.json',
      {
        'cr_button/cr_button.js': _ELEMENT_JS,
        'cr_button/cr_button.html.js': '',
        'cr_button/cr_button.css.js': '',
        # Element without .html.js or .css.js is still detected.
        'cr_splitter/cr_splitter.js': _ELEMENT_JS,
        'cr_tab_box/cr_tab_box.js': _ELEMENT_JS,
        'cr_ripple/cr_ripple_mixin.js': _UTILITY_JS,
        'i18n_mixin_lit.js': _UTILITY_JS,
        # Non-element / non-mixin files that should be ignored (even if their
        # contents contain customElements.define):
        'icons.html.js': _ELEMENT_JS,
        'cr_shared_style_lit.css.js': _ELEMENT_JS,
        'iconset_map.js': _UTILITY_JS,
        'foo.mojom-webui.js': _ELEMENT_JS,
      },
    )
    test_files = [
      'cr_button_test.ts',
      'cr_splitter_test.ts',
      'cr_tab_box_focus_test.ts',
      'cr_ripple_mixin_test.ts',
      'i18n_mixin_lit_test.ts',
      # Extra integration / utility test files are allowed.
      'app_integration_test.ts',
    ]
    errors = check_unit_tests.check_unit_tests([manifest], test_files, [])
    self.assertEqual([], errors)

  def test_custom_elements_define_comments_and_variants(self):
    manifest = self._write_manifest(
      'build_ts_manifest.json',
      {
        'line_comment.js': '// customElements.define("x-a", A);\n',
        'block_comment.js': (
          '/*\ncustomElements.define("x-b", B);\n*/\nexport const x = 1;\n'
        ),
        'window_el.js': 'window.customElements.define("x-w", W);\n',
        'indented_el.js': (
          'if (!customElements.get("x-i")) {\n'
          '  customElements.define("x-i", I);\n'
          '}\n'
        ),
        # '/*' inside a string literal before customElements.define() followed
        # by a later block comment must not swallow the define() call.
        'string_slash_star_el.js': (
          "const accept = '*/*';\n"
          'customElements.define("x-s", S);\n'
          '/* trailing comment */\n'
        ),
      },
    )
    errors = check_unit_tests.check_unit_tests([manifest], [], [])
    self.assertEqual(1, len(errors))
    self.assertIn('window_el.ts (element)', errors[0])
    self.assertIn('indented_el.ts (element)', errors[0])
    self.assertIn('string_slash_star_el.ts (element)', errors[0])
    self.assertNotIn('line_comment.ts', errors[0])
    self.assertNotIn('block_comment.ts', errors[0])

  def test_missing_element_and_mixin_tests(self):
    manifest = self._write_manifest(
      'build_ts_manifest.json',
      {
        'foo/foo.js': _ELEMENT_JS,
        'bar/bar.js': _ELEMENT_JS,
        'baz_mixin.js': _UTILITY_JS,
        'qux_mixin_lit.js': _UTILITY_JS,
        'helper.js': _UTILITY_JS,
      },
    )
    errors = check_unit_tests.check_unit_tests([manifest], ['foo_test.ts'], [])
    self.assertEqual(1, len(errors))
    self.assertIn(
      'bar/bar.ts (element) -> expected bar_test.ts and/or bar_focus_test.ts',
      errors[0],
    )
    self.assertIn(
      'baz_mixin.ts (mixin) -> expected baz_mixin_test.ts and/or '
      'baz_mixin_focus_test.ts',
      errors[0],
    )
    self.assertIn(
      'qux_mixin_lit.ts (mixin) -> expected qux_mixin_lit_test.ts and/or '
      'qux_mixin_lit_focus_test.ts',
      errors[0],
    )
    self.assertNotIn('foo/foo.ts', errors[0])
    self.assertNotIn('helper.ts', errors[0])

  def test_js_test_files_do_not_satisfy_check(self):
    manifest = self._write_manifest(
      'build_ts_manifest.json',
      {'foo/foo.js': _ELEMENT_JS},
    )
    errors = check_unit_tests.check_unit_tests(
      [manifest], ['foo_test.js', 'foo_focus_test.js'], []
    )
    self.assertEqual(1, len(errors))
    self.assertIn('foo/foo.ts (element)', errors[0])

  def test_excluded_files_allow_missing_tests(self):
    manifest = self._write_manifest(
      'build_ts_manifest.json',
      {
        'foo/foo.js': _ELEMENT_JS,
        'bar/bar.js': _ELEMENT_JS,
      },
    )
    errors = check_unit_tests.check_unit_tests(
      [manifest], ['foo_test.ts'], ['bar/bar.ts']
    )
    self.assertEqual([], errors)

  def test_stale_and_invalid_exclusions_fail(self):
    manifest = self._write_manifest(
      'build_ts_manifest.json',
      {
        'foo/foo.js': _ELEMENT_JS,
        'bar/bar.js': _ELEMENT_JS,
      },
    )
    errors = check_unit_tests.check_unit_tests(
      [manifest],
      ['foo_test.ts'],
      ['foo/foo.ts', 'nonexistent.ts', 'bar/bar.ts', 'bar/bar.ts'],
    )
    joined = '\n'.join(errors)
    self.assertIn('Duplicate entries', joined)
    self.assertIn('Invalid or obsolete entries', joined)
    self.assertIn('nonexistent.ts', joined)
    self.assertIn('Stale entries', joined)
    self.assertIn('foo/foo.ts', joined)

  def test_duplicate_manifests_and_colliding_paths_fail(self):
    m1 = self._write_manifest('m1.json', {'app.js': _ELEMENT_JS}, subdir='tsc1')
    m2 = self._write_manifest('m2.json', {'app.js': _ELEMENT_JS}, subdir='tsc2')

    dup_errors = check_unit_tests.check_unit_tests(
      [m1, m1], ['app_test.ts'], []
    )
    self.assertEqual(1, len(dup_errors))
    self.assertIn('Duplicate manifest', dup_errors[0])

    collision_errors = check_unit_tests.check_unit_tests(
      [m1, m2], ['app_test.ts'], []
    )
    self.assertEqual(1, len(collision_errors))
    self.assertIn('Colliding file path "app.ts"', collision_errors[0])

  def test_duplicate_basenames_require_disambiguated_paths(self):
    manifest = self._write_manifest(
      'build_ts_manifest.json',
      {
        'a/item.js': _ELEMENT_JS,
        'b/item.js': _ELEMENT_JS,
      },
    )
    # Flat item_test.ts is ambiguous and must not satisfy either nested item.
    errors = check_unit_tests.check_unit_tests([manifest], ['item_test.ts'], [])
    self.assertEqual(1, len(errors))
    self.assertIn(
      'expected a/item_test.ts and/or a/item_focus_test.ts '
      '(or a_item_test.ts / a_item_focus_test.ts)',
      errors[0],
    )
    self.assertIn(
      'expected b/item_test.ts and/or b/item_focus_test.ts '
      '(or b_item_test.ts / b_item_focus_test.ts)',
      errors[0],
    )

    # Mirrored relative-path test files satisfy both.
    errors = check_unit_tests.check_unit_tests(
      [manifest], ['a/item_test.ts', 'b/item_focus_test.ts'], []
    )
    self.assertEqual([], errors)

    # Flattened underscore-prefixed test files also satisfy both.
    errors = check_unit_tests.check_unit_tests(
      [manifest], ['a_item_test.ts', 'b_item_focus_test.ts'], []
    )
    self.assertEqual([], errors)

    # Mixing mirrored and flattened styles is also accepted.
    errors = check_unit_tests.check_unit_tests(
      [manifest], ['a/item_test.ts', 'b_item_focus_test.ts'], []
    )
    self.assertEqual([], errors)

  def test_root_and_nested_duplicate_basenames(self):
    manifest = self._write_manifest(
      'build_ts_manifest.json',
      {
        'item.js': _ELEMENT_JS,
        'sub/item.js': _ELEMENT_JS,
      },
    )
    # Root item_test.ts satisfies root item.ts, not sub/item.ts.
    errors = check_unit_tests.check_unit_tests([manifest], ['item_test.ts'], [])
    self.assertEqual(1, len(errors))
    self.assertNotIn('item.ts (element)', errors[0].replace('sub/item.ts', ''))
    self.assertIn(
      'sub/item.ts (element) -> expected sub/item_test.ts and/or '
      'sub/item_focus_test.ts (or sub_item_test.ts / sub_item_focus_test.ts)',
      errors[0],
    )

    # Root + flattened nested both pass.
    errors = check_unit_tests.check_unit_tests(
      [manifest], ['item_test.ts', 'sub_item_test.ts'], []
    )
    self.assertEqual([], errors)

  def test_windows_separators_and_multiple_manifests(self):
    m1 = self._write_manifest(
      'm1.json',
      {'sub\\alpha.js': _ELEMENT_JS},
      subdir='tsc1',
    )
    m2 = self._write_manifest(
      'm2.json',
      {'other\\beta_mixin.js': _UTILITY_JS},
      subdir='tsc2',
    )
    errors = check_unit_tests.check_unit_tests(
      [m1, m2],
      ['sub\\alpha_test.ts'],
      ['other\\beta_mixin.ts'],
    )
    self.assertEqual([], errors)

  def test_main_writes_ok_stamp_file(self):
    manifest = self._write_manifest(
      'build_ts_manifest.json',
      {'app.js': _ELEMENT_JS, 'bar/bar.js': _ELEMENT_JS},
    )
    test_files_file = os.path.join(self._temp_dir.name, 'test_files.rsp')
    # GN writes response_file_contents space-separated on a single line.
    with open(test_files_file, 'w', encoding='utf-8') as f:
      f.write('app_test.ts bar_focus_test.ts\r\n')
    out_file = os.path.join(self._temp_dir.name, 'out.txt')

    check_unit_tests.main(
      [
        '--prod_manifests',
        manifest,
        '--test_files_file',
        test_files_file,
        '--out_file',
        out_file,
      ]
    )
    with open(out_file, 'r', encoding='utf-8') as f:
      self.assertEqual('OK', f.read())

  def test_main_without_test_files_file_when_all_excluded(self):
    manifest = self._write_manifest(
      'build_ts_manifest.json',
      {'app.js': _ELEMENT_JS},
    )
    out_file = os.path.join(self._temp_dir.name, 'out.txt')

    check_unit_tests.main(
      [
        '--prod_manifests',
        manifest,
        '--excluded_files',
        'app.ts',
        '--out_file',
        out_file,
      ]
    )
    with open(out_file, 'r', encoding='utf-8') as f:
      self.assertEqual('OK', f.read())

  def test_main_failure_exits_and_skips_out_file(self):
    manifest = self._write_manifest(
      'build_ts_manifest.json',
      {'app.js': _ELEMENT_JS},
    )
    out_file = os.path.join(self._temp_dir.name, 'out.txt')
    stderr = io.StringIO()

    with (
      contextlib.redirect_stderr(stderr),
      self.assertRaises(SystemExit) as cm,
    ):
      check_unit_tests.main(
        [
          '--prod_manifests',
          manifest,
          '--out_file',
          out_file,
        ]
      )
    self.assertEqual(1, cm.exception.code)
    self.assertIn('app.ts', stderr.getvalue())
    self.assertFalse(os.path.exists(out_file))


if __name__ == '__main__':
  unittest.main()
