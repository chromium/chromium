#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import sys
import unittest

import PRESUBMIT

sys.path.append(
  os.path.abspath(
    os.path.join(os.path.dirname(__file__), '..', '..', '..', '..', '..')
  )
)
from PRESUBMIT_test_mocks import MockFile, MockInputApi, MockOutputApi

_DIR = (
  'chrome/browser/ui/android/dragdrop/java/src/org/chromium/chrome/browser/'
  'dragdrop/'
)


class CheckDropDataPayloadChangesTest(unittest.TestCase):
  """Tests for CheckDropDataPayloadChanges."""

  def _check(self, path, lines):
    mock_input = MockInputApi()
    mock_input.files = [MockFile(_DIR + path, lines)]
    return PRESUBMIT.CheckDropDataPayloadChanges(mock_input, MockOutputApi())

  def _assertWarns(self, path, line):
    warnings = self._check(path, [line])
    self.assertEqual(1, len(warnings))
    self.assertEqual('warning', warnings[0].type)
    self.assertEqual([f'{_DIR}{path}:1: {line.strip()}'], warnings[0].items)

  def _assertNoWarning(self, path, line):
    self.assertEqual([], self._check(path, [line]))

  def testNewFieldWarns(self):
    self._assertWarns(
      'ChromeBookmarkFolderDropData.java',
      '    private final String mProfileId;',
    )

  def testPublicConstructorWarns(self):
    self._assertWarns(
      'ChromeBookmarkItemDropData.java',
      '    public ChromeBookmarkItemDropData(BookmarkId id, GURL url) {',
    )

  def testPrivateConstructorWarns(self):
    self._assertWarns(
      'ChromeBookmarkItemDropData.java',
      '    private ChromeBookmarkItemDropData(Builder builder) {',
    )

  def testPackagePrivateConstructorWarns(self):
    self._assertWarns(
      'ChromeBookmarkItemDropData.java',
      '    ChromeBookmarkItemDropData(BookmarkId id) {',
    )

  def testConstructorCallIgnored(self):
    self._assertNoWarning(
      'ChromeBookmarkItemDropData.java',
      '        return new ChromeBookmarkItemDropData(id, url, title);',
    )

  def testStaticConstantIgnored(self):
    self._assertNoWarning(
      'ChromeBookmarkFolderDropData.java',
      '    private static final String EXTRA_X = "x";',
    )

  def testMethodBodyIgnored(self):
    self._assertNoWarning(
      'ChromeBookmarkFolderDropData.java', '        return mTitle;'
    )

  def testNonPayloadClassIgnored(self):
    self._assertNoWarning(
      'ChromeActiveDragToken.java', '    private final String mFoo;'
    )

  def testTabPayloadIgnored(self):
    self._assertNoWarning(
      'ChromeDropDataAndroid.java', '    private final int mWindowId;'
    )


if __name__ == '__main__':
  unittest.main()
