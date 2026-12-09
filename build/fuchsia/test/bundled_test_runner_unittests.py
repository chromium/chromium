#!/usr/bin/env vpython3

# Copyright 2024 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Tests of BundledTestRunner."""

import json
import os
import sys
import unittest
from unittest import mock

import bundled_test_runner
from bundled_test_runner import _BundledTestRunner, TestCase

# Test names should be self-explained, no point of adding function docstring.


class BundledTestRunnerTests(unittest.TestCase):
    """Test class."""

    @staticmethod
    def _default_test_case() -> TestCase:
        return TestCase(
            package='fuchsia-pkg://fuchsia.com/dart_runner_tests#meta/'
            + 'dart_runner_tests.cm'
        )

    def test_resolve_test_package_into_far(self):
        runner = _BundledTestRunner(
            'out/put',
            [BundledTestRunnerTests._default_test_case()],
            'target-id',
            None,
            '/tmp/log',
            [],
            None,
        )
        self.assertEqual(
            runner._package_deps,
            {'dart_runner_tests': 'out/put/dart_runner_tests.far'},
        )

    def test_dedupe_fars(self):
        runner = _BundledTestRunner(
            'out/put',
            [BundledTestRunnerTests._default_test_case()],
            'target-id',
            None,
            '/tmp/log',
            ['dart_runner_tests.far'],
            None,
        )
        self.assertEqual(
            runner._package_deps,
            {'dart_runner_tests': 'out/put/dart_runner_tests.far'},
        )

    def test_absolute_path(self):
        runner = _BundledTestRunner(
            'out/put',
            [BundledTestRunnerTests._default_test_case()],
            'target-id',
            None,
            '/tmp/log',
            ['/tmp/packages/dart_runner_tests.far'],
            None,
        )
        self.assertEqual(
            runner._package_deps,
            {'dart_runner_tests': '/tmp/packages/dart_runner_tests.far'},
        )

    def test_different_cm(self):
        runner = _BundledTestRunner(
            'out/put',
            [
                TestCase(
                    package=(
                        'fuchsia-pkg://fuchsia.com/dart_runner_tests'
                        '#meta/meta.cm'
                    )
                )
            ],
            'target-id',
            None,
            '/tmp/log',
            [],
            None,
        )
        self.assertEqual(
            runner._package_deps,
            {'dart_runner_tests': 'out/put/dart_runner_tests.far'},
        )

    def test_join_relative_path(self):
        runner = _BundledTestRunner(
            'out/default',
            [BundledTestRunnerTests._default_test_case()],
            'target-id',
            None,
            '/tmp/log',
            ['gen/dart_runner_tests.far'],
            None,
        )
        self.assertEqual(
            runner._package_deps,
            {'dart_runner_tests': 'out/default/gen/dart_runner_tests.far'},
        )

    def test_current_dir_as_out_dir(self):
        runner = _BundledTestRunner(
            '.',
            [BundledTestRunnerTests._default_test_case()],
            'target-id',
            None,
            '/tmp/log',
            ['out/default/bin/dart_runner_tests.far'],
            None,
        )
        self.assertEqual(
            runner._package_deps,
            {'dart_runner_tests': './out/default/bin/dart_runner_tests.far'},
        )

    def test_empty_out_dir(self):
        runner = _BundledTestRunner(
            '',
            [BundledTestRunnerTests._default_test_case()],
            'target-id',
            None,
            '/tmp/log',
            ['out/default/bin/dart_runner_tests.far'],
            None,
        )
        self.assertEqual(
            runner._package_deps,
            {'dart_runner_tests': 'out/default/bin/dart_runner_tests.far'},
        )

    def test_none_out_dir(self):
        with self.assertRaises(TypeError):
            _BundledTestRunner(
                None,
                [BundledTestRunnerTests._default_test_case()],
                'target-id',
                None,
                '/tmp/log',
                ['out/default/bin/dart_runner_tests.far'],
                None,
            )

    def test_conflict_fars(self):
        with self.assertRaises(AssertionError):
            _BundledTestRunner(
                '',
                [BundledTestRunnerTests._default_test_case()],
                'target-id',
                None,
                '/tmp/log',
                [
                    'out/default/bin/dart_runner_tests.far',
                    'not/out/default/bin/dart_runner_tests.far',
                ],
                None,
            )

    def test_main_runs_serialized_test_cases(self):
        with mock.patch.dict(
            os.environ, {'FUCHSIA_NODENAME': 'fuchsia-emulator-99'}, clear=False
        ), mock.patch.object(
            sys,
            'argv',
            [
                'bundled_test_runner.py',
                '--mypid',
                '1234',
                '--out-dir',
                '/abs/out',
                '--logs-dir',
                '/tmp/logs',
                '--code-coverage-dir',
                '/tmp/cov',
                '--test-realm',
                '/core/testing/system-tests',
                '--packages',
                '/abs/out/a.far',
                '--tests='
                + json.dumps(
                    [
                        TestCase(
                            package='fuchsia-pkg://fuchsia.com/a#meta/a.cm',
                            args='--flag1 --flag2',
                        ),
                        TestCase(
                            package='fuchsia-pkg://fuchsia.com/b#meta/b.cm'
                        ),
                    ]
                ),
            ],
        ), mock.patch(
            'bundled_test_runner.ExecutableTestRunner'
        ) as mock_exec_runner:
            mock_exec_runner.return_value.run_test.side_effect = [
                mock.MagicMock(returncode=0),
                mock.MagicMock(returncode=2),
            ]
            self.assertEqual(bundled_test_runner.main(), 2)
            self.assertEqual(mock_exec_runner.call_count, 2)
            self.assertEqual(
                mock_exec_runner.call_args_list[0][0],
                (
                    os.path.realpath('/abs/out'),
                    ['--flag1', '--flag2'],
                    'fuchsia-pkg://fuchsia.com/a#meta/a.cm',
                    'fuchsia-emulator-99',
                    '/tmp/cov',
                    os.path.realpath('/tmp/logs'),
                    {
                        'a': '/abs/out/a.far',
                        'b': os.path.join(
                            os.path.realpath('/abs/out'), 'b.far'
                        ),
                    },
                    '/core/testing/system-tests',
                ),
            )
            self.assertEqual(
                mock_exec_runner.call_args_list[1][0][1:3],
                ([], 'fuchsia-pkg://fuchsia.com/b#meta/b.cm'),
            )

    def test_main_requires_out_dir(self):
        with mock.patch.object(
            sys,
            'argv',
            [
                'bundled_test_runner.py',
                '--tests='
                + json.dumps([BundledTestRunnerTests._default_test_case()]),
            ],
        ):
            with self.assertRaises(ValueError):
                bundled_test_runner.main()


if __name__ == '__main__':
    unittest.main()
