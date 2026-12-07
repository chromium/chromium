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
package foo.v1;
enum E {
  E_UNSPECIFIED = 0; E_A = 1; E_OLD = 2 [deprecated = true]; reserved 9;
}
message M {
  string a = 1;
  repeated string tags = 2;
  string old = 3 [deprecated = true];
  reserved 8;
  reserved 100 to max;
  oneof u { string x = 4; }
}
"""


class CheckProtoWireCompatibilityTest(unittest.TestCase):
    def _Run(self, old_text, new_text, action='M'):
        api = MockInputApi()
        api.presubmit_local_path = str(Path(__file__).resolve().parent)
        api.files = [
            MockAffectedFile(
                'components/stream_transport/internal/proto/t.proto',
                new_text.splitlines(),
                old_contents=old_text.splitlines(),
                action=action,
            )
        ]
        return PRESUBMIT.CheckProtoWireCompatibility(api, MockOutputApi())

    def test_allowed_changes(self):
        updated = (
            _BASE.replace(
                'E_OLD = 2 [deprecated = true];', 'reserved 2; E_B = 3;'
            )
            .replace('string old = 3 [deprecated = true];', 'reserved 3;')
            .replace('string a = 1;', 'string a = 1 [deprecated = true];')
            .replace('string x = 4;', 'string x = 4; int32 y = 5;')
        )
        cases = [
            (_BASE, updated, 'M'),
            ('', _BASE, 'A'),
            (
                'message M { reserved 8, 9; reserved 10 to 20; }',
                'message M { reserved 8 to 9; reserved 10 to max; }',
                'M',
            ),
            (
                'message M { string a = 1; extend X { string e = 100; } }',
                'message M { string a = 1; string real = 100; }',
                'M',
            ),
        ]
        for old_t, new_t, action in cases:
            with self.subTest(action=action, new_t=new_t):
                self.assertEqual([], self._Run(old_t, new_t, action=action))

    def test_breaking_changes(self):
        base_cases = [
            ('package foo.v1;', 'package foo.v2;', 'package changed'),
            ('string a = 1;', 'string a = 10;', 'renumbered from 1 to 10'),
            ('string a = 1;', 'string b = 1;', 'changed name from "a" to "b"'),
            ('string a = 1;', 'reserved 1;', 'M.a (=1) was deleted'),
            ('repeated string tags = 2;', 'string tags = 2;', 'changed type'),
            (
                'reserved 8;',
                'string z = 8;',
                'reuses reserved message number 8',
            ),
            ('reserved 8;', '', 'M reserved message number 8 was removed'),
            (
                'reserved 100 to max;',
                'reserved 100 to 200;',
                'M reserved message range 100 to max was removed',
            ),
            (
                'reserved 100 to max;',
                'reserved 100 to max; string big = 50000;',
                'M.big reuses reserved message number 50000',
            ),
            ('E_A = 1;', 'E_A = 7;', 'renumbered from 1 to 7'),
            ('string x = 4;', 'string x = 14;', 'renumbered from 4 to 14'),
            (
                'oneof u { string x = 4; }',
                'string x = 4;',
                'M.x (=4) changed oneof from "u" to ""',
            ),
        ]
        custom_cases = [
            (
                'message M { string a = 1; oneof u { string x = 2; } }',
                'message M { oneof u { string a = 1; string x = 2; } }',
                'M.a (=1) changed oneof from "" to "u"',
            ),
            (
                'message M { string u = 1 [default = "https://x/a]b;c"];'
                ' string n = 2; }',
                'message M { string u = 1 [default = "https://x/a]b;c"];'
                ' string n = 9; }',
                'M.n was renumbered from 2 to 9',
            ),
            (
                'message A { message B { message C { string v = 1; } } }',
                'message A { message B { message C { string v = 2; } } }',
                'A.B.C.v was renumbered from 1 to 2',
            ),
        ]
        all_cases = [
            (_BASE, _BASE.replace(old_s, new_s), exp)
            for old_s, new_s, exp in base_cases
        ] + custom_cases
        for old_t, new_t, expected in all_cases:
            with self.subTest(expected=expected):
                res = self._Run(old_t, new_t)
                self.assertEqual(1, len(res))
                self.assertIn(expected, res[0].items[0])


if __name__ == '__main__':
    unittest.main()
