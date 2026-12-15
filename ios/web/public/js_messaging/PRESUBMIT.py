# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit script for files in ios/web/public/js_messaging/."""

PRESUBMIT_VERSION = '2.0.0'

_TEST_TRIGGERS = [
  'optimize_js.py',
  'optimize_js_test.py',
]


def CheckOptimizeJsTests(input_api, output_api):
  if not input_api.HasAffectedFiles(path=_TEST_TRIGGERS):
    return []
  presubmit_path = input_api.PresubmitLocalPath()
  tests = [input_api.os_path.join(presubmit_path, 'optimize_js_test.py')]
  return input_api.canned_checks.RunUnitTests(input_api, output_api, tests)
