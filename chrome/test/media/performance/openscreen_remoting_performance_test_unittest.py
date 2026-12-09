#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for openscreen_remoting_performance_test.py."""

import json
import os
import subprocess
import tempfile
import unittest
from unittest import mock

import common
import openscreen_remoting_performance_test as remoting_test
import remote_transport
import test_results


def _proc(args, returncode=0, stdout='', stderr=''):
    return subprocess.CompletedProcess(
        args=args, returncode=returncode, stdout=stdout, stderr=stderr
    )


class AndroidAdbPreflightTest(unittest.TestCase):
    def test_verify_android_device_returns_usb_serial_without_connect(self):
        calls = []

        def fake_run(cmd, **_kwargs):
            calls.append(cmd)
            return _proc(
                cmd,
                stdout='List of devices attached\n56091FDCR001UM\tdevice\n',
            )

        with mock.patch.object(
            remoting_test.subprocess, 'run', side_effect=fake_run
        ):
            serial = remoting_test.verify_android_device()

        self.assertEqual(serial, '56091FDCR001UM')
        self.assertEqual(calls, [[remoting_test.ADB_PATH, 'devices']])

    def test_verify_android_device_falls_back_to_connect_and_succeeds(self):
        devices_calls = [
            'List of devices attached\n\n',
            (
                'List of devices attached\n'
                f'{remoting_test.RECEIVER_IP}\tdevice\n'
            ),
        ]
        calls = []

        def fake_run(cmd, **_kwargs):
            calls.append(cmd)
            if cmd[1] == 'devices':
                return _proc(cmd, stdout=devices_calls.pop(0))
            return _proc(cmd)

        with mock.patch.object(
            remoting_test.subprocess, 'run', side_effect=fake_run
        ):
            serial = remoting_test.verify_android_device()

        self.assertEqual(serial, remoting_test.RECEIVER_IP)
        self.assertEqual(
            calls,
            [
                [remoting_test.ADB_PATH, 'devices'],
                [
                    remoting_test.ADB_PATH,
                    'connect',
                    remoting_test.RECEIVER_IP,
                ],
                [remoting_test.ADB_PATH, 'devices'],
            ],
        )

    def test_verify_android_device_raises_when_no_device_attached(self):
        def fake_run(cmd, **_kwargs):
            return _proc(cmd, stdout='List of devices attached\n\n')

        with mock.patch.object(
            remoting_test.subprocess, 'run', side_effect=fake_run
        ):
            with self.assertRaisesRegex(
                remote_transport.RemoteDeviceError,
                'No Android device found',
            ):
                remoting_test.verify_android_device()

    def test_verify_android_device_lists_non_ready_states(self):
        out = (
            '* daemon started successfully\n'
            'List of devices attached\n'
            'SER1\tunauthorized\n'
            'SER2\toffline\n'
        )

        def fake_run(cmd, **_kwargs):
            return _proc(cmd, stdout=out)

        with mock.patch.object(
            remoting_test.subprocess, 'run', side_effect=fake_run
        ):
            with self.assertRaises(remote_transport.RemoteDeviceError) as ctx:
                remoting_test.verify_android_device()

        self.assertIn('SER1 (unauthorized)', str(ctx.exception))
        self.assertIn('SER2 (offline)', str(ctx.exception))

    def test_setup_android_receiver_raises_if_reverse_fails(self):
        def fake_run(cmd, **_kwargs):
            if cmd[1] == 'devices':
                return _proc(
                    cmd, stdout='List of devices attached\nSER1\tdevice\n'
                )
            if cmd[1] == 'reverse':
                return _proc(cmd, returncode=1, stderr='error: closed')
            return _proc(cmd)

        with mock.patch.object(
            remoting_test.subprocess, 'run', side_effect=fake_run
        ):
            with self.assertRaisesRegex(
                remote_transport.RemoteDeviceError,
                'ADB reverse tunnel',
            ):
                remoting_test.setup_android_receiver()


class DismissSystemDialogsTest(unittest.TestCase):
    def test_force_stops_cellbroadcast_when_alert_dialog_focused(self):
        cmds = []

        def fake_run(cmd, **_kwargs):
            cmds.append(cmd)
            if cmd[-2:] == ['dumpsys', 'window']:
                return _proc(
                    cmd,
                    stdout=(
                        'mCurrentFocus=Window{1 u0 '
                        'com.google.android.cellbroadcastreceiver/'
                        'com.android.cellbroadcastreceiver.'
                        'CellBroadcastAlertDialog}\n'
                    ),
                )
            return _proc(cmd)

        with mock.patch.object(
            remoting_test.subprocess, 'run', side_effect=fake_run
        ):
            remoting_test.dismiss_android_system_dialogs()

        adb = remoting_test.ADB_PATH
        self.assertIn(
            [
                adb,
                'shell',
                'am',
                'force-stop',
                'com.google.android.cellbroadcastreceiver',
            ],
            cmds,
        )
        self.assertIn(
            [
                adb,
                'shell',
                'am',
                'force-stop',
                'com.android.cellbroadcastreceiver',
            ],
            cmds,
        )
        self.assertIn([adb, 'shell', 'input', 'keyevent', 'KEYCODE_HOME'], cmds)

    def test_skips_force_stop_when_no_alert_dialog(self):
        cmds = []

        def fake_run(cmd, **_kwargs):
            cmds.append(cmd)
            if cmd[-2:] == ['dumpsys', 'window']:
                return _proc(
                    cmd,
                    stdout='mCurrentFocus=Window{1 u0 NexusLauncherActivity}\n',
                )
            return _proc(cmd)

        with mock.patch.object(
            remoting_test.subprocess, 'run', side_effect=fake_run
        ):
            remoting_test.dismiss_android_system_dialogs()

        self.assertFalse(any('force-stop' in cmd for cmd in cmds))


