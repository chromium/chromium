#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for the common.py wrappers used by the perf test scripts."""

import os
import subprocess
import unittest
from unittest import mock

from selenium.common.exceptions import (
    SessionNotCreatedException,
    WebDriverException,
)
import urllib3

import perf_test_fakes as fakes
from perf_test_fakes import NO_ROUTE, completed, make_args
import common
import cros_setup
import media_metrics
import perf_config


class ReexportTest(unittest.TestCase):
    def test_scripts_can_still_reach_shared_names(self):
        for name in (
            'REPO_ROOT',
            'TRACES_DIR',
            'RECORDINGS_DIR',
            'SERVER_PORT',
            'REMOTE_URL',
            'LOCAL_HOST_IP',
            'WIN_REMOTE_TMP_DIR',
            'CHROME_DISABLED_FEATURES',
            'FAIL_CODE',
            'METRICS',
            'VIDEOS',
            'measures',
            'server',
            'video_analyzer',
            'StartProcess',
            'make_sender',
            'setup_cros_environment',
            'calculate_psnr_ssim',
            'finalize_results',
            'parse_glances_csv_and_record',
            'ReceiverAdbError',
            'ReceiverUnreachableError',
            'RemoteDeviceError',
            'verify_receiver_connectivity',
        ):
            with self.subTest(name=name):
                self.assertTrue(hasattr(common, name))


class AcceptanceTest(fakes.SenderTestCase):
    """An unreachable Mac sender stops setup before uname or CfT download."""

    def test_unreachable_mac_fails_fast_with_actionable_error(self):
        self.make_unreachable()
        sender = common.make_sender(make_args())
        with mock.patch('senders.download_cft_urls') as download:
            with self.assertLogs(level='INFO') as logs:
                with self.assertRaises(common.SenderUnreachableError) as ctx:
                    sender.verify_connectivity()
                    sender.terminate_chromedriver()
                    sender.install_chrome(None)
                common.teardown_test_environment(None, None, make_args())
                common.cleanup_binaries(make_args())
        download.assert_not_called()
        self.run.assert_not_called()

        msg = str(ctx.exception)
        self.assertIn('is not reachable on port 22', msg)
        self.assertIn('infra failure, not a test failure', msg)
        self.assertNotIn('Unsupported OS/Arch', msg)
        for line in logs.output:
            self.assertNotIn('confirmed gone', line)
            self.assertNotIn('Cleaned up remote', line)
            self.assertNotIn('Cleaned up tmp files', line)

    def test_setup_cros_environment_stops_before_crossbench(self):
        self.make_unreachable()
        with (
            mock.patch('senders.download_cft_urls') as download,
            mock.patch('cros_setup._prepare_crossbench_imports') as prepare,
        ):
            with self.assertLogs(level='WARNING'):
                with self.assertRaises(common.SenderUnreachableError):
                    common.setup_cros_environment(
                        make_args(sender_os='cros'), None, []
                    )
            download.assert_not_called()
            prepare.assert_not_called()
        self.run.assert_not_called()


