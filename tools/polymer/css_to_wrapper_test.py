#!/usr/bin/env python3
# Copyright 2022 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import css_to_wrapper
import os
import shutil
import tempfile
import unittest

_HERE_DIR = os.path.dirname(__file__)


class CssToWrapperTest(unittest.TestCase):
  def setUp(self):
    self._out_folder = None
    self.maxDiff = None

  def tearDown(self):
    if self._out_folder:
      shutil.rmtree(self._out_folder)

  def _read_out_file(self, file_name):
    assert self._out_folder
    with open(os.path.join(self._out_folder, file_name), 'r') as f:
      return f.read()

  def _run_test(
    self,
    css_file,
    wrapper_file,
    wrapper_file_expected,
    minify=False,
    use_js=False,
    extra_css_files=[],
    scheme=None,
  ):
    assert not self._out_folder
    self._out_folder = tempfile.mkdtemp(dir=_HERE_DIR)

    args = [
      '--in_folder',
      os.path.join(_HERE_DIR, 'tests'),
      '--out_folder',
      self._out_folder,
      '--in_files',
      css_file,
    ] + extra_css_files

    if minify:
      args.append('--minify')

    if use_js:
      args.append('--use_js')

    if scheme:
      args += ['--scheme', scheme]

    css_to_wrapper.main(args)

    actual_wrapper = self._read_out_file(wrapper_file)
    with open(
      os.path.join(_HERE_DIR, 'tests', wrapper_file_expected), 'r'
    ) as f:
      expected_wrapper = f.read()

    self.assertMultiLineEqual(str(expected_wrapper), str(actual_wrapper))

  def testCssToWrapperStylePolymer(self):
    self._run_test(
      'css_to_wrapper/foo_style.css',
      'css_to_wrapper/foo_style.css.ts',
      'css_to_wrapper/expected/foo_style.css.ts',
    )

  def testCssToWrapperStyleLit(self):
    self._run_test(
      'css_to_wrapper/foo_style_lit_only.css',
      'css_to_wrapper/foo_style_lit_only.css.ts',
      'css_to_wrapper/expected/foo_style_lit_only.css.ts',
    )

  # Test case where a Polymer style file is generated from the equivalent Lit
  # file.
  def testCssToWrapperStyleCopy(self):
    self._run_test(
      'css_to_wrapper/foo_style_copy.css',
      'css_to_wrapper/foo_style_copy.css.ts',
      'css_to_wrapper/expected/foo_style_copy.css.ts',
      # Need to pass the Lit file as well, to satisfy an
      # assertion in css_to_wrapper.py.
      extra_css_files=['css_to_wrapper/foo_style_copy_lit.css'],
    )

  def testCssToWrapperStyleNoIncludes(self):
    self._run_test(
      'css_to_wrapper/foo_no_includes_style.css',
      'css_to_wrapper/foo_no_includes_style.css.ts',
      'css_to_wrapper/expected/foo_no_includes_style.css.ts',
    )

  def testCssToWrapperVarsPolymer(self):
    self._run_test(
      'css_to_wrapper/foo_vars.css',
      'css_to_wrapper/foo_vars.css.ts',
      'css_to_wrapper/expected/foo_vars.css.ts',
    )

  def testCssToWrapperVarsLit(self):
    self._run_test(
      'css_to_wrapper/foo_vars_lit_only.css',
      'css_to_wrapper/foo_vars_lit_only.css.ts',
      'css_to_wrapper/expected/foo_vars.css.ts',
    )

  def testCssToWrapperMinify(self):
    self._run_test(
      'css_to_wrapper/css_features.css',
      'css_to_wrapper/css_features.css.ts',
      'css_to_wrapper/expected/css_features.min.css.ts',
      minify=True,
    )

  # Test case where a Polymer style file is generated from the equivalent Lit
  # file and minification is turned on.
  def testCssToWrapperCopyMinify(self):
    self._run_test(
      'css_to_wrapper/css_features_copy.css',
      'css_to_wrapper/css_features_copy.css.ts',
      'css_to_wrapper/expected/css_features_copy.min.css.ts',
      minify=True,
      # Need to pass the Lit file as well, to satisfy an
      # assertion in css_to_wrapper.py.
      extra_css_files=['css_to_wrapper/css_features_copy_lit.css'],
    )

  def testCssToWrapperUseJs(self):
    self._run_test(
      'css_to_wrapper/foo_style.css',
      'css_to_wrapper/foo_style.css.js',
      'css_to_wrapper/expected/foo_style.css.ts',
      use_js=True,
    )

  def testCssToWrapperSchemeRelative(self):
    self._run_test(
      'css_to_wrapper/foo_relative_style.css',
      'css_to_wrapper/foo_relative_style.css.ts',
      'css_to_wrapper/expected/foo_relative_style.css.ts',
    )

  def testCssToWrapperBackslashEscapes(self):
    for minify in [False, True]:
      with tempfile.TemporaryDirectory(dir=_HERE_DIR) as out_dir:
        args = [
          '--in_folder',
          os.path.join(_HERE_DIR, 'tests'),
          '--out_folder',
          out_dir,
          '--in_files',
          'css_to_wrapper/foo_backslash_lit.css',
        ]
        if minify:
          args.append('--minify')
        css_to_wrapper.main(args)
        out_path = os.path.join(
          out_dir, 'css_to_wrapper/foo_backslash_lit.css.ts'
        )
        with open(out_path, 'r', encoding='utf-8') as f:
          actual = f.read()
        expected_css = (
          ".sort-arrow::after{content:'\\\\25b2'}"
          if minify
          else ".sort-arrow::after {\n  content: '\\\\25b2';\n}"
        )
        self.assertIn(f'css`{expected_css}`', actual)

  def testCssToWrapperStyleLitSchemeChrome(self):
    self._run_test(
      'css_to_wrapper/foo_style_lit_only.css',
      'css_to_wrapper/foo_style_lit_only.css.ts',
      'css_to_wrapper/expected/foo_style_lit_only.css.ts',
      scheme='chrome',
    )

  def testCssToWrapperStyleLitSchemeRelative(self):
    self._run_test(
      'css_to_wrapper/foo_style_lit_only.css',
      'css_to_wrapper/foo_style_lit_only.css.ts',
      'css_to_wrapper/expected/foo_style_lit_only_relative.css.ts',
      scheme='relative',
    )

  def testCssToWrapperStyleLitSchemeRepoPaths(self):
    self._run_test(
      'css_to_wrapper/foo_style_lit_only.css',
      'css_to_wrapper/foo_style_lit_only.css.ts',
      'css_to_wrapper/expected/foo_style_lit_only_repo_paths.css.ts',
      scheme='repo_paths',
    )

  def testCssToWrapperVarsLitSchemeRepoPaths(self):
    self._run_test(
      'css_to_wrapper/foo_vars_lit_only.css',
      'css_to_wrapper/foo_vars_lit_only.css.ts',
      'css_to_wrapper/expected/foo_vars.css.ts',
      scheme='repo_paths',
    )

  def testCssToWrapperSchemeRepoPathsMetadataAndErrors(self):
    self._out_folder = tempfile.mkdtemp(dir=_HERE_DIR)
    in_dir = os.path.join(self._out_folder, 'in')
    out_dir = os.path.join(self._out_folder, 'out')
    os.makedirs(in_dir)
    os.makedirs(out_dir)

    # CLI --scheme=repo_paths supports repo-relative #import/#include
    # directives.
    with open(os.path.join(in_dir, 'repo_lit.css'), 'w', encoding='utf-8') as f:
      f.write(
        '/* #css_wrapper_metadata_start\n'
        ' * #type=style-lit\n'
        ' * #import=ui/webui/resources/cr_elements/'
        'cr_hidden_style_lit.css.js\n'
        ' * #include=cr-hidden-style-lit\n'
        ' * #css_wrapper_metadata_end */\n'
        'div { color: red; }\n'
      )
    css_to_wrapper.main(
      [
        '--in_folder',
        in_dir,
        '--out_folder',
        out_dir,
        '--in_files',
        'repo_lit.css',
        '--scheme',
        'repo_paths',
      ]
    )
    actual = self._read_out_file(os.path.join('out', 'repo_lit.css.ts'))
    expected = (
      "import {css, CSSResultGroup} from "
      "'third_party/lit/v3_0/lit.rollup.js';\n"
      "import {getCss as getCrHiddenStyleLit} from "
      "'ui/webui/resources/cr_elements/cr_hidden_style_lit.css.js';\n"
      '\n'
      'let instance: CSSResultGroup|null = null;\n'
      'export function getCss(): CSSResultGroup {\n'
      '  return instance || (instance = [...[getCrHiddenStyleLit()], '
      'css`div { color: red; }`]);\n'
      '}'
    )
    self.assertMultiLineEqual(expected, actual)

    # Conflicting #scheme=relative with CLI --scheme=repo_paths must fail.
    with open(
      os.path.join(in_dir, 'conflicting_lit.css'), 'w', encoding='utf-8'
    ) as f:
      f.write(
        '/* #css_wrapper_metadata_start\n'
        ' * #type=style-lit\n'
        ' * #scheme=relative\n'
        ' * #css_wrapper_metadata_end */\n'
        'div { color: red; }\n'
      )
    with self.assertRaises(AssertionError):
      css_to_wrapper.main(
        [
          '--in_folder',
          in_dir,
          '--out_folder',
          out_dir,
          '--in_files',
          'conflicting_lit.css',
          '--scheme',
          'repo_paths',
        ]
      )

    # Per-file #scheme=repo_paths metadata is not supported.
    with open(
      os.path.join(in_dir, 'meta_repo_lit.css'), 'w', encoding='utf-8'
    ) as f:
      f.write(
        '/* #css_wrapper_metadata_start\n'
        ' * #type=style-lit\n'
        ' * #scheme=repo_paths\n'
        ' * #css_wrapper_metadata_end */\n'
        'div { color: blue; }\n'
      )
    with self.assertRaises(AssertionError):
      css_to_wrapper.main(
        [
          '--in_folder',
          in_dir,
          '--out_folder',
          out_dir,
          '--in_files',
          'meta_repo_lit.css',
        ]
      )

    # Polymer style with --scheme=repo_paths must fail.
    with self.assertRaises(AssertionError):
      css_to_wrapper.main(
        [
          '--in_folder',
          os.path.join(_HERE_DIR, 'tests'),
          '--out_folder',
          out_dir,
          '--in_files',
          'css_to_wrapper/foo_style.css',
          '--scheme',
          'repo_paths',
        ]
      )


if __name__ == '__main__':
  unittest.main()