class AndroidChromeSetupTest(unittest.TestCase):
    def test_configure_runs_even_after_gsutil_install_failure(self):
        cmds = []

        def fake_run(cmd, **_kwargs):
            cmds.append(cmd)
            if 'cp' in cmd:
                raise subprocess.CalledProcessError(1, cmd)
            return _proc(cmd)

        with mock.patch.object(
            remoting_test.subprocess, 'run', side_effect=fake_run
        ):
            installed = remoting_test.install_chrome_on_android('161.0.8198.0')
            remoting_test.configure_android_chrome()

        self.assertFalse(installed)
        adb = remoting_test.ADB_PATH
        self.assertIn([adb, 'shell', 'pm', 'clear', 'com.android.chrome'], cmds)
        self.assertIn(
            [
                adb,
                'shell',
                'am',
                'set-debug-app',
                '--persistent',
                'com.android.chrome',
            ],
            cmds,
        )
        self.assertTrue(
            any(
                cmd[:2] == [adb, 'shell']
                and '/data/local/tmp/chrome-command-line' in cmd[2]
                and '--autoplay-policy=no-user-gesture-required' in cmd[2]
                for cmd in cmds
            )
        )


class RunTestsWorkflowTest(unittest.TestCase):
    def test_missing_android_device_fails_setup_fast(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            results_path = os.path.join(tmp_dir, 'output.json')
            reporter = test_results.TestReporter(output_path=results_path)
            with (
                mock.patch.object(common, 'RECORDINGS_DIR', f'{tmp_dir}/rec'),
                mock.patch.object(common, 'TRACES_DIR', f'{tmp_dir}/traces'),
                mock.patch.object(common, 'teardown_test_environment'),
                mock.patch.object(common, 'cleanup_binaries'),
                mock.patch.object(common, 'finalize_results'),
                mock.patch.object(
                    remoting_test.subprocess,
                    'run',
                    return_value=_proc(
                        ['adb', 'devices'],
                        stdout='List of devices attached\n\n',
                    ),
                ),
                mock.patch.object(
                    remoting_test, 'setup_test_environment'
                ) as setup_env,
                mock.patch.object(remoting_test, 'run_video_case') as run_video,
                mock.patch.object(
                    remoting_test.sys,
                    'argv',
                    [
                        'openscreen_remoting_performance_test.py',
                        '--receiver',
                        'android',
                    ],
                ),
            ):
                with self.assertRaises(remote_transport.RemoteDeviceError):
                    with reporter:
                        remoting_test._run_tests(reporter)

            with open(results_path, encoding='utf-8') as f:
                results_json = json.load(f)

        setup_env.assert_not_called()
        run_video.assert_not_called()
        setup_entry = results_json['tests'][test_results.SETUP_CASE]
        self.assertEqual(setup_entry['actual'], 'FAIL')
        self.assertEqual(setup_entry['failure_kind'], 'infra')
        for video in common.VIDEOS:
            entry = results_json['tests'][video['name']]
            self.assertEqual(entry['actual'], 'SKIP')
            self.assertEqual(entry['failure_kind'], 'infra')

    def test_run_tests_configures_android_chrome_after_install_failure(self):
        cmds = []

        def fake_run(cmd, **_kwargs):
            cmds.append(cmd)
            if cmd[1] == 'devices':
                return _proc(
                    cmd, stdout='List of devices attached\nSER1\tdevice\n'
                )
            if 'cp' in cmd:
                raise subprocess.CalledProcessError(1, cmd)
            return _proc(cmd)

        with tempfile.TemporaryDirectory() as tmp_dir:
            results_path = os.path.join(tmp_dir, 'output.json')
            reporter = test_results.TestReporter(output_path=results_path)
            with (
                mock.patch.object(common, 'RECORDINGS_DIR', f'{tmp_dir}/rec'),
                mock.patch.object(common, 'TRACES_DIR', f'{tmp_dir}/traces'),
                mock.patch.object(common, 'teardown_test_environment'),
                mock.patch.object(common, 'cleanup_binaries'),
                mock.patch.object(common, 'finalize_results'),
                mock.patch.object(
                    remoting_test.subprocess, 'run', side_effect=fake_run
                ),
                mock.patch.object(
                    remoting_test,
                    'setup_test_environment',
                    return_value=(mock.MagicMock(), None, '161.0.8198.0'),
                ),
                mock.patch.object(remoting_test, 'run_video_case'),
                mock.patch.object(
                    remoting_test.sys,
                    'argv',
                    [
                        'openscreen_remoting_performance_test.py',
                        '--receiver',
                        'android',
                    ],
                ),
            ):
                with reporter:
                    remoting_test._run_tests(reporter)

            with open(results_path, encoding='utf-8') as f:
                results_json = json.load(f)

        self.assertEqual(
            results_json['tests'][test_results.SETUP_CASE]['actual'], 'PASS'
        )
        adb = remoting_test.ADB_PATH
        self.assertIn([adb, 'shell', 'pm', 'clear', 'com.android.chrome'], cmds)
        self.assertTrue(
            any(
                cmd[:2] == [adb, 'shell']
                and '/data/local/tmp/chrome-command-line' in cmd[2]
                for cmd in cmds
            )
        )


if __name__ == '__main__':
    unittest.main()
