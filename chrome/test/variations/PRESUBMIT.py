# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit script for chrome/test/variations."""

PRESUBMIT_VERSION = '2.0.0'


def CheckDriversUnitTests(input_api, output_api):
  return input_api.canned_checks.RunUnitTestsInDirectory(
    input_api,
    output_api,
    input_api.os_path.join(input_api.PresubmitLocalPath(), 'drivers'),
    [r'^.+_unittest\.py$'],
    run_on_python2=False,
    run_on_python3=True,
  )
