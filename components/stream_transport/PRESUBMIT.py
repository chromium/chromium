# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit checks for //components/stream_transport.

See https://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details on the presubmit API built into depot_tools.
"""

PRESUBMIT_VERSION = '2.0.0'


# TODO(crbug.com/560671416): Remove this presubmit check once automated
# server-to-Chromium proto sync is enabled.
def CheckProtoWireCompatibility(input_api, output_api):
    """Ensures .proto edits under stream_transport are additive-only."""
    old_path = input_api.sys.path[:]
    try:
        input_api.sys.path.insert(0, input_api.PresubmitLocalPath())
        import proto_compatibility_check

        return proto_compatibility_check.CheckProtoWireCompatibility(
            input_api, output_api
        )
    finally:
        input_api.sys.path = old_path


def CheckProtoCompatibilityHelperTests(input_api, output_api):
    """Runs PRESUBMIT_test.py when proto_compatibility_check.py changes."""
    if not any(
        f.LocalPath().endswith('proto_compatibility_check.py')
        for f in input_api.AffectedFiles(include_deletes=False)
    ):
        return []
    return input_api.RunTests(
        input_api.canned_checks.GetUnitTestsInDirectory(
            input_api,
            output_api,
            input_api.PresubmitLocalPath(),
            files_to_check=[r'^PRESUBMIT_test\.py$'],
        )
    )
