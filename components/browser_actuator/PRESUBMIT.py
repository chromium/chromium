# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Presubmit checks for //components/browser_actuator.

See https://dev.chromium.org/developers/how-tos/depottools/presubmit-scripts
for more details on the presubmit API built into depot_tools.
"""

PRESUBMIT_VERSION = '2.0.0'


# TODO(crbug.com/560671416): Remove this presubmit check once automated
# server-to-Chromium proto sync covers browser_actuator protos.
def CheckProtoWireCompatibility(input_api, output_api):
    """Ensures .proto edits under browser_actuator are additive-only."""
    old_path = input_api.sys.path[:]
    stream_transport_dir = input_api.os_path.normpath(
        input_api.os_path.join(
            input_api.PresubmitLocalPath(), '..', 'stream_transport'
        )
    )
    try:
        input_api.sys.path.insert(0, stream_transport_dir)
        import proto_compatibility_check

        return proto_compatibility_check.CheckProtoWireCompatibility(
            input_api, output_api
        )
    finally:
        input_api.sys.path = old_path
