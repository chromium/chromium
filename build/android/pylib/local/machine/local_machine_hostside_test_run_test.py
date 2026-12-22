#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests for local_machine_hostside_test_run."""

import contextlib
import io
import json
import tempfile
import unittest
from unittest import mock

from pylib.local.machine import local_machine_hostside_test_run


class LocalMachineHostsideTestRunTest(unittest.TestCase):
    def _CreateTestRun(self):
        env = mock.Mock()
        test_instance = mock.Mock()
        test_instance.external_shard_index = 0
        test_instance.MaybeDeobfuscateLines.side_effect = lambda lines: [
            line.replace('WV.a12.h', 'org.chromium.AwFoo.bar') for line in lines
        ]
        run = local_machine_hostside_test_run.LocalMachineHostsideTestRun(
            env, test_instance
        )
        run.device = mock.Mock(serial='emulator-5554', product_cpu_abi='x86_64')
        return run

    @mock.patch(
        'pylib.local.machine.local_machine_junit_test_run'
        '.RunCommandsAndSerializeOutput'
    )
    def testRunTestsDeobfuscatesLogAndFailureReason(self, mock_run_cmds):
        run = self._CreateTestRun()
        run._MakeJob = mock.Mock(return_value=mock.Mock())
        run._ArchiveLogcat = mock.Mock(
            return_value=contextlib.nullcontext(None)
        )

        with tempfile.NamedTemporaryFile(mode='w', suffix='.json') as f:
            json.dump(
                {
                    'tr': [
                        {
                            'testId': 'com.example.Test#testFail',
                            'status': 'FAIL',
                            'duration': 1.5,
                            'failureReason': (
                                'java.lang.AssertionError\r\n'
                                'at WV.a12.h(chromium-SystemWebView64.apk'
                                '-default-787000007:33)\r\n'
                            ),
                        }
                    ]
                },
                f,
            )
            f.flush()

            mock_run_cmds.return_value = [
                '=== com.example.Test#testFail STARTED: ===\n',
                '=== com.example.Test#testFail ENDED: ===\n',
                (
                    ' 0| at WV.a12.h(chromium-SystemWebView64.apk'
                    '-default-787000007:33)\n'
                ),
                f'D/LUCIResultReporter: JSON result for LUCI: {f.name}\n',
            ]

            results = []
            stdout = io.StringIO()
            with mock.patch('sys.stdout', stdout):
                run.RunTests(results)

        self.assertIn('org.chromium.AwFoo.bar', stdout.getvalue())
        self.assertNotIn('WV.a12.h', stdout.getvalue())
        self.assertEqual(len(results), 1)
        all_results = list(results[0].GetAll())
        self.assertEqual(len(all_results), 1)
        result = all_results[0]
        self.assertIn('STARTED:', result.GetLog())
        self.assertIn('org.chromium.AwFoo.bar', result.GetLog())
        self.assertNotIn('WV.a12.h', result.GetLog())
        self.assertIn('org.chromium.AwFoo.bar', result.GetFailureReason())
        self.assertNotIn('WV.a12.h', result.GetFailureReason())

    @mock.patch(
        'pylib.local.machine.local_machine_junit_test_run'
        '.RunCommandsAndSerializeOutput'
    )
    def testRunTestsClosesLogcatOnException(self, mock_run_cmds):
        run = self._CreateTestRun()
        run._MakeJob = mock.Mock(return_value=mock.Mock())
        logcat_ctx = mock.MagicMock()
        run._ArchiveLogcat = mock.Mock(return_value=logcat_ctx)

        def _RaiseMidTest(*_args):
            yield '=== com.example.Test#testTimeout STARTED: ===\n'
            raise TimeoutError('timed out')

        mock_run_cmds.side_effect = _RaiseMidTest

        with self.assertRaises(TimeoutError):
            run.RunTests([])

        logcat_ctx.__enter__.assert_called_once()
        logcat_ctx.__exit__.assert_called_once_with(None, None, None)

    @mock.patch('devil.android.logcat_monitor.LogcatMonitor')
    @mock.patch('pylib.symbols.stack_symbolizer.PassThroughSymbolizerPool')
    def testArchiveLogcatUsesDeobfuscator(
        self, _mock_symbolizer, mock_logcat_cls
    ):
        run = self._CreateTestRun()
        mock_file = mock.MagicMock()
        mock_file.name = '/tmp/logcat.txt'
        mock_file.Link.return_value = None
        run._env.output_manager.ArchivedTempfile.return_value = (
            contextlib.nullcontext(mock_file)
        )

        with run._ArchiveLogcat(run.device, 'com.example.Test#testFail'):
            pass

        _, kwargs = mock_logcat_cls.call_args
        self.assertIs(
            kwargs['transform_func'],
            run._test_instance.MaybeDeobfuscateLines,
        )


if __name__ == '__main__':
    unittest.main(verbosity=2)
