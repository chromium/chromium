#!/usr/bin/env python3
# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import json
import minify_js
import os
import tempfile
import shutil
import unittest

_HERE_DIR = os.path.dirname(__file__)


class MinifyJsTest(unittest.TestCase):
  def setUp(self):
    self._out_dir = tempfile.mkdtemp(dir=_HERE_DIR)

  def tearDown(self):
    shutil.rmtree(self._out_dir)

  def _read_file(self, path):
    with open(path, 'r', encoding='utf-8') as file:
      return file.read()

  def _run_test(self, in_files, expected_files):
    manifest_path = os.path.join(self._out_dir, "manifest.json")
    args = [
      "--in_folder",
      os.path.join(_HERE_DIR, "tests", "minify_js"),
      "--out_folder",
      self._out_dir,
      "--out_manifest",
      manifest_path,
      "--in_files",
      *in_files,
    ]

    minify_js.main(args)

    manifest_data = json.loads(self._read_file(manifest_path))

    self.assertEqual(manifest_data['base_dir'], self._out_dir)

    for index, in_file in enumerate(in_files):
      actual_contents = self._read_file(os.path.join(self._out_dir, in_file))
      expected_contents = self._read_file(expected_files[index])
      self.assertMultiLineEqual(expected_contents, actual_contents)
      self.assertTrue(in_file in manifest_data['files'])

  def testMinifySimpleFile(self):
    self._run_test(["foo.js"], ["tests/minify_js/foo_expected.js"])

  def testMinifyComplexFile(self):
    self._run_test(["bar.js"], ["tests/minify_js/bar_expected.js"])

  def testMinifyMultipleFiles(self):
    self._run_test(
      ["foo.js", "bar.js"],
      ["tests/minify_js/foo_expected.js", "tests/minify_js/bar_expected.js"],
    )

  def _minify_snippet(self, filename, source, extra_args=()):
    in_folder = os.path.join(self._out_dir, "in")
    os.makedirs(in_folder, exist_ok=True)
    with open(
      os.path.join(in_folder, filename), "w", encoding="utf-8", newline=""
    ) as handle:
      handle.write(source)

    manifest_path = os.path.join(self._out_dir, "manifest.json")
    minify_js.main(
      [
        "--in_folder",
        in_folder,
        "--out_folder",
        self._out_dir,
        "--out_manifest",
        manifest_path,
        *extra_args,
        "--in_files",
        filename,
      ]
    )
    return self._read_file(os.path.join(self._out_dir, filename))

  def testAsciiOnlyEscapesStringLiterals(self):
    actual = self._minify_snippet(
      "non_ascii.js",
      'export const nbsp = "\u00a0";\n'
      'export const zwsp = "\u200b";\n'
      'export const tpl = `sum:\u2211`;\n'
      'export const re = /[\u200b\u00a0]/;\n',
    )
    self.assertTrue(actual.isascii(), f"Expected ASCII-only output: {actual!r}")
    self.assertIn("\\xa0", actual.lower())
    self.assertIn("\\u200b", actual.lower())
    self.assertIn("\\u2211", actual.lower())

    tagged = self._minify_snippet(
      "tagged.js",
      "export const tagged = html`sum:\u2211`;\n",
    )
    self.assertIn("html`sum:\u2211`", tagged)

  def testNoAsciiOnlyPreservesNonAscii(self):
    actual = self._minify_snippet(
      "ja_map.js",
      'export const ja = "あいう\u200b";\n',
      extra_args=["--no_ascii_only"],
    )
    self.assertIn("あいう\u200b", actual)
    self.assertNotIn("\\u3042", actual.lower())


if __name__ == "__main__":
  unittest.main()