class TeardownTest(fakes.SenderTestCase):
    def test_teardown_skips_remote_cleanup_when_unreachable(self):
        self.fail_preflight()
        with self.assertLogs(level='WARNING') as logs:
            common.teardown_test_environment(None, None, make_args())
        self.run.assert_not_called()
        self.assertIn(fakes.SKIP_LOG, logs.output)

    def test_teardown_warns_on_nonzero_rc(self):
        self.ssh.responses["sh -c 'rm -f /tmp/*.zip'"] = completed(
            255, stderr=NO_ROUTE
        )
        with self.assertLogs(level='INFO') as logs:
            common.teardown_test_environment(None, None, make_args())
        self.assertFalse(
            any('Cleaned up tmp files' in l for l in logs.output),  # noqa: E741
            logs.output,  # noqa: E741
        )
        self.assertTrue(any('rc=255' in l for l in logs.output))  # noqa: E741

    def test_teardown_logs_success(self):
        with self.assertLogs(level='INFO') as logs:
            common.teardown_test_environment(None, None, make_args())
        self.assertIn(
            'INFO:root:Cleaned up tmp files on remote machine.', logs.output
        )

    def test_teardown_never_raises(self):
        self.run.side_effect = subprocess.TimeoutExpired(cmd='ssh', timeout=120)
        with self.assertLogs(level='WARNING'):
            common.teardown_test_environment(None, None, make_args())

    def test_teardown_stops_driver_and_tunnel(self):
        driver = mock.MagicMock()
        tunnel = mock.MagicMock()
        tunnel.poll.return_value = None
        with self.assertLogs(level='INFO'):
            common.teardown_test_environment(driver, tunnel, make_args())
        driver.quit.assert_called_once()
        tunnel.terminate.assert_called_once()

    def test_teardown_stops_crossbench_forwarding(self):
        cb_platform = mock.MagicMock(spec=['ports'])
        with self.assertLogs(level='INFO'):
            common.teardown_test_environment(
                None, cb_platform, make_args(sender_os='cros')
            )
        cb_platform.ports.stop_reverse_forward.assert_called_once_with(
            common.SERVER_PORT
        )

    def test_unknown_sender_os_does_not_raise(self):
        with self.assertLogs(level='WARNING'):
            common.teardown_test_environment(
                None, None, make_args(sender_os=None)
            )
            common.cleanup_binaries(make_args(sender_os=None))
        self.run.assert_not_called()


class CleanupBinariesTest(fakes.SenderTestCase):
    def test_cleanup_binaries_skips_when_sender_unreachable(self):
        self.fail_preflight()
        with self.assertLogs(level='INFO') as logs:
            common.cleanup_binaries(make_args(), '120.0.1.2')
        self.run.assert_not_called()
        self.assertIn(fakes.SKIP_LOG, logs.output)

    def test_cleanup_binaries_logs_success_on_rc_0(self):
        with self.assertLogs(level='INFO') as logs:
            common.cleanup_binaries(make_args())
        self.assertIn(
            'INFO:root:Cleaned up remote Chrome/Chromedriver directories.',
            logs.output,
        )


class DumpRemoteLogsTest(fakes.SenderTestCase):
    def test_uses_per_os_log_command(self):
        cases = {
            'mac': 'tail -n 200 /tmp/chromedriver_*.log 2>/dev/null || true',
            'cros': (
                'tail -n 200 /usr/local/tmp/chromedriver_*.log '
                '2>/dev/null || true'
            ),
            'win': 'powershell -Command "Get-ChildItem -Path '
            "'C:/cft_temp/cft_cache/*/chromedriver-win*' "
            "-Filter 'chromedriver_*.log' -ErrorAction SilentlyContinue | "
            'Sort-Object LastWriteTime -Descending | Select-Object -First 2 | '
            'Get-Content -Tail 200"',
        }
        for sender_os, command in cases.items():
            with self.subTest(sender_os=sender_os):
                self.ssh.responses[command] = completed(stdout='log line')
                with self.assertLogs(level='ERROR') as logs:
                    common.dump_remote_logs(make_args(sender_os=sender_os))
                self.assertTrue(any('log line' in l for l in logs.output))  # noqa: E741

    def test_ssh_errors_are_logged_not_raised(self):
        self.run.side_effect = subprocess.TimeoutExpired('ssh', 30)
        with self.assertLogs(level='WARNING') as logs:
            common.dump_remote_logs(make_args())
        self.assertTrue(
            any(
                'Could not dump remote console logs' in line
                for line in logs.output
            ),
            logs.output,
        )

    def test_unexpected_errors_are_logged_not_raised(self):
        self.run.side_effect = TypeError('bug')
        with self.assertLogs(level='WARNING') as logs:
            common.dump_remote_logs(make_args())
        self.assertTrue(
            any('TypeError: bug' in line for line in logs.output), logs.output
        )


