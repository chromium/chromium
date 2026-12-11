# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

_MOJO_DIR = os.path.dirname(os.path.abspath(__file__))
_SRC_DIR = os.path.dirname(_MOJO_DIR)
sys.path.insert(0, _SRC_DIR)
sys.path.insert(0, _MOJO_DIR)

import PRESUBMIT  # noqa: E402
from PRESUBMIT_test_mocks import MockInputApi, MockOutputApi  # noqa: E402
from golden import generate  # noqa: E402


class _MojoMockInputApi(MockInputApi):
  def __init__(self, has_affected=True):
    super().__init__()
    self._has_affected = has_affected

  def PresubmitLocalPath(self):
    return _MOJO_DIR

  def HasAffectedFiles(self, path=None):
    return self._has_affected


class GoldenTrailingWhitespaceTest(unittest.TestCase):
  def testFindTrailingWhitespace(self):
    with tempfile.TemporaryDirectory() as tmp_dir:
      sub = os.path.join(tmp_dir, 'c++')
      os.mkdir(sub)
      with open(os.path.join(sub, 'clean.golden'), 'w', encoding='utf-8') as f:
        f.write('line1\n\nline3\n')
      with open(os.path.join(sub, 'dirty.golden'), 'w', encoding='utf-8') as f:
        f.write('ok\n  \ntrailing \ntab\t\nclean\nno_nl ')

      self.assertEqual(
        generate.find_trailing_whitespace(tmp_dir),
        [
          ('c++/dirty.golden', 2),
          ('c++/dirty.golden', 3),
          ('c++/dirty.golden', 4),
          ('c++/dirty.golden', 6),
        ],
      )

  def testGenerateBindingsFailsOnTrailingWhitespace(self):
    with tempfile.TemporaryDirectory() as tmp_dir:
      out_dir = os.path.join(tmp_dir, 'out')
      os.mkdir(out_dir)

      def fake_generate(corpus_dir, generators, output_dir, import_dir=None):
        if 'c++' in generators:
          lang_dir = os.path.join(output_dir, 'c++')
          os.makedirs(lang_dir, exist_ok=True)
          with open(
            os.path.join(lang_dir, 'bad.h.golden'), 'w', encoding='utf-8'
          ) as f:
            f.write('int x; \n')

      with mock.patch.object(
        generate, 'generate_for_corpus', side_effect=fake_generate
      ):
        with self.assertRaises(generate.TrailingWhitespaceError) as ctx:
          generate.generate_bindings(tmp_dir, out_dir)

      self.assertIn('c++/bad.h.golden:1', str(ctx.exception))
      self.assertEqual(os.listdir(out_dir), [])

  def testGenerateBindingsCopiesCleanOutput(self):
    with tempfile.TemporaryDirectory() as tmp_dir:
      out_dir = os.path.join(tmp_dir, 'out')
      os.mkdir(out_dir)

      def fake_generate(corpus_dir, generators, output_dir, import_dir=None):
        if 'c++' in generators:
          lang_dir = os.path.join(output_dir, 'c++')
          os.makedirs(lang_dir, exist_ok=True)
          with open(
            os.path.join(lang_dir, 'ok.h.golden'), 'w', encoding='utf-8'
          ) as f:
            f.write('int x;\n')

      with mock.patch.object(
        generate, 'generate_for_corpus', side_effect=fake_generate
      ):
        generate.generate_bindings(tmp_dir, out_dir)

      self.assertTrue(
        os.path.isfile(os.path.join(out_dir, 'c++', 'ok.h.golden'))
      )

  def testCheckGoldenFilesUpToDateReportsGeneratorFailure(self):
    input_api = _MojoMockInputApi(has_affected=True)
    output_api = MockOutputApi()
    failed = subprocess.CompletedProcess(
      args=['python3'],
      returncode=1,
      stdout='',
      stderr='Generated golden files contain trailing whitespace:\n  a:1\n',
    )
    with mock.patch.object(subprocess, 'run', return_value=failed):
      errors = PRESUBMIT.CheckGoldenFilesUpToDate(input_api, output_api)

    self.assertEqual(len(errors), 1)
    self.assertEqual(errors[0].type, 'error')
    self.assertIn('trailing whitespace', errors[0].long_text)

  def testCheckGoldenFilesUpToDateSkipsWhenUnaffected(self):
    input_api = _MojoMockInputApi(has_affected=False)
    output_api = MockOutputApi()
    with mock.patch.object(subprocess, 'run') as mock_run:
      self.assertEqual(
        PRESUBMIT.CheckGoldenFilesUpToDate(input_api, output_api), []
      )
      mock_run.assert_not_called()


if __name__ == '__main__':
  unittest.main()
