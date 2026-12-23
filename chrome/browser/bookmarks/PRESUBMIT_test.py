#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import sys
import unittest

import PRESUBMIT

sys.path.insert(
  0, os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..'))
)
from PRESUBMIT_test_mocks import MockAffectedFile  # noqa: E402
from PRESUBMIT_test_mocks import MockInputApi  # noqa: E402
from PRESUBMIT_test_mocks import MockOutputApi  # noqa: E402

_ROOT_BUILD_GN = 'chrome/browser/bookmarks/BUILD.gn'
_ANDROID_BUILD_GN = 'chrome/browser/bookmarks/android/BUILD.gn'
_OTHER_BUILD_GN = 'chrome/browser/history/android/BUILD.gn'


class BookmarksPresubmitTest(unittest.TestCase):
  def _run(self, files):
    input_api = MockInputApi()
    input_api.files = files
    return PRESUBMIT.CheckNoNewChromeAndroidDeps(input_api, MockOutputApi())

  def _makeModifiedFile(self, path, new_lines, changed_line_nums):
    mock_file = MockAffectedFile(path, new_lines, action='M')
    mock_file._changed_contents = [
      (ln, new_lines[ln - 1]) for ln in changed_line_nums
    ]
    return mock_file

  def testAddedChromeAndroidDepsError(self):
    lines = [
      'android_library("java") {',
      '  deps = [',
      '    "//chrome/android",',
      '    "//chrome/android:chrome_java",',
      '    "//chrome/android:chrome_app_java_resources",',
      '    "//chrome/android:chrome_jni_headers",',
      '    "//chrome/android/junit:chrome_junit_tests_helper",',
      '    "//chrome/android/javatests:chrome_test_java_helper",',
      '    "//chrome/android/features/tab_ui:java_strings_grd",',
      '  ]',
      '}',
    ]
    results = self._run([MockAffectedFile(_ANDROID_BUILD_GN, lines)])
    self.assertEqual(len(results), 1)
    self.assertEqual(results[0].type, 'error')
    self.assertEqual(len(results[0].items), 7)
    self.assertIn('//chrome/browser/*', results[0].message)
    self.assertIn('//components/*', results[0].message)

  def testUnchangedExistingChromeAndroidDepsPass(self):
    lines = [
      'android_library("java") {',
      '  deps = [',
      '    "//chrome/android:chrome_app_java_resources",',
      '    "//chrome/browser/ui/android/strings:ui_strings_grd",',
      '  ]',
      '}',
    ]
    results = self._run(
      [
        self._makeModifiedFile(_ROOT_BUILD_GN, lines, changed_line_nums=[4]),
      ]
    )
    self.assertEqual(len(results), 0)

  def testCommentsAndNoCheckEscapeHatchPass(self):
    lines = [
      'android_library("java") {',
      '  deps = [',
      '    # "//chrome/android:chrome_java",',
      '    "//chrome/browser/profiles/android:java",  # //chrome/android:x',
      '    "//chrome/android:chrome_jni_headers",  # nocheck',
      '  ]',
      '}',
    ]
    results = self._run([MockAffectedFile(_ANDROID_BUILD_GN, lines)])
    self.assertEqual(len(results), 0)

  def testModularDepsSiblingDirsAndNonBookmarksPathsPass(self):
    modular_lines = [
      'android_library("java") {',
      '  deps = [',
      '    "//chrome/browser/profiles/android:java",',
      '    "//components/bookmarks/common/android:bookmarks_java",',
      '    "//chrome/android_webview:java",',
      '    "//chrome/android_webview/browser:browser",',
      '  ]',
      '}',
    ]
    other_lines = [
      '  deps = [ "//chrome/android:chrome_java" ]',
    ]
    results = self._run(
      [
        MockAffectedFile(_ANDROID_BUILD_GN, modular_lines),
        MockAffectedFile(_OTHER_BUILD_GN, other_lines),
      ]
    )
    self.assertEqual(len(results), 0)


if __name__ == '__main__':
  unittest.main()