class ConnectToRemoteDriverTest(unittest.TestCase):
    def setUp(self):
        super().setUp()
        patcher = mock.patch('time.sleep')
        self.addCleanup(patcher.stop)
        patcher.start()

    def test_retries_while_tunnel_is_down(self):
        tunnel_down = urllib3.exceptions.MaxRetryError(None, common.REMOTE_URL)
        driver = mock.MagicMock()
        with mock.patch(
            'selenium.webdriver.Remote', side_effect=[tunnel_down, driver]
        ) as remote:
            with self.assertLogs(level='INFO'):
                self.assertIs(common.connect_to_remote_driver('opts'), driver)
        self.assertEqual(remote.call_count, 2)

    def test_gives_up_with_last_error(self):
        error = WebDriverException('session not created')
        with mock.patch('selenium.webdriver.Remote', side_effect=error):
            with self.assertLogs(level='INFO'):
                with self.assertRaises(RuntimeError) as ctx:
                    common.connect_to_remote_driver('opts')
        self.assertIs(ctx.exception.__cause__, error)

    def test_stops_early_on_session_not_created(self):
        error = SessionNotCreatedException('DevToolsActivePort missing')
        with mock.patch(
            'selenium.webdriver.Remote', side_effect=error
        ) as remote:
            with self.assertLogs(level='INFO'):
                with self.assertRaises(RuntimeError) as ctx:
                    common.connect_to_remote_driver('opts')
        self.assertEqual(remote.call_count, common._SESSION_CREATE_ATTEMPTS)
        self.assertIs(ctx.exception.__cause__, error)

    def test_does_not_retry_unexpected_errors(self):
        with mock.patch(
            'selenium.webdriver.Remote', side_effect=TypeError('bug')
        ) as remote:
            with self.assertLogs(level='INFO'):
                with self.assertRaises(TypeError):
                    common.connect_to_remote_driver('opts')
        remote.assert_called_once()


class TeardownDriverTest(fakes.SenderTestCase):
    def test_dead_session_still_stops_tunnel(self):
        driver = mock.MagicMock()
        driver.quit.side_effect = urllib3.exceptions.MaxRetryError(None, 'u')
        tunnel = mock.MagicMock()
        tunnel.poll.return_value = None
        with self.assertLogs(level='WARNING'):
            common.teardown_test_environment(driver, tunnel, make_args())
        tunnel.terminate.assert_called_once()


class CrosSetupTest(unittest.TestCase):
    def test_install_chromedriver_returns_sender_driver_path(self):
        sender = mock.MagicMock(driver_path='/usr/local/tmp/cd/chromedriver')
        path = cros_setup.install_chromedriver(sender, '120')
        sender.install_chrome.assert_called_once_with('120')
        self.assertEqual(path, '/usr/local/tmp/cd/chromedriver')

    def test_install_chromedriver_failure_propagates(self):
        sender = mock.MagicMock()
        sender.install_chrome.side_effect = RuntimeError('curl failed')
        with self.assertRaisesRegex(RuntimeError, 'curl failed'):
            cros_setup.install_chromedriver(sender, '120')

    def test_detect_milestone(self):
        cb_platform = mock.MagicMock()
        cb_platform.app_version.return_value = 'Google Chrome 129.0.6668.100 '
        with self.assertLogs(level='INFO'):
            self.assertEqual(cros_setup.detect_milestone(cb_platform), '129')

    def test_unparsable_version_raises_instead_of_using_latest(self):
        cb_platform = mock.MagicMock()
        cb_platform.app_version.return_value = 'Google Chrome dev'
        with self.assertRaisesRegex(RuntimeError, 'Google Chrome dev'):
            cros_setup.detect_milestone(cb_platform)

    def test_prepare_crossbench_imports_adds_crossbench_to_path_once(self):
        with mock.patch.object(cros_setup.sys, 'path', ['/other']):
            cros_setup._prepare_crossbench_imports()
            cros_setup._prepare_crossbench_imports()
            self.assertEqual(
                cros_setup.sys.path,
                [perf_config.CROSSBENCH_ROOT, '/other'],
            )

    def test_crossbench_flags_uses_shared_tmp_log_and_respects_override(self):
        default_flags = cros_setup._crossbench_flags(['--v=1'])
        self.assertIn(
            ('--log-file', '/var/log/chrome/chrome_debug.log'), default_flags
        )
        custom_flags = cros_setup._crossbench_flags(
            ['--v=1', '--log-file=/var/log/chrome/chrome_debug_H264.log']
        )
        log_flags = [f for f in custom_flags if f[0] == '--log-file']
        self.assertEqual(
            log_flags, [('--log-file', '/var/log/chrome/chrome_debug_H264.log')]
        )


