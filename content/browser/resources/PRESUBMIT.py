# Copyright 2018 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Presubmit script for files in content/browser/resources.

See http://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details about the presubmit API built into depot_tools.
"""

PRESUBMIT_VERSION = '2.0.0'


def CheckWebUI(input_api, output_api):
  import sys

  old_sys_path = sys.path[:]
  try:
    cwd = input_api.PresubmitLocalPath()
    sys.path.append(input_api.os_path.join(cwd, '..', '..', '..', 'tools'))
    from web_dev_style import presubmit_support

    return presubmit_support.CheckWebUI(
      input_api,
      output_api,
      js_excluded_paths=[
        'content/browser/resources/media/',
      ],
    )
  finally:
    sys.path = old_sys_path
