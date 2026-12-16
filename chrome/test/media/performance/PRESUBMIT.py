# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit script for chrome/test/media/performance.

See https://www.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details about the presubmit API built into depot_tools.
"""

PRESUBMIT_VERSION = '2.0.0'


def CheckUnitTests(input_api, output_api):
    # The media perf hosts are Linux/Mac only.
    if input_api.is_windows:
        return []
    return input_api.RunTests(
        input_api.canned_checks.GetUnitTestsInDirectory(
            input_api,
            output_api,
            input_api.PresubmitLocalPath(),
            files_to_check=[r'.+_unittest\.py$'],
            files_to_skip=[
                # TODO(crbug.com/597742489): Re-enable once reset_output_dirs()
                # respects mocked common.RECORDINGS_DIR and TRACES_DIR.
                r'openscreen_cast_performance_test_unittest\.py$',
                r'openscreen_remoting_performance_test_unittest\.py$',
                r'test_results_unittest\.py$',
                r'videostack_performance_test_unittest\.py$',
            ],
        )
    )