class ReexecWithCrossbenchPythonTest(unittest.TestCase):
    def setUp(self):
        super().setUp()
        env = {
            k: v
            for k, v in perf_config.os.environ.items()
            if k != perf_config._REEXEC_ENV
        }
        patcher = mock.patch.dict(perf_config.os.environ, env, clear=True)
        patcher.start()
        self.addCleanup(patcher.stop)
        self.execve = self.enterContext(
            mock.patch.object(perf_config.os, 'execve')
        )
        # A ChromeOS run, which is the only kind that re-executes.
        self.enterContext(
            mock.patch.object(
                perf_config.sys, 'argv', ['test.py', '--sender-os=cros']
            )
        )

    def test_execs_script_under_crossbench_spec(self):
        with (
            mock.patch.object(
                perf_config.shutil, 'which', return_value='/bin/vpython3'
            ),
            mock.patch.object(
                perf_config.sys, 'argv', ['test.py', '--sender-os', 'cros']
            ),
        ):
            perf_config.reexec_with_crossbench_python('test.py')

        path, argv, env = self.execve.call_args.args
        self.assertEqual(path, '/bin/vpython3')
        self.assertEqual(
            argv,
            [
                '/bin/vpython3',
                '-vpython-spec',
                perf_config.CROSSBENCH_VPYTHON_SPEC,
                perf_config.os.path.abspath('test.py'),
                '--sender-os',
                'cros',
            ],
        )
        self.assertEqual(env[perf_config._REEXEC_ENV], '1')

    def test_does_nothing_once_reexecuted(self):
        perf_config.os.environ[perf_config._REEXEC_ENV] = '1'
        perf_config.reexec_with_crossbench_python('test.py')
        self.execve.assert_not_called()

    def test_other_senders_stay_on_root_python(self):
        for argv in (
            ['test.py', '--sender-os', 'mac'],
            ['test.py', '--sender-os=linux'],
            ['test.py'],
        ):
            with (
                self.subTest(argv=argv),
                mock.patch.object(perf_config.sys, 'argv', argv),
            ):
                perf_config.reexec_with_crossbench_python('test.py')
        self.execve.assert_not_called()

    def test_missing_vpython_raises(self):
        with (
            mock.patch.object(perf_config.shutil, 'which', return_value=None),
            self.assertRaisesRegex(RuntimeError, 'vpython3 is not on PATH'),
        ):
            perf_config.reexec_with_crossbench_python('test.py')
        self.execve.assert_not_called()


