# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Presubmit script for tools/mac/icons."""

PRESUBMIT_VERSION = '2.0.0'


def CheckUnitTests(input_api, output_api):
    # tools/mac/icons contains macOS-specific tooling whose tests assume POSIX
    # path, symlink, and executable-bit semantics that fail on win-presubmit.
    if input_api.is_windows:
        return []

    return input_api.canned_checks.RunUnitTestsInDirectory(
        input_api,
        output_api,
        input_api.PresubmitLocalPath(),
        files_to_check=[r'^.+_unittest\.py$'],
    )
