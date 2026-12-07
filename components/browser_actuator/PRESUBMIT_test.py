#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

from pathlib import Path
import sys
import unittest

import PRESUBMIT

_SRC_ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.append(str(_SRC_ROOT / 'third_party/depot_tools'))

from testing_support.presubmit_canned_checks_test_mocks import (  # noqa: E402
    MockAffectedFile,
    MockInputApi,
    MockOutputApi,
)

_BASE = """
syntax = "proto3";
message StartTaskCommand {
  int32 use_case = 1;
}
"""


class BrowserActuatorPresubmitTest(unittest.TestCase):
    def test_catches_renumbered_task_ingress_field(self):
        new_content = _BASE.replace(
            'int32 use_case = 1;',
            'int32 use_case = 99;',
        )
        input_api = MockInputApi()
        input_api.presubmit_local_path = str(Path(__file__).resolve().parent)
        input_api.files = [
            MockAffectedFile(
                'components/browser_actuator/internal/proto/task_ingress.proto',
                new_content.splitlines(),
                old_contents=_BASE.splitlines(),
                action='M',
            )
        ]
        results = PRESUBMIT.CheckProtoWireCompatibility(
            input_api, MockOutputApi()
        )
        self.assertEqual(1, len(results))
        self.assertIn(
            'StartTaskCommand.use_case was renumbered from 1 to 99',
            results[0].items[0],
        )


if __name__ == '__main__':
    unittest.main()