class MediaMetricsTest(unittest.TestCase):
    def test_result_upload_failure_propagates(self):
        client = mock.MagicMock()
        client.UpdateInvocationExtendedProperties.side_effect = OSError('503')
        with (
            mock.patch('media_metrics.measures'),
            mock.patch(
                'media_metrics.result_sink.TryInitClient', return_value=client
            ),
        ):
            with self.assertLogs(level='INFO'):
                with self.assertRaisesRegex(OSError, '503'):
                    media_metrics.finalize_results('120.0.1.2')

    def test_ffmpeg_timeout_is_logged_and_records_nothing(self):
        with (
            mock.patch(
                'video_quality.measure',
                side_effect=subprocess.TimeoutExpired('ffmpeg', 300),
            ),
            mock.patch('media_metrics.measures') as mock_measures,
        ):
            with self.assertLogs(level='ERROR') as logs:
                media_metrics.calculate_psnr_ssim('v', 'rec.mp4', 'orig.mp4')
        self.assertEqual(len(logs.output), 1)
        mock_measures.average.assert_not_called()

    def test_psnr_ssim_uses_analyzer_stats_next_to_recording(self):
        with (
            mock.patch(
                'video_quality.measure',
                return_value={
                    'psnr': 32.5,
                    'ssim': 0.94,
                    'frames': 60,
                    'crop': '1432:806:12:312',
                },
            ) as measure,
            mock.patch('media_metrics.measures') as mock_measures,
        ):
            with self.assertLogs(level='INFO'):
                media_metrics.calculate_psnr_ssim(
                    'v', '/rec/clip.mp4', 'orig.mp4'
                )
        measure.assert_called_once_with(
            '/rec/clip.mp4',
            'orig.mp4',
            os.path.join(media_metrics.video_analyzer.LOG_DIR, 'clip.mp4'),
        )
        self.assertEqual(
            [c.args for c in mock_measures.average.call_args_list],
            [('v', 'video_perf', 'psnr'), ('v', 'video_perf', 'ssim')],
        )
        record = mock_measures.average.return_value.record
        self.assertEqual(
            [c.args[0] for c in record.call_args_list], [32.5, 0.94]
        )

    def test_bad_monitoring_log_is_logged(self):
        with (
            mock.patch('os.path.exists', return_value=True),
            mock.patch(
                'builtins.open', mock.mock_open(read_data='12\nnot-a-number\n')
            ),
        ):
            with self.assertLogs(level='ERROR'):
                media_metrics.parse_glances_csv_and_record(
                    'v', '/out/p.txt', 'cros'
                )

    def test_monitoring_parser_bugs_are_not_swallowed(self):
        with (
            mock.patch('os.path.exists', return_value=True),
            mock.patch(
                'media_metrics._record_glances_csv',
                side_effect=TypeError('bug'),
            ),
        ):
            with self.assertRaises(TypeError):
                media_metrics.parse_glances_csv_and_record(
                    'v', '/out/g.csv', 'mac'
                )

    def test_glances_csv_parses_underscored_headers_and_ignores_battery_pct(
        self,
    ):
        csv_data = (
            'cpu_total,sensors_Battery_value,sensors_Battery_unit\n'
            '40.0,100,%\n'
            '60.0,100,%\n'
        )
        with (
            mock.patch('os.path.exists', return_value=True),
            mock.patch('builtins.open', mock.mock_open(read_data=csv_data)),
            mock.patch('media_metrics.measures') as mock_measures,
        ):
            with self.assertLogs(level='INFO'):
                media_metrics.parse_glances_csv_and_record(
                    'v', '/out/g.csv', 'win'
                )
        mock_measures.average.assert_called_once_with(
            'v', 'video_perf', 'cpu_utilization'
        )
        mock_measures.average.return_value.record.assert_called_once_with(50.0)

    def test_glances_csv_parses_dotted_headers_and_wattage(self):
        csv_data = (
            'cpu.total,sensors.Battery.value,sensors.Battery.unit\n'
            '20.0,12.5,W\n'
            '30.0,17.5,W\n'
        )
        with (
            mock.patch('os.path.exists', return_value=True),
            mock.patch('builtins.open', mock.mock_open(read_data=csv_data)),
            mock.patch('media_metrics.measures') as mock_measures,
        ):
            with self.assertLogs(level='INFO'):
                media_metrics.parse_glances_csv_and_record(
                    'v', '/out/g.csv', 'mac'
                )
        self.assertEqual(
            [c.args for c in mock_measures.average.call_args_list],
            [
                ('v', 'video_perf', 'cpu_utilization'),
                ('v', 'video_perf', 'power_consumption_watts'),
            ],
        )
        record = mock_measures.average.return_value.record
        self.assertEqual(
            [c.args[0] for c in record.call_args_list],
            [25.0, 15.0],
        )

    def test_cros_power_log_is_microwatts_of_soc_power(self):
        with (
            mock.patch('os.path.exists', return_value=True),
            mock.patch(
                'builtins.open',
                mock.mock_open(read_data='1000000\n3000000\n\n'),
            ),
            mock.patch('media_metrics.measures') as mock_measures,
        ):
            with self.assertLogs(level='INFO'):
                media_metrics.parse_glances_csv_and_record(
                    'v', '/out/p.txt', 'cros'
                )
        mock_measures.average.assert_called_once_with(
            'v', 'video_perf', 'soc_power_watts'
        )
        mock_measures.average.return_value.record.assert_called_once_with(2.0)

    def test_empty_cros_power_log_records_nothing(self):
        with (
            mock.patch('os.path.exists', return_value=True),
            mock.patch('builtins.open', mock.mock_open(read_data='')),
            mock.patch('media_metrics.measures') as mock_measures,
        ):
            with self.assertLogs(level='WARNING'):
                media_metrics.parse_glances_csv_and_record(
                    'v', '/out/p.txt', 'cros'
                )
        mock_measures.average.assert_not_called()


if __name__ == '__main__':
    unittest.main()
