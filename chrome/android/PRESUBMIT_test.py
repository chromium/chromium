#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import sys
import unittest
from unittest import mock

import PRESUBMIT

sys.path.append(
  os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
)
from PRESUBMIT_test_mocks import MockFile, MockInputApi, MockOutputApi


class CheckNewFilesInModularizedPackagesTest(unittest.TestCase):
  """Tests for CheckNewFilesInModularizedPackages."""

  def testAddedFilesInLegacyRootsAreFlagged(self):
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'chrome/android/java/src/org/chromium/chrome/browser/history/'
        'NewClass.java',
        ['class NewClass {}'],
        action='A',
      ),
      MockFile(
        'chrome/android/junit/src/org/chromium/chrome/browser/history/'
        'NewClassUnitTest.java',
        ['class NewClassUnitTest {}'],
        action='A',
      ),
      MockFile(
        'chrome/android/javatests/src/org/chromium/chrome/browser/history/'
        'sub/NewClassTest.java',
        ['class NewClassTest {}'],
        action='A',
      ),
    ]
    warnings = PRESUBMIT.CheckNewFilesInModularizedPackages(
      mock_input, MockOutputApi()
    )
    self.assertEqual(1, len(warnings))
    self.assertEqual('warning', warnings[0].type)
    self.assertIn('//chrome/browser/history/java/', warnings[0].message)
    self.assertEqual(
      [
        'chrome/android/java/src/org/chromium/chrome/browser/history/'
        'NewClass.java',
        'chrome/android/javatests/src/org/chromium/chrome/browser/history/'
        'sub/NewClassTest.java',
        'chrome/android/junit/src/org/chromium/chrome/browser/history/'
        'NewClassUnitTest.java',
      ],
      warnings[0].items,
    )

  def testModifiedDeletedAndUnrelatedFilesNotFlagged(self):
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'chrome/android/java/src/org/chromium/chrome/browser/history/'
        'HistoryActivity.java',
        ['class HistoryActivity {}'],
        action='M',
      ),
      MockFile(
        'chrome/android/junit/src/org/chromium/chrome/browser/history/'
        'HistoryUiTest.java',
        ['class HistoryUiTest {}'],
        action='D',
      ),
      MockFile(
        'chrome/android/java/src/org/chromium/chrome/browser/'
        'ChromeActivity.java',
        ['class ChromeActivity {}'],
        action='A',
      ),
      MockFile(
        'chrome/android/java/src/org/chromium/chrome/browser/history_foo/'
        'Other.java',
        ['class Other {}'],
        action='A',
      ),
      MockFile(
        'chrome/android/java/src/org/chromium/chrome/browser/unmodularized/'
        'NewClass.java',
        ['class NewClass {}'],
        action='A',
      ),
      MockFile(
        'chrome/browser/history/java/src/org/chromium/chrome/browser/'
        'history/NewClass.java',
        ['class NewClass {}'],
        action='A',
      ),
    ]
    warnings = PRESUBMIT.CheckNewFilesInModularizedPackages(
      mock_input, MockOutputApi()
    )
    self.assertEqual(0, len(warnings))

  def testNestedPackagePrefixesAndLongestMatch(self):
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'chrome/android/java/src/org/chromium/chrome/browser/'
        'app/bookmarks/NewBookmarkHelper.java',
        ['class NewBookmarkHelper {}'],
        action='A',
      ),
      MockFile(
        'chrome/android/java/src/org/chromium/chrome/browser/'
        'app/other/OtherHelper.java',
        ['class OtherHelper {}'],
        action='A',
      ),
      MockFile(
        'chrome/android/java/src/org/chromium/chrome/browser/'
        'history/sub/NewSubClass.java',
        ['class NewSubClass {}'],
        action='A',
      ),
    ]
    with mock.patch.dict(
      PRESUBMIT._MODULARIZED_PACKAGES,
      {
        'app/bookmarks': 'chrome/browser/bookmarks/android/java/',
        'history/sub': 'chrome/browser/history/sub/java/',
      },
    ):
      warnings = PRESUBMIT.CheckNewFilesInModularizedPackages(
        mock_input, MockOutputApi()
      )
    self.assertEqual(2, len(warnings))
    self.assertIn(
      '//chrome/browser/bookmarks/android/java/', warnings[0].message
    )
    self.assertEqual(
      [
        'chrome/android/java/src/org/chromium/chrome/browser/'
        'app/bookmarks/NewBookmarkHelper.java',
      ],
      warnings[0].items,
    )
    self.assertIn('//chrome/browser/history/sub/java/', warnings[1].message)
    self.assertEqual(
      [
        'chrome/android/java/src/org/chromium/chrome/browser/'
        'history/sub/NewSubClass.java',
      ],
      warnings[1].items,
    )


if __name__ == '__main__':
  unittest.main()
