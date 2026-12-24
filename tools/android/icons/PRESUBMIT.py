# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Top-level presubmit script for tools/android/icons.

See http://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details on the presubmit API built into depot_tools.
"""

PRESUBMIT_VERSION = '2.0.0'


def CheckUnitTests(input_api, output_api):
  if not input_api.HasAffectedFiles(extensions=('.py', '.html', '.css', '.js')):
    return []
  tests = [
    './icon_utils_test.py',
    './normalize_icon_test.py',
    './generate_gallery_test.py',
  ]
  checkxmlstyle_test = input_api.os_path.normpath(
    input_api.os_path.join(
      input_api.PresubmitLocalPath(),
      '..',
      'checkxmlstyle',
      'checkxmlstyle_test.py',
    )
  )
  if input_api.HasAffectedFiles(
    path='icon_utils.py'
  ) and input_api.os_path.isfile(checkxmlstyle_test):
    tests.append(checkxmlstyle_test)
  return input_api.canned_checks.RunUnitTests(input_api, output_api, tests)
