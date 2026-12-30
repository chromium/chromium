#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests for //ui/android/java/res_icons/PRESUBMIT.py."""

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


class _MockChange:
  def __init__(self, footers=None):
    self._footers = footers or {}

  def GitFootersFromDescription(self):
    return self._footers


class _MockInputApi:
  def __init__(self, files, footers=None):
    self._files = files
    self.change = _MockChange(footers)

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

  def PresubmitPromptWarning(self, message, items=None):
    return self._Result('warning', message, items)


class UiIconsPresubmitTest(unittest.TestCase):
  def testBlocksNewResourcesOnCommitAndWarnsOnUpload(self):
    input_api = _MockInputApi(
      [
        _MockFile(
          'ui/android/java/res_icons/drawable/ic_new_24dp.xml',
          action='A',
        ),
        _MockFile(
          'ui/android/java/res_icons/drawable/ic_globe_24dp.xml',
          action='M',
        ),
        _MockFile(
          'ui/android/java/res_icons/PRESUBMIT.py',
          action='A',
        ),
      ]
    )
    upload_results = PRESUBMIT.CheckUiIconsResourcesFrozenOnUpload(
      input_api, _MockOutputApi()
    )
    self.assertEqual(1, len(upload_results))
    self.assertEqual('warning', upload_results[0].type)
    self.assertIn('Bypass-Ui-Icons-Freeze', upload_results[0].message)
    self.assertEqual(1, len(upload_results[0].items))
    self.assertIn('ic_new_24dp.xml', upload_results[0].items[0])

    commit_results = PRESUBMIT.CheckUiIconsResourcesFrozenOnCommit(
      input_api, _MockOutputApi()
    )
    self.assertEqual(1, len(commit_results))
    self.assertEqual('error', commit_results[0].type)
    self.assertEqual(1, len(commit_results[0].items))

  def testBypassFooterAllowsNewResources(self):
    input_api = _MockInputApi(
      [
        _MockFile(
          'ui/android/java/res_icons/drawable/ic_new_24dp.xml',
          action='A',
        )
      ],
      footers={
        'Bypass-Ui-Icons-Freeze': ['Shared with WebView media controls']
      },
    )
    self.assertEqual(
      0,
      len(
        PRESUBMIT.CheckUiIconsResourcesFrozenOnUpload(
          input_api, _MockOutputApi()
        )
      ),
    )
    self.assertEqual(
      0,
      len(
        PRESUBMIT.CheckUiIconsResourcesFrozenOnCommit(
          input_api, _MockOutputApi()
        )
      ),
    )

  def testBlankBypassFooterDoesNotBypass(self):
    input_api = _MockInputApi(
      [
        _MockFile(
          'ui/android/java/res_icons/drawable/ic_new_24dp.xml',
          action='A',
        )
      ],
      footers={'Bypass-Ui-Icons-Freeze': ['   ']},
    )
    commit_results = PRESUBMIT.CheckUiIconsResourcesFrozenOnCommit(
      input_api, _MockOutputApi()
    )
    self.assertEqual(1, len(commit_results))
    self.assertEqual('error', commit_results[0].type)


if __name__ == '__main__':
  unittest.main()
