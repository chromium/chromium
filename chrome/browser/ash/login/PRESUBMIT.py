# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit script for chrome/browser/ash/login."""

PRESUBMIT_VERSION = '2.0.0'


def CheckLocalBuildStampScriptTests(input_api, output_api):
  """Runs the tests of write_local_build_stamp.py when it or they change."""
  script_or_test = r'write_local_build_stamp(_test)?\.py$'
  if not any(
    input_api.re.search(script_or_test, f.LocalPath())
    for f in input_api.AffectedFiles()
  ):
    return []
  return input_api.RunTests(
    input_api.canned_checks.GetUnitTestsInDirectory(
      input_api,
      output_api,
      '.',
      files_to_check=[r'^write_local_build_stamp_test\.py$'],
    )
  )
