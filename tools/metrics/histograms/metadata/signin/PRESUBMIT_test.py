#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for tools/metrics/histograms/metadata/signin/PRESUBMIT.py."""

import importlib.util
import pathlib
import typing
import unittest

_HISTOGRAMS_PATH = 'tools/metrics/histograms/metadata/signin/histograms.xml'


def _SetupModules() -> None:
  """Loads tools/metrics/histograms/setup_modules.py without sys.path edits."""
  spec = importlib.util.spec_from_file_location(
    'histograms_setup_modules',
    pathlib.Path(__file__).resolve().parents[2] / 'setup_modules.py',
  )
  assert spec is not None and spec.loader is not None
  module = importlib.util.module_from_spec(spec)
  spec.loader.exec_module(module)


_SetupModules()

import chromium_src.PRESUBMIT_test_mocks as PRESUBMIT_test_mocks
import chromium_src.tools.metrics.histograms.metadata.signin.PRESUBMIT as PRESUBMIT


class SigninHistogramsPresubmitTest(unittest.TestCase):
  def _RunCheck(
    self,
    files: list[PRESUBMIT_test_mocks.MockAffectedFile],
    no_diffs: bool = False,
  ) -> list[typing.Any]:
    input_api = PRESUBMIT_test_mocks.MockInputApi()
    input_api.files = files
    input_api.no_diffs = no_diffs
    return PRESUBMIT.CheckSigninTeamOwnerMetricsSuffix(
      input_api, PRESUBMIT_test_mocks.MockOutputApi()
    )

  def testPresubmitVersionIs2(self) -> None:
    self.assertEqual(PRESUBMIT.PRESUBMIT_VERSION, '2.0.0')

  def testAllowsValidOwnersAndNonMatchingChanges(self) -> None:
    files = [
      PRESUBMIT_test_mocks.MockAffectedFile(
        _HISTOGRAMS_PATH,
        [
          '  <owner>owner@chromium.org</owner>',
          '  <owner>chrome-signin-team+metrics@google.com</owner>',
          '  <owner>chrome-signin-mobile-team+metrics@google.com</owner>',
          '  <owner>chrome-signin-desktop-team+metrics@google.com</owner>',
          '  <owner>other-team@google.com</owner>',
          '  <summary>Contact chrome-signin-team@google.com</summary>',
        ],
      ),
      PRESUBMIT_test_mocks.MockAffectedFile(
        'tools/metrics/histograms/metadata/signin/README.md',
        ['<owner>chrome-signin-team@google.com</owner>'],
      ),
      PRESUBMIT_test_mocks.MockAffectedFile(
        _HISTOGRAMS_PATH,
        ['  <owner>chrome-signin-team@google.com</owner>'],
        action='D',
      ),
    ]
    self.assertEqual(self._RunCheck(files), [])

  def testRejectsTeamOwnersWithoutMetricsSuffix(self) -> None:
    files = [
      PRESUBMIT_test_mocks.MockAffectedFile(
        _HISTOGRAMS_PATH,
        [
          '  <owner>chrome-signin-team@google.com</owner>',
          '  <owner>chrome-signin-mobile-team@google.com</owner>',
          '  <owner>chrome-signin-desktop-team@google.com</owner>',
        ],
      ),
    ]
    errors = self._RunCheck(files)
    self.assertEqual(len(errors), 1)
    self.assertEqual(errors[0].type, 'error')
    self.assertEqual(
      errors[0].items,
      [
        f'{_HISTOGRAMS_PATH}:1: '
        '<owner>chrome-signin-team@google.com</owner> -> '
        '<owner>chrome-signin-team+metrics@google.com</owner>',
        f'{_HISTOGRAMS_PATH}:2: '
        '<owner>chrome-signin-mobile-team@google.com</owner> -> '
        '<owner>chrome-signin-mobile-team+metrics@google.com</owner>',
        f'{_HISTOGRAMS_PATH}:3: '
        '<owner>chrome-signin-desktop-team@google.com</owner> -> '
        '<owner>chrome-signin-desktop-team+metrics@google.com</owner>',
      ],
    )

  def testRejectsChromiumOrgTeamOwners(self) -> None:
    files = [
      PRESUBMIT_test_mocks.MockAffectedFile(
        _HISTOGRAMS_PATH,
        [
          '  <owner>chrome-signin-team@chromium.org</owner>',
          '  <owner>chrome-signin-mobile-team@chromium.org</owner>',
          '  <owner>chrome-signin-desktop-team@chromium.org</owner>',
          '  <owner>chrome-signin-team+metrics@chromium.org</owner>',
        ],
      ),
    ]
    errors = self._RunCheck(files)
    self.assertEqual(len(errors), 1)
    self.assertEqual(errors[0].type, 'error')
    self.assertEqual(
      errors[0].items,
      [
        f'{_HISTOGRAMS_PATH}:1: '
        '<owner>chrome-signin-team@chromium.org</owner> -> '
        '<owner>chrome-signin-team+metrics@google.com</owner>',
        f'{_HISTOGRAMS_PATH}:2: '
        '<owner>chrome-signin-mobile-team@chromium.org</owner> -> '
        '<owner>chrome-signin-mobile-team+metrics@google.com</owner>',
        f'{_HISTOGRAMS_PATH}:3: '
        '<owner>chrome-signin-desktop-team@chromium.org</owner> -> '
        '<owner>chrome-signin-desktop-team+metrics@google.com</owner>',
        f'{_HISTOGRAMS_PATH}:4: '
        '<owner>chrome-signin-team+metrics@chromium.org</owner> -> '
        '<owner>chrome-signin-team+metrics@google.com</owner>',
      ],
    )

  def testCaseInsensitiveAndWhitespaceInsideOwnerTag(self) -> None:
    files = [
      PRESUBMIT_test_mocks.MockAffectedFile(
        _HISTOGRAMS_PATH,
        ['  <owner> Chrome-Signin-Team@Google.com </owner>'],
      ),
    ]
    errors = self._RunCheck(files)
    self.assertEqual(len(errors), 1)
    self.assertEqual(errors[0].type, 'error')
    self.assertEqual(
      errors[0].items,
      [
        f'{_HISTOGRAMS_PATH}:1: '
        '<owner> Chrome-Signin-Team@Google.com </owner> -> '
        '<owner>chrome-signin-team+metrics@google.com</owner>',
      ],
    )

  def testChecksWholeFileWhenNoDiffs(self) -> None:
    files = [
      PRESUBMIT_test_mocks.MockAffectedFile(
        _HISTOGRAMS_PATH,
        [
          '  <owner>chrome-signin-team+metrics@google.com</owner>',
          '  <owner>chrome-signin-team@google.com</owner>',
        ],
      ),
    ]
    errors = self._RunCheck(files, no_diffs=True)
    self.assertEqual(len(errors), 1)
    self.assertEqual(errors[0].type, 'error')
    self.assertEqual(
      errors[0].items,
      [
        f'{_HISTOGRAMS_PATH}:2: '
        '<owner>chrome-signin-team@google.com</owner> -> '
        '<owner>chrome-signin-team+metrics@google.com</owner>',
      ],
    )


if __name__ == '__main__':
  unittest.main()
