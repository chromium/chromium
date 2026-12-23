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


class CastRemotingModeTest(unittest.TestCase):
    def test_get_chrome_options_cast_mode_omits_headless_and_disable_gpu(self):
        cast_opts = remoting_test._get_chrome_options(
            remoting_test.RECEIVER_TYPE_CAST
        )
        self.assertNotIn('--headless=new', cast_opts)
        self.assertNotIn('--disable-gpu', cast_opts)
        self.assertIn('--media-router-cast-allow-all-ips', cast_opts)

        android_opts = remoting_test._get_chrome_options('android')
        self.assertIn('--headless=new', android_opts)
        self.assertIn('--disable-gpu', android_opts)

    def test_start_tab_mirroring_retries_and_succeeds(self):
        driver = mock.MagicMock()
        driver.execute_cdp_cmd.side_effect = [
            common.WEBDRIVER_ERRORS[0]('sink not ready'),
            None,
        ]
        with mock.patch.object(remoting_test.time, 'sleep') as sleep_mock:
            remoting_test.start_tab_mirroring(
                driver, 'Sabrina-Lab', max_retries=3
            )

        self.assertEqual(driver.execute_cdp_cmd.call_count, 2)
        driver.execute_cdp_cmd.assert_called_with(
            'Cast.startTabMirroring', {'sinkName': 'Sabrina-Lab'}
        )
        sleep_mock.assert_called_once_with(1)

    def test_start_tab_mirroring_raises_after_exhausting_retries(self):
        driver = mock.MagicMock()
        driver.execute_cdp_cmd.side_effect = common.WEBDRIVER_ERRORS[0](
            'sink unavailable'
        )
        with mock.patch.object(remoting_test.time, 'sleep'):
            with self.assertRaisesRegex(
                RuntimeError, 'Failed to start tab mirroring to Sabrina-Lab'
            ):
                remoting_test.start_tab_mirroring(
                    driver, 'Sabrina-Lab', max_retries=2
                )

    def test_run_tests_cast_mode_skips_android_adb_setup(self):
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
                    remoting_test, 'setup_android_receiver'
                ) as setup_android,
                mock.patch.object(
                    remoting_test, 'install_chrome_on_android'
                ) as install_android,
                mock.patch.object(
                    remoting_test, 'configure_android_chrome'
                ) as config_android,
                mock.patch.object(
                    remoting_test,
                    'setup_test_environment',
                    return_value=(mock.MagicMock(), None, '161.0.8198.0'),
                ) as setup_env,
                mock.patch.object(remoting_test, 'run_video_case') as run_video,
                mock.patch.object(
                    remoting_test.sys,
                    'argv',
                    [
                        'openscreen_remoting_performance_test.py',
                        '--receiver-type=cast',
                        '--receiver=Sabrina-Lab',
                        '--fullscreen',
                    ],
                ),
            ):
                with reporter:
                    remoting_test._run_tests(reporter)

            with open(results_path, encoding='utf-8') as f:
                results_json = json.load(f)

        setup_android.assert_not_called()
        install_android.assert_not_called()
        config_android.assert_not_called()
        setup_env.assert_called_once()
        self.assertEqual(run_video.call_count, len(common.VIDEOS))
        self.assertEqual(
            results_json['tests'][test_results.SETUP_CASE]['actual'], 'PASS'
        )

    def test_run_performance_test_cast_mode_starts_and_stops_mirroring(self):
        driver = mock.MagicMock()
        video_el = mock.MagicMock()
        driver.execute_cdp_cmd.return_value = {}
        args = mock.MagicMock(
            receiver='Sabrina-Lab',
            receiver_type=remoting_test.RECEIVER_TYPE_CAST,
            fullscreen=True,
        )

        with (
            mock.patch.object(remoting_test, 'WebDriverWait') as wait_cls,
            mock.patch.object(
                remoting_test, '_wait_js_condition', return_value=True
            ),
            mock.patch.object(remoting_test.common, 'StartProcess'),
            mock.patch.object(remoting_test.time, 'sleep') as sleep_mock,
            mock.patch.object(
                remoting_test.common.video_analyzer,
                'from_original_video',
                return_value={'smoothness': 99.0},
            ),
            mock.patch.object(remoting_test.common, 'calculate_psnr_ssim'),
            mock.patch.object(remoting_test, 'FUCHSIA_INFRA_AVAILABLE', False),
            mock.patch.object(
                remoting_test.os.path, 'exists', return_value=False
            ),
        ):
            wait_cls.return_value.until.return_value = video_el
            remoting_test.run_performance_test('1080p60fps.mp4', driver, args)

        cdp_calls = [c.args for c in driver.execute_cdp_cmd.call_args_list]
        self.assertIn(('Cast.enable', {'presentationUrl': ''}), cdp_calls)
        self.assertIn(
            ('Cast.startTabMirroring', {'sinkName': 'Sabrina-Lab'}), cdp_calls
        )
        self.assertIn(
            (
                'Runtime.evaluate',
                {
                    'expression': (
                        "document.getElementById('video').requestFullscreen()"
                    ),
                    'userGesture': True,
                    'awaitPromise': True,
                },
            ),
            cdp_calls,
        )
        self.assertIn(
            ('Cast.stopCasting', {'sinkName': 'Sabrina-Lab'}), cdp_calls
        )
        self.assertEqual(
            driver.execute_script.call_args_list,
            [
                mock.call(
                    'arguments[0].pause(); arguments[0].currentTime = 0;',
                    video_el,
                ),
                mock.call(
                    'arguments[0].currentTime = 0; arguments[0].play();',
                    video_el,
                ),
            ],
        )
        self.assertIn(
            mock.call(remoting_test.CAST_TEARDOWN_SETTLE_SEC),
            sleep_mock.call_args_list,
        )

    def test_run_performance_test_records_quality_without_fuchsia(self):
        driver = mock.MagicMock()
        driver.execute_cdp_cmd.return_value = {}
        args = mock.MagicMock(
            receiver='Sabrina-Lab',
            receiver_type=remoting_test.RECEIVER_TYPE_CAST,
            fullscreen=False,
        )

        with (
            mock.patch.object(remoting_test, 'WebDriverWait'),
            mock.patch.object(
                remoting_test, '_wait_js_condition', return_value=True
            ),
            mock.patch.object(remoting_test.common, 'StartProcess'),
            mock.patch.object(remoting_test.time, 'sleep'),
            mock.patch.object(
                remoting_test.common.video_analyzer,
                'from_original_video',
                return_value={'smoothness': 99.0},
            ),
            mock.patch.object(remoting_test.common, 'calculate_psnr_ssim'),
            mock.patch.object(remoting_test, 'FUCHSIA_INFRA_AVAILABLE', False),
            mock.patch.object(
                remoting_test.os.path, 'exists', return_value=False
            ),
            mock.patch.object(remoting_test.common, 'measures') as measures,
        ):
            remoting_test.run_performance_test('1080p60fps.mp4', driver, args)

        measures.average.assert_any_call(
            '1080p60fps.mp4', 'video_perf', 'smoothness'
        )
        recorded = {
            c.args[2]: c
            for c in measures.average.call_args_list
            if c.args[1] == 'video_perf' and len(c.args) == 3
        }
        self.assertEqual(set(recorded), set(remoting_test.common.METRICS))

    def test_request_video_fullscreen_raises_on_exception_details(self):
        driver = mock.MagicMock()
        driver.execute_cdp_cmd.return_value = {
            'exceptionDetails': {'text': 'TypeError: not granted'}
        }
        with self.assertRaisesRegex(RuntimeError, 'Failed to enter fullscreen'):
            remoting_test.request_video_fullscreen(driver)


if __name__ == '__main__':
    unittest.main()
