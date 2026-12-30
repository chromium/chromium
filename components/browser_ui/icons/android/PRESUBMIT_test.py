#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests for //components/browser_ui/icons/android/PRESUBMIT.py."""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import PRESUBMIT  # noqa: E402


class _MockFile:
    def __init__(self, local_path, action='A'):
        self._local_path = local_path
        self._action = action

    def LocalPath(self):
        return self._local_path

    def UnixLocalPath(self):
        return self._local_path.replace('\\', '/')

    def Action(self):
        return self._action


class _MockInputApi:
    def __init__(self, files):
        self._files = files

    def AffectedFiles(self, include_deletes=True):
        if include_deletes:
            return list(self._files)
        return [f for f in self._files if f.Action() != 'D']


class _MockOutputApi:
    class _Result:
        def __init__(self, result_type, message, items=None):
            self.type = result_type
            self.message = message
            self.items = items or []

    def PresubmitError(self, message, items=None):
        return self._Result('error', message, items)


class BrowserUiIconsPresubmitTest(unittest.TestCase):
    def testRejectsRasterAndSvgDrawables(self):
        input_api = _MockInputApi(
            [
                _MockFile(
                    'components/browser_ui/icons/android/java/res/'
                    'drawable-xxhdpi/ic_foo.png',
                    action='A',
                ),
                _MockFile(
                    'components/browser_ui/icons/android/java/res/drawable/'
                    'ic_bar.webp',
                    action='M',
                ),
                _MockFile(
                    'components/browser_ui/icons/android/java/res/drawable/'
                    'ic_raw.svg',
                    action='A',
                ),
                _MockFile(
                    'components/browser_ui/icons/android/java/res/drawable/'
                    'ic_deleted.png',
                    action='D',
                ),
            ]
        )
        results = PRESUBMIT.CheckNoRasterDrawables(input_api, _MockOutputApi())
        self.assertEqual(1, len(results))
        self.assertEqual('error', results[0].type)
        self.assertEqual(3, len(results[0].items))
        joined = '\n'.join(results[0].items)
        self.assertIn('ic_foo.png', joined)
        self.assertIn('ic_bar.webp', joined)
        self.assertIn('ic_raw.svg', joined)
        self.assertNotIn('ic_deleted.png', joined)

    def testAllowsVectorXmlAndNonImageFiles(self):
        input_api = _MockInputApi(
            [
                _MockFile(
                    'components/browser_ui/icons/android/java/res/drawable/'
                    'ic_close_24dp.xml',
                    action='A',
                ),
                _MockFile(
                    'components/browser_ui/icons/android/BUILD.gn',
                    action='M',
                ),
            ]
        )
        results = PRESUBMIT.CheckNoRasterDrawables(input_api, _MockOutputApi())
        self.assertEqual(0, len(results))


if __name__ == '__main__':
    unittest.main()
