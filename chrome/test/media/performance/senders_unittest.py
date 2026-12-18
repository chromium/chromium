#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for senders.py."""

import http.client
import io
import json
import os
import subprocess
import tempfile
import unittest
from unittest import mock
import urllib.error

import perf_test_fakes as fakes
from perf_test_fakes import MAC_HOST, NO_ROUTE, WIN_HOST, completed, make_args
from remote_transport import RemoteDeviceError, SenderUnreachableError
import senders

_WIN_CIM_CMD = (
    'powershell -Command "(Get-CimInstance Win32_Processor).Architecture"'
)
_WIN_ENV_CMD = (
    'powershell -Command "if ($env:PROCESSOR_ARCHITEW6432) '
    '{ $env:PROCESSOR_ARCHITEW6432 } else '
    '{ $env:PROCESSOR_ARCHITECTURE }"'
)
_WIN_VER_CMD = (
    'powershell -Command "[System.Environment]::OSVersion.Version.ToString()"'
)
_MAC_UNAME = '/usr/bin/uname -m'
_MAC_SW_VERS = '/usr/bin/sw_vers -productVersion'
_MAC_CHECK = senders.MacSender.CHROMEDRIVER_CHECK_CMD
_MAC_KILL = senders.MacSender.TERMINATE_CHROMEDRIVER_CMD
_MAC_RM_BINARIES = "sh -c 'rm -rf /tmp/chrome* /tmp/chromedriver*'"

_CFT_BASE = 'https://storage.example/120.0.1.2'
_CHROME_URL = f'{_CFT_BASE}/mac-arm64/chrome-mac-arm64.zip'
_DRIVER_URL = f'{_CFT_BASE}/mac-arm64/chromedriver-mac-arm64.zip'
_MAC_CACHE = '/Users/Shared/cft_cache/120.0.1.2'
_MAC_APP = f'{_MAC_CACHE}/chrome-mac-arm64/Google Chrome for Testing.app'
_MAC_DRIVER = f'{_MAC_CACHE}/chromedriver-mac-arm64/chromedriver'
_MAC_INSTALLED_CHECK = (
    f"[ -d '{_MAC_APP}' ] && [ -f '{_MAC_DRIVER}' ] && "
    "echo 'EXISTS' || echo 'MISSING'"
)
# Quarantine is cleared in the partial dir, before it is renamed into the
# cache.
_MAC_XATTR = (
    f'xattr -cr {_MAC_CACHE}.partial/chrome-mac-arm64 && '
    f'xattr -cr {_MAC_CACHE}.partial/chromedriver-mac-arm64'
)
_MAC_CHMOD = f'chmod +x {_MAC_DRIVER}'

_WIN_CHROME_URL = f'{_CFT_BASE}/win64/chrome-win64.zip'
_WIN_DRIVER_URL = f'{_CFT_BASE}/win64/chromedriver-win64.zip'
_WIN_CACHE = 'C:/cft_temp/cft_cache/120.0.1.2'
_WIN_APP = f'{_WIN_CACHE}/chrome-win64/chrome.exe'
_WIN_DRIVER = f'{_WIN_CACHE}/chromedriver-win64/chromedriver.exe'
_WIN_MKDIR = (
    "powershell -Command \"if (!(Test-Path 'C:/cft_temp/cft_cache')) "
    "{ New-Item -ItemType Directory -Path 'C:/cft_temp/cft_cache' -Force }\""
)
_WIN_INSTALLED_CHECK = (
    f"powershell -Command \"if ((Test-Path '{_WIN_APP}') -and "
    f"(Test-Path '{_WIN_DRIVER}')) "
    "{ Write-Output 'EXISTS' } else { Write-Output 'MISSING' }\""
)
_WIN_SETUP_PREFIX = 'powershell -Command "Set-Variable -Name ErrorAction'
_WIN_TASK_DELETE = (
    'powershell -Command "schtasks /delete /tn StartChromeDriverTask /f"'
)
_WIN_TASK_CREATE = (
    'powershell -Command "schtasks /create /tn '
    "StartChromeDriverTask /tr "
    "'C:/cft_temp/start_chromedriver.bat' /sc ONCE /st 23:59 "
    '/IT /f"'
)
_WIN_TASK_RUN = 'powershell -Command "schtasks /run /tn StartChromeDriverTask"'
_MISSING = completed(stdout='MISSING\n')
_EXISTS = completed(stdout='EXISTS\n')


def _mac(**kwargs):
    return senders.make_sender(make_args(**kwargs))


def _win():
    return senders.make_sender(make_args(sender=WIN_HOST, sender_os='win'))


class MakeSenderTest(unittest.TestCase):
    def test_registry_covers_every_sender_os(self):
        self.assertEqual(
            {
                os_name: cls.__name__
                for os_name, cls in senders.SENDER_CLASSES.items()
            },
            {
                'mac': 'MacSender',
                'linux': 'LinuxSender',
                'cros': 'CrosSender',
                'win': 'WindowsSender',
            },
        )

    def test_unknown_os_raises(self):
        with self.assertRaises(NotImplementedError):
            senders.make_sender(make_args(sender_os='beos'))

    def test_tmp_dirs(self):
        self.assertEqual(senders.MacSender.TMP_DIR, '/tmp')
        self.assertEqual(senders.LinuxSender.TMP_DIR, '/tmp')
        self.assertEqual(senders.CrosSender.TMP_DIR, '/usr/local/tmp')
        self.assertEqual(senders.WindowsSender.TMP_DIR, 'C:/cft_temp')

    def test_testing_rsa_fallback_only_enabled_for_cros(self):
        for sender_os in ('mac', 'linux', 'win', 'cros'):
            with self.subTest(sender_os=sender_os):
                with mock.patch(
                    'remote_transport.make_transport'
                ) as make_transport:
                    senders.make_sender(make_args(sender_os=sender_os))
                make_transport.assert_called_once_with(
                    MAC_HOST,
                    fakes.USER,
                    allow_testing_rsa=(sender_os == 'cros'),
                )


class CftChannelVersionTest(unittest.TestCase):
    def _response(self, payload):
        resp = io.BytesIO(json.dumps(payload).encode())
        resp.__enter__ = lambda s: s
        resp.__exit__ = lambda *args: None
        return resp

    def test_returns_channel_version(self):
        payload = {
            'channels': {
                'Stable': {'version': '157.0.1.0'},
                'Beta': {'version': '158.0.2.0'},
            }
        }
        with mock.patch(
            'urllib.request.urlopen', return_value=self._response(payload)
        ) as urlopen:
            self.assertEqual(senders.cft_channel_version('beta'), '158.0.2.0')
        urlopen.assert_called_once_with(
            senders.perf_config.CFT_CHANNELS_JSON_URL, timeout=30
        )

    def test_missing_channel_raises(self):
        with mock.patch(
            'urllib.request.urlopen',
            return_value=self._response({'channels': {}}),
        ):
            with self.assertRaisesRegex(RuntimeError, 'no dev version'):
                senders.cft_channel_version('dev')

    def test_unknown_channel_raises(self):
        with self.assertRaises(ValueError):
            senders.cft_channel_version('nightly')


class DownloadCftUrlsTest(unittest.TestCase):
    def setUp(self):
        super().setUp()
        sleep_patch = mock.patch('time.sleep')
        self.addCleanup(sleep_patch.stop)
        self.sleep = sleep_patch.start()
        self.payload = json.dumps(
            {
                'versions': [
                    {
                        'version': '119.0.0.1',
                        'downloads': {
                            'chrome': [
                                {'platform': 'mac-arm64', 'url': 'http://c119'}
                            ],
                            'chromedriver': [
                                {'platform': 'mac-arm64', 'url': 'http://d119'}
                            ],
                        },
                    },
                    {
                        'version': '120.0.1.2',
                        'downloads': {
                            'chrome': [
                                {
                                    'platform': 'mac-arm64',
                                    'url': _CHROME_URL,
                                }
                            ],
                            'chromedriver': [
                                {
                                    'platform': 'mac-arm64',
                                    'url': _DRIVER_URL,
                                }
                            ],
                        },
                    },
                ]
            }
        ).encode()

    def _response(self):
        resp = io.BytesIO(self.payload)
        resp.__enter__ = lambda s: s
        resp.__exit__ = lambda *args: None
        return resp

    def test_matches_milestone_prefix_and_sets_timeout(self):
        with mock.patch(
            'urllib.request.urlopen', return_value=self._response()
        ) as urlopen:
            with self.assertLogs(level='INFO'):
                result = senders.download_cft_urls('mac-arm64', '119')
        self.assertEqual(result, ('119.0.0.1', 'http://c119', 'http://d119'))
        urlopen.assert_called_once_with(
            senders.perf_config.CFT_JSON_URL, timeout=30
        )
        self.sleep.assert_not_called()

    def test_defaults_to_latest_version(self):
        with mock.patch(
            'urllib.request.urlopen', return_value=self._response()
        ):
            with self.assertLogs(level='INFO'):
                result = senders.download_cft_urls('mac-arm64')
        self.assertEqual(result, ('120.0.1.2', _CHROME_URL, _DRIVER_URL))

    def test_retries_transient_errors_with_exponential_backoff(self):
        with mock.patch(
            'urllib.request.urlopen',
            side_effect=[
                urllib.error.URLError('temporary failure'),
                http.client.IncompleteRead(b'{'),
                self._response(),
            ],
        ) as urlopen:
            with self.assertLogs(level='WARNING') as logs:
                result = senders.download_cft_urls('mac-arm64', '120')
        self.assertEqual(result, ('120.0.1.2', _CHROME_URL, _DRIVER_URL))
        self.assertEqual(urlopen.call_count, 3)
        self.assertEqual(
            self.sleep.call_args_list, [mock.call(2), mock.call(4)]
        )
        self.assertEqual(len(logs.output), 2)

    def test_raises_after_exhausting_attempts(self):
        error = urllib.error.URLError('503 Service Unavailable')
        with mock.patch('urllib.request.urlopen', side_effect=error) as urlopen:
            with self.assertLogs(level='WARNING'):
                with self.assertRaises(RuntimeError) as ctx:
                    senders.download_cft_urls('mac-arm64', '120')
        self.assertEqual(urlopen.call_count, 3)
        self.assertEqual(
            self.sleep.call_args_list, [mock.call(2), mock.call(4)]
        )
        self.assertIn('after 3 attempts', str(ctx.exception))
        self.assertIs(ctx.exception.__cause__, error)

    def test_unknown_version_raises(self):
        with mock.patch(
            'urllib.request.urlopen', return_value=self._response()
        ):
            with self.assertLogs(level='INFO'):
                with self.assertRaisesRegex(
                    RuntimeError, 'Could not find downloads for version 999'
                ):
                    senders.download_cft_urls('mac-arm64', '999')


class DetectPlatformTest(fakes.SenderTestCase):
    def test_unreachable_mac_raises_before_uname(self):
        self.make_unreachable()
        with self.assertLogs(level='WARNING'):
            with self.assertRaises(SenderUnreachableError):
                _mac().detect_platform()
        self.run.assert_not_called()

    def test_mac_healthy(self):
        self.ssh.responses[_MAC_UNAME] = completed(stdout='arm64\n')
        self.ssh.responses[_MAC_SW_VERS] = completed(stdout='14.5\n')
        self.assertEqual(
            _mac().detect_platform(), {'arch': 'arm64', 'os_version': '14.5'}
        )

    def test_mac_empty_uname_raises_with_raw_output(self):
        self.ssh.responses[_MAC_UNAME] = completed(stderr='boom')
        self.ssh.responses[_MAC_SW_VERS] = completed(stdout='14.5\n')
        with self.assertRaises(RemoteDeviceError) as ctx:
            _mac().detect_platform()
        msg = str(ctx.exception)
        self.assertIn('arch', msg)
        self.assertIn(MAC_HOST, msg)
        self.assertIn('sender_os=mac', msg)
        self.assertIn("'boom'", msg)
        self.assertNotIn('os_version', msg)

    def test_linux_maps_x86_64(self):
        self.ssh.responses['uname -m'] = completed(stdout='x86_64\n')
        self.ssh.responses['uname -r'] = completed(stdout='6.1.0\n')
        self.assertEqual(
            _mac(sender_os='linux').detect_platform(),
            {'arch': 'x64', 'os_version': '6.1.0'},
        )

    def test_cros_uses_fixed_os_version(self):
        self.ssh.responses['/usr/bin/uname -m'] = completed(stdout='x86_64\n')
        self.assertEqual(
            _mac(sender_os='cros').detect_platform(),
            {'arch': 'x64', 'os_version': 'cros'},
        )

    def test_win_cim_codes(self):
        self.ssh.responses[_WIN_VER_CMD] = completed(stdout='10.0\n')
        for code, expected in (('9', 'x64'), ('12', 'x64'), ('0', 'x86')):
            with self.subTest(code=code):
                self.ssh.responses[_WIN_CIM_CMD] = completed(stdout=code)
                self.assertEqual(_win().detect_platform()['arch'], expected)
        self.assertFalse(self.ssh.ran(_WIN_ENV_CMD))

    # Spec case 6.
    def test_win_empty_probes_raise_instead_of_returning_x86(self):
        self.ssh.responses[_WIN_CIM_CMD] = completed(stdout='')
        self.ssh.responses[_WIN_ENV_CMD] = completed(stdout='')
        self.ssh.responses[_WIN_VER_CMD] = completed(stdout='10.0.22631.0\n')

        with self.assertRaises(RemoteDeviceError) as ctx:
            _win().detect_platform()

        msg = str(ctx.exception)
        self.assertIn(WIN_HOST, msg)
        self.assertIn('sender_os=win', msg)
        # Both the CIM and the environment fallback probes are reported.
        self.assertIn('Get-CimInstance', msg)
        self.assertIn('PROCESSOR_ARCHITECTURE', msg)

    def test_win_unknown_arch_does_not_become_x86(self):
        self.ssh.responses[_WIN_CIM_CMD] = completed(stdout='')
        self.ssh.responses[_WIN_ENV_CMD] = completed(stdout='IA64\n')
        self.ssh.responses[_WIN_VER_CMD] = completed(stdout='10.0\n')
        with self.assertRaises(RemoteDeviceError):
            _win().detect_platform()

    def test_win_fallback_maps_known_values(self):
        self.ssh.responses[_WIN_CIM_CMD] = completed(stdout='')
        self.ssh.responses[_WIN_VER_CMD] = completed(stdout='10.0\n')
        for raw, expected in (
            ('AMD64', 'x64'),
            ('ARM64', 'x64'),
            ('x86', 'x86'),
        ):
            with self.subTest(raw=raw):
                self.ssh.responses[_WIN_ENV_CMD] = completed(
                    stdout=f'{raw}\r\n'
                )
                self.assertEqual(_win().detect_platform()['arch'], expected)

    def test_local_sender_uses_platform_module(self):
        with (
            mock.patch('senders.platform.machine', return_value='x86_64'),
            mock.patch('senders.platform.release', return_value='6.1'),
        ):
            info = _mac(sender='localhost').detect_platform()
        self.assertEqual(info, {'arch': 'x64', 'os_version': '6.1'})
        self.run.assert_not_called()


class TerminateChromedriverTest(fakes.SenderTestCase):
    # Spec case 7.
    def test_255_raises_and_does_not_report_gone(self):
        self.ssh.responses[_MAC_CHECK] = completed(255, stderr=NO_ROUTE)
        sender = _mac()

        with self.assertLogs(level='INFO') as logs:
            with self.assertRaises(SenderUnreachableError) as ctx:
                sender.terminate_chromedriver()

        self.assertIn(NO_ROUTE, str(ctx.exception))
        self.assertFalse(any('confirmed gone' in l for l in logs.output))  # noqa: E741
        # Later cleanup must see the sender as unreachable.
        self.assertTrue(_mac().transport.known_unreachable)

    def test_255_on_kill_command_raises(self):
        self.ssh.responses[_MAC_KILL] = completed(255, stderr=NO_ROUTE)
        with self.assertLogs(level='ERROR'):
            with self.assertRaises(SenderUnreachableError):
                _mac().terminate_chromedriver()
        self.assertFalse(self.ssh.ran(_MAC_CHECK))

    def test_grep_exit_1_means_no_processes(self):
        self.ssh.responses[_MAC_CHECK] = completed(1, stdout='')
        with self.assertLogs(level='INFO') as logs:
            _mac().terminate_chromedriver()
        self.assertTrue(any('confirmed gone' in l for l in logs.output))  # noqa: E741

    def test_unreachable_sender_raises_before_any_ssh(self):
        self.make_unreachable()
        with self.assertLogs(level='WARNING'):
            with self.assertRaises(SenderUnreachableError):
                _mac().terminate_chromedriver()
        self.run.assert_not_called()

    def test_lingering_processes_raise(self):
        self.ssh.responses[_MAC_CHECK] = completed(stdout='123 chromedriver')
        with self.assertLogs(level='INFO'):
            with self.assertRaises(RuntimeError):
                _mac().terminate_chromedriver()
        self.assertEqual(self.ssh.remote_commands.count(_MAC_CHECK), 15)

    def test_posix_kill_does_not_match_its_own_shell(self):
        # `pkill -f chrome` matched the remote shell running the command and
        # dropped the SSH session (rc=255) on the ChromeOS DUT.
        for cls in (senders.LinuxSender, senders.CrosSender):
            with self.subTest(cls=cls.__name__):
                cmd = cls.TERMINATE_CHROMEDRIVER_CMD
                self.assertNotIn('pkill -f', cmd)
                self.assertIn('pkill -x chromedriver', cmd)
                self.assertIn('pkill -x chrome ', cmd)


class WaitForChromedriverTest(fakes.SenderTestCase):
    def test_ready(self):
        self.ssh.responses[senders.MacSender.STATUS_CMD] = completed(
            stdout='200'
        )
        with self.assertLogs(level='INFO') as logs:
            _mac().wait_for_chromedriver()
        self.assertIn('INFO:root:Chromedriver is ready.', logs.output)

    def test_never_ready_dumps_logs_and_raises(self):
        self.ssh.responses[senders.MacSender.STATUS_CMD] = completed(
            stdout='000'
        )
        log_cmd = 'tail -n 200 /tmp/chromedriver_*.log 2>/dev/null || true'
        self.ssh.responses[log_cmd] = completed(stdout='driver crashed')
        with self.assertLogs(level='WARNING') as logs:
            with self.assertRaises(RuntimeError):
                _mac().wait_for_chromedriver()
        self.assertTrue(any('driver crashed' in l for l in logs.output))  # noqa: E741

    def test_dead_sender_raises_without_polling(self):
        status = senders.MacSender.STATUS_CMD
        self.ssh.responses[status] = completed(255, stderr=NO_ROUTE)
        with self.assertLogs(level='ERROR'):
            with self.assertRaises(SenderUnreachableError):
                _mac().wait_for_chromedriver()
        self.assertEqual(self.ssh.remote_commands.count(status), 1)

    def test_retries_after_timeout(self):
        status = senders.MacSender.STATUS_CMD
        ready = completed(stdout='200')

        def run(argv, **kwargs):
            if argv[-1] == status and not self.ssh.ran(status):
                self.ssh.remote_commands.append(status)
                raise subprocess.TimeoutExpired('ssh', 120)
            return self.ssh(argv, **kwargs)

        self.ssh.responses[status] = ready
        self.run.side_effect = run
        with self.assertLogs(level='WARNING'):
            _mac().wait_for_chromedriver()
        self.assertEqual(self.ssh.remote_commands.count(status), 2)

    def test_does_not_swallow_unexpected_errors(self):
        status = senders.MacSender.STATUS_CMD

        def run(argv, **kwargs):
            if argv[-1] == status:
                self.ssh.remote_commands.append(status)
                raise TypeError('bug')
            return self.ssh(argv, **kwargs)

        self.run.side_effect = run
        with self.assertRaises(TypeError):
            _mac().wait_for_chromedriver()
        self.assertEqual(self.ssh.remote_commands.count(status), 1)


class InstallChromeTest(fakes.SenderTestCase):
    def setUp(self):
        super().setUp()
        self.download = self._patch(
            'senders.download_cft_urls',
            return_value=('120.0.1.2', _CHROME_URL, _DRIVER_URL),
        )
        self.ssh.responses[_MAC_UNAME] = completed(stdout='arm64\n')
        self.ssh.responses[_MAC_SW_VERS] = completed(stdout='14.5\n')

    def test_unreachable_stops_before_cft_download(self):
        self.make_unreachable()
        with self.assertLogs(level='WARNING'):
            with self.assertRaises(SenderUnreachableError) as ctx:
                _mac().install_chrome(None)
        self.download.assert_not_called()
        self.run.assert_not_called()
        self.assertNotIn('Unsupported OS/Arch', str(ctx.exception))

    def test_unsupported_arch_raises(self):
        self.ssh.responses[_MAC_UNAME] = completed(stdout='ppc\n')
        with self.assertRaises(NotImplementedError) as ctx:
            _mac().install_chrome(None)
        self.assertIn('mac/ppc', str(ctx.exception))
        self.download.assert_not_called()

    def test_mac_downloads_when_missing_and_starts_chromedriver(self):
        self.ssh.responses[_MAC_INSTALLED_CHECK] = [_MISSING, _EXISTS]
        sender = _mac()
        app_path, version = sender.install_chrome('120')

        self.download.assert_called_once_with('mac-arm64', '120')
        self.assertEqual(version, '120.0.1.2')
        self.assertEqual(app_path, _MAC_APP)
        self.assertEqual(sender.driver_path, _MAC_DRIVER)
        self.assertTrue(
            any(
                f'curl {senders.CURL_DOWNLOAD_FLAGS} {_CHROME_URL} ' in c
                for c in self.ssh.remote_commands
            )
        )
        self.assertTrue(self.ssh.ran(_MAC_XATTR))
        self.assertTrue(self.ssh.ran(_MAC_CHMOD))
        spawned = self.popen.call_args[0][0][-1]
        self.assertTrue(spawned.startswith(f'nohup {_MAC_DRIVER} --port='))
        self.assertIn('--allowed-origins="*"', spawned)

    def test_mac_skips_download_when_installed(self):
        self.ssh.responses[_MAC_INSTALLED_CHECK] = _EXISTS
        sender = _mac()
        sender.install_chrome('120')
        self.assertFalse(self.ssh.ran_prefix('curl'))
        self.assertEqual(sender.driver_path, _MAC_DRIVER)
        self.popen.assert_called_once()

    def test_mac_download_failure_raises_with_stderr(self):
        self.ssh.responses[_MAC_INSTALLED_CHECK] = _MISSING
        self.ssh.default = completed(
            22, stderr='curl: (22) The requested URL returned error: 404'
        )
        with self.assertRaises(RuntimeError) as ctx:
            _mac().install_chrome('120')
        msg = str(ctx.exception)
        self.assertIn('downloading and unzipping Chrome', msg)
        self.assertIn('rc=22', msg)
        self.assertIn('error: 404', msg)
        self.assertFalse(self.ssh.ran(_MAC_XATTR))
        self.popen.assert_not_called()

    def test_mac_ssh_drop_during_download_is_infra_failure(self):
        self.ssh.responses[_MAC_INSTALLED_CHECK] = _MISSING
        self.ssh.default = completed(255, stderr=NO_ROUTE)
        with self.assertLogs(level='ERROR'):
            with self.assertRaises(SenderUnreachableError):
                _mac().install_chrome('120')

    def test_mac_missing_after_install_raises(self):
        self.ssh.responses[_MAC_INSTALLED_CHECK] = _MISSING
        with self.assertRaises(RuntimeError) as ctx:
            _mac().install_chrome('120')
        self.assertIn('missing', str(ctx.exception))
        self.assertIn(_MAC_APP, str(ctx.exception))
        self.popen.assert_not_called()

    def test_mac_xattr_failure_raises(self):
        self.ssh.responses[_MAC_INSTALLED_CHECK] = [_MISSING, _EXISTS]
        self.ssh.responses[_MAC_XATTR] = completed(1, stderr='xattr: denied')
        with self.assertRaises(RuntimeError) as ctx:
            _mac().install_chrome('120')
        self.assertIn('xattr: denied', str(ctx.exception))
        self.popen.assert_not_called()

    def test_chmod_failure_raises_before_spawning(self):
        self.ssh.responses[_MAC_INSTALLED_CHECK] = _EXISTS
        self.ssh.responses[_MAC_CHMOD] = completed(1, stderr='read-only')
        with self.assertRaises(RuntimeError) as ctx:
            _mac().install_chrome('120')
        self.assertIn('read-only', str(ctx.exception))
        self.popen.assert_not_called()

    def test_cros_does_not_start_chromedriver(self):
        self.ssh.responses['/usr/bin/uname -m'] = completed(stdout='x86_64\n')
        self.ssh.default = _EXISTS
        sender = _mac(sender_os='cros')
        app_path, _ = sender.install_chrome('120')
        self.assertTrue(app_path.startswith('/usr/local/tmp/'))
        self.assertEqual(
            sender.driver_path,
            '/usr/local/tmp/cft_cache/120.0.1.2/chromedriver-mac-arm64/'
            'chromedriver',
        )
        self.download.assert_called_once_with('linux64', '120')
        self.popen.assert_not_called()

    def test_mac_clears_quarantine_before_publishing_to_cache(self):
        self.ssh.responses[_MAC_INSTALLED_CHECK] = [_MISSING, _EXISTS]
        _mac().install_chrome('120')
        commands = self.ssh.remote_commands
        download = [c for c in commands if 'curl' in c]
        self.assertEqual(len(download), 1)
        self.assertTrue(
            download[0].startswith(f"rm -rf '{_MAC_CACHE}.partial' && ")
        )
        self.assertIn(
            f"-o '{_MAC_CACHE}.partial/chrome-mac-arm64.zip'", download[0]
        )
        self.assertNotIn('mv ', download[0])
        finalize = (
            f"rm -rf '{_MAC_CACHE}' && mv '{_MAC_CACHE}.partial' '{_MAC_CACHE}'"
        )
        self.assertLess(commands.index(download[0]), commands.index(_MAC_XATTR))
        self.assertLess(commands.index(_MAC_XATTR), commands.index(finalize))

    def test_mac_xattr_failure_does_not_publish_to_cache(self):
        self.ssh.responses[_MAC_INSTALLED_CHECK] = [_MISSING, _EXISTS]
        self.ssh.responses[_MAC_XATTR] = completed(1, stderr='xattr: denied')
        with self.assertRaises(RuntimeError):
            _mac().install_chrome('120')
        self.assertFalse(any('mv ' in c for c in self.ssh.remote_commands))

    def test_mac_cache_hit_marks_version_used_and_prunes(self):
        self.ssh.responses[_MAC_INSTALLED_CHECK] = _EXISTS
        with self.assertLogs(level='INFO') as logs:
            _mac().install_chrome('120')
        self.assertTrue(
            self.ssh.ran(
                f"touch '{_MAC_CACHE}' && cd '/Users/Shared/cft_cache' && "
                f"ls -1t | tail -n +{senders.CFT_CACHE_VERSIONS + 1} | "
                'while read -r old; do rm -rf "$old"; done'
            )
        )
        self.assertTrue(
            any(
                'Using cached Chrome for Testing 120.0.1.2' in line
                for line in logs.output
            )
        )

    def test_prune_failure_does_not_block_the_run(self):
        self.ssh.responses[_MAC_INSTALLED_CHECK] = _EXISTS
        self.ssh.default = completed(1, stderr='Permission denied')
        self.ssh.responses[_MAC_CHMOD] = completed()
        with self.assertLogs(level='WARNING'):
            _mac().install_chrome('120')
        self.popen.assert_called_once()

    def test_binaries_cleanup_keeps_the_cache(self):
        for sender_os in ('mac', 'linux', 'cros'):
            with self.subTest(sender_os=sender_os):
                sender = _mac(sender_os=sender_os)
                # pylint: disable-next=protected-access
                command = sender._binaries_cleanup_command()
                self.assertNotIn('cft_cache', command)
        # pylint: disable-next=protected-access
        self.assertNotIn('cft_cache', _win()._binaries_cleanup_command())


class InstallChromeWindowsTest(fakes.SenderTestCase):
    def setUp(self):
        super().setUp()
        self.download = self._patch(
            'senders.download_cft_urls',
            return_value=('120.0.1.2', _WIN_CHROME_URL, _WIN_DRIVER_URL),
        )
        self.ssh.responses[_WIN_CIM_CMD] = completed(stdout='9')
        self.ssh.responses[_WIN_VER_CMD] = completed(stdout='10.0\n')
        self.ssh.responses[_WIN_INSTALLED_CHECK] = [_MISSING, _EXISTS]

    def test_installs_and_schedules_chromedriver(self):
        sender = _win()
        app_path, _ = sender.install_chrome('120')

        self.download.assert_called_once_with('win64', '120')
        self.assertEqual(app_path, _WIN_APP)
        self.assertEqual(sender.driver_path, _WIN_DRIVER)
        self.assertTrue(self.ssh.ran(_WIN_MKDIR))
        setup = [
            c
            for c in self.ssh.remote_commands
            if c.startswith(_WIN_SETUP_PREFIX)
        ]
        self.assertEqual(len(setup), 1)
        self.assertIn(
            f"curl.exe {senders.CURL_DOWNLOAD_FLAGS} '{_WIN_CHROME_URL}'",
            setup[0],
        )
        for command in (_WIN_TASK_DELETE, _WIN_TASK_CREATE, _WIN_TASK_RUN):
            self.assertTrue(self.ssh.ran(command), command)

    def test_mkdir_command_is_valid_powershell(self):
        # Regression test: the command used to be a plain string with
        # doubled braces and a literal "{tmp}".
        _win().install_chrome('120')
        self.assertTrue(self.ssh.ran(_WIN_MKDIR))
        for command in self.ssh.remote_commands:
            self.assertNotIn('{{', command)
            self.assertNotIn('{tmp}', command)

    def test_mkdir_failure_raises(self):
        self.ssh.responses[_WIN_MKDIR] = completed(1, stderr='access denied')
        with self.assertRaises(RuntimeError) as ctx:
            _win().install_chrome('120')
        self.assertIn('creating C:/cft_temp', str(ctx.exception))
        self.assertFalse(self.ssh.ran_prefix(_WIN_SETUP_PREFIX))

    def test_setup_failure_raises(self):
        self.ssh.default = completed(1, stderr='bad zip')
        self.ssh.responses[_WIN_MKDIR] = completed()
        with self.assertRaises(RuntimeError) as ctx:
            _win().install_chrome('120')
        self.assertIn('bad zip', str(ctx.exception))
        self.assertFalse(self.ssh.ran(_WIN_TASK_CREATE))

    def test_missing_after_setup_raises_even_if_rc_0(self):
        # curl.exe/tar.exe failures do not set PowerShell's exit code.
        self.ssh.responses[_WIN_INSTALLED_CHECK] = _MISSING
        with self.assertRaises(RuntimeError):
            _win().install_chrome('120')
        self.assertFalse(self.ssh.ran(_WIN_TASK_CREATE))

    def test_schtasks_create_failure_raises(self):
        self.ssh.responses[_WIN_TASK_CREATE] = completed(
            1, stderr='ERROR: Access is denied.'
        )
        with self.assertRaises(RuntimeError) as ctx:
            _win().install_chrome('120')
        self.assertIn('scheduling chromedriver', str(ctx.exception))
        self.assertIn('Access is denied', str(ctx.exception))
        self.assertFalse(self.ssh.ran(_WIN_TASK_RUN))

    def test_download_unzips_into_partial_dir_then_moves(self):
        _win().install_chrome('120')
        setup = [
            c
            for c in self.ssh.remote_commands
            if c.startswith(_WIN_SETUP_PREFIX)
        ][0]
        self.assertIn(f"-o '{_WIN_CACHE}.partial/chrome-win64.zip'", setup)
        move = (
            f"Move-Item -Path '{_WIN_CACHE}.partial' "
            f"-Destination '{_WIN_CACHE}'"
        )
        self.assertIn(move, setup)
        # The tar branch must leave the directory before moving it.
        self.assertIn("Set-Location 'C:/cft_temp/cft_cache' }", setup)

    def test_download_checks_files_before_publishing_to_cache(self):
        # curl.exe and tar.exe failures do not stop PowerShell, so the
        # command checks for their output before the Move-Item.
        _win().install_chrome('120')
        setup = [
            c
            for c in self.ssh.remote_commands
            if c.startswith(_WIN_SETUP_PREFIX)
        ][0]
        partial = f'{_WIN_CACHE}.partial'
        for path in (
            f'{partial}/chrome-win64/chrome.exe',
            f'{partial}/chrome-win64/resources.pak',
            f'{partial}/chromedriver-win64/chromedriver.exe',
        ):
            self.assertIn(f"Test-Path '{path}'", setup)
        self.assertLess(setup.index('throw'), setup.index('Move-Item'))
        # sshd's PowerShell login shell expands $ variables to empty.
        self.assertNotIn('$', setup)

    def test_cache_hit_skips_download_and_prunes(self):
        self.ssh.responses[_WIN_INSTALLED_CHECK] = _EXISTS
        with self.assertLogs(level='INFO'):
            _win().install_chrome('120')
        self.assertFalse(self.ssh.ran_prefix(_WIN_SETUP_PREFIX))
        prune = [c for c in self.ssh.remote_commands if 'Select-Object' in c]
        self.assertEqual(len(prune), 1)
        self.assertIn(f"(Get-Item '{_WIN_CACHE}').LastWriteTime", prune[0])
        self.assertIn(
            f'Select-Object -Skip {senders.CFT_CACHE_VERSIONS}', prune[0]
        )
        self.assertNotIn('$_', prune[0])

    def test_console_log_reads_newest_cached_driver_logs(self):
        # pylint: disable-next=protected-access
        command = _win()._console_log_command()
        self.assertIn("'C:/cft_temp/cft_cache/*/chromedriver-win*'", command)
        self.assertIn('Select-Object -First 2', command)
        self.assertNotIn('$', command)

    def test_schtasks_delete_failure_is_tolerated(self):
        self.ssh.responses[_WIN_TASK_DELETE] = completed(
            1, stderr='ERROR: The system cannot find the file specified.'
        )
        _win().install_chrome('120')
        self.assertTrue(self.ssh.ran(_WIN_TASK_RUN))


class ChromeBinaryPathTest(unittest.TestCase):
    def test_per_os(self):
        cases = {
            'mac': (
                '/tmp/c/Google Chrome for Testing.app',
                '/tmp/c/Google Chrome for Testing.app/Contents/MacOS/'
                'Google Chrome for Testing',
            ),
            'linux': ('/tmp/c/chrome', '/tmp/c/chrome'),
            'win': (_WIN_APP, _WIN_APP),
        }
        for sender_os, (app_path, binary) in cases.items():
            with self.subTest(sender_os=sender_os):
                sender = senders.make_sender(make_args(sender_os=sender_os))
                self.assertEqual(sender.chrome_binary_path(app_path), binary)


class LocalLinuxSenderTest(unittest.TestCase):
    """The lab host acting as its own sender (--sender localhost)."""

    def _sender(self, sender='localhost', sender_os='linux'):
        return senders.make_sender(
            make_args(sender=sender, sender_os=sender_os)
        )

    def test_local_linux_adds_headless_host_switches(self):
        self.assertEqual(
            self._sender().extra_chrome_args(),
            [
                '--no-sandbox',
                '--window-size=1920,1080',
                '--window-position=0,0',
            ],
        )

    def test_local_linux_skips_hardware_h264_only(self):
        sender = self._sender()
        self.assertIn('H.264', sender.codec_skip_reason('H264'))
        self.assertIsNone(sender.codec_skip_reason('VP8'))
        self.assertIsNone(sender.codec_skip_reason('VP9'))
        for other, sender_os in ((MAC_HOST, 'linux'), ('localhost', 'cros')):
            with self.subTest(sender=other, sender_os=sender_os):
                self.assertIsNone(
                    self._sender(other, sender_os).codec_skip_reason('H264')
                )

    def test_other_senders_add_no_switches(self):
        cases = (
            (MAC_HOST, 'linux'),
            ('localhost', 'cros'),
            ('localhost', 'mac'),
            (WIN_HOST, 'win'),
        )
        for sender, sender_os in cases:
            with self.subTest(sender=sender, sender_os=sender_os):
                self.assertEqual(
                    self._sender(sender, sender_os).extra_chrome_args(), []
                )

    def test_virtual_display_is_noop_unless_local_linux_without_display(self):
        cases = (
            ((MAC_HOST, 'linux'), {}),
            (('localhost', 'cros'), {}),
            (('localhost', 'linux'), {'DISPLAY': ':0'}),
        )
        for (sender, sender_os), env in cases:
            with self.subTest(sender=sender, sender_os=sender_os, env=env):
                with (
                    mock.patch.dict('os.environ', env, clear=True),
                    mock.patch('senders.subprocess.Popen') as popen,
                ):
                    with self._sender(sender, sender_os).virtual_display():
                        pass
                popen.assert_not_called()

    def test_virtual_display_starts_xvfb_and_restores_display(self):
        proc = mock.MagicMock()

        def fake_popen(argv, **kwargs):
            self.assertEqual(argv[0], 'Xvfb')
            self.assertIn('1920x1080x24', argv)
            os.write(kwargs['pass_fds'][0], b'99\n')
            return proc

        with (
            mock.patch.dict('os.environ', {}, clear=True),
            mock.patch('senders.subprocess.Popen', side_effect=fake_popen),
        ):
            with self.assertLogs(level='INFO'):
                with self._sender().virtual_display():
                    self.assertEqual(os.environ['DISPLAY'], ':99')
            self.assertNotIn('DISPLAY', os.environ)
        proc.terminate.assert_called_once()

    def test_virtual_display_raises_if_xvfb_exits_without_a_display(self):
        proc = mock.MagicMock()
        proc.poll.return_value = 1
        with (
            mock.patch.dict('os.environ', {}, clear=True),
            mock.patch('senders.subprocess.Popen', return_value=proc),
        ):
            with self.assertRaisesRegex(RuntimeError, 'Xvfb did not start'):
                with self._sender().virtual_display():
                    pass
            self.assertNotIn('DISPLAY', os.environ)
        proc.terminate.assert_called_once()

    def test_virtual_display_closes_pipe_fds_on_popen_failure(self):
        opened_fds = []
        orig_pipe = os.pipe

        def tracking_pipe():
            fds = orig_pipe()
            opened_fds.extend(fds)
            return fds

        with (
            mock.patch.dict('os.environ', {}, clear=True),
            mock.patch('senders.os.pipe', side_effect=tracking_pipe),
            mock.patch(
                'senders.subprocess.Popen',
                side_effect=FileNotFoundError('Xvfb'),
            ),
        ):
            with self.assertRaises(FileNotFoundError):
                with self._sender().virtual_display():
                    pass

        self.assertEqual(len(opened_fds), 2)
        for fd in opened_fds:
            with self.assertRaises(OSError):
                os.fstat(fd)


class LocalInstallTest(fakes.SenderTestCase):
    def test_app_path_follows_sender_os(self):
        self.run.side_effect = None
        self.run.return_value = completed()
        self._patch('os.path.exists', return_value=True)
        self._patch('platform.machine', return_value='x86_64')
        self._patch(
            'senders.download_cft_urls',
            return_value=('120.0.1.2', _CHROME_URL, _DRIVER_URL),
        )
        cache = '/var/tmp/cft_cache/120.0.1.2'
        cases = {
            'mac': f'{cache}/chrome-mac-arm64/Google Chrome for Testing.app',
            'linux': f'{cache}/chrome-mac-arm64/chrome',
            'win': f'{cache}/chrome-mac-arm64/chrome.exe',
        }
        for sender_os, expected in cases.items():
            with self.subTest(sender_os=sender_os):
                sender = senders.make_sender(
                    make_args(sender='localhost', sender_os=sender_os)
                )
                with self.assertLogs(level='INFO'):
                    app_path, _ = sender.install_chrome('120')
                self.assertEqual(app_path, expected)
                self.assertEqual(
                    sender.driver_path,
                    f'{cache}/chromedriver-mac-arm64/chromedriver',
                )

    def test_local_prune_keeps_newest_versions(self):
        with tempfile.TemporaryDirectory() as root:
            for i in range(senders.CFT_CACHE_VERSIONS + 2):
                path = os.path.join(root, f'120.0.0.{i}')
                os.mkdir(path)
                os.utime(path, (1000 + i, 1000 + i))
            # The version in use is the oldest, but it must survive.
            in_use = os.path.join(root, '120.0.0.0')
            with self.assertLogs(level='INFO'):
                # pylint: disable-next=protected-access
                senders._prune_local_cft_cache(root, in_use)
            kept = sorted(os.listdir(root))
        self.assertEqual(len(kept), senders.CFT_CACHE_VERSIONS)
        self.assertIn('120.0.0.0', kept)
        self.assertNotIn('120.0.0.1', kept)
        self.assertNotIn('120.0.0.2', kept)

    def test_local_download_uses_retry_flags(self):
        self.run.side_effect = None
        self.run.return_value = completed()
        self._patch('os.path.exists', return_value=False)
        self._patch('platform.machine', return_value='x86_64')
        self._patch(
            'senders.download_cft_urls',
            return_value=('120.0.1.2', _CHROME_URL, _DRIVER_URL),
        )
        sender = senders.make_sender(
            make_args(sender='localhost', sender_os='linux')
        )
        with self.assertLogs(level='INFO'):
            sender.install_chrome('120')
        download_cmd = self.run.call_args_list[0][0][0]
        self.assertIn(
            f'curl {senders.CURL_DOWNLOAD_FLAGS} {_CHROME_URL}', download_cmd
        )


class CleanupTest(fakes.SenderTestCase):
    def test_cleanup_binaries_skips_when_sender_unreachable(self):
        self.fail_preflight()
        with self.assertLogs(level='INFO') as logs:
            _mac().cleanup_binaries()
        self.run.assert_not_called()
        self.assertIn(fakes.SKIP_LOG, logs.output)
        self.assertFalse(
            any('Cleaned up remote' in l for l in logs.output),  # noqa: E741
            logs.output,  # noqa: E741
        )
        self.assertFalse(any('confirmed gone' in l for l in logs.output))  # noqa: E741

    def test_cleanup_binaries_skips_when_terminate_finds_255(self):
        self.ssh.responses[_MAC_CHECK] = completed(255, stderr=NO_ROUTE)
        with self.assertLogs(level='INFO') as logs:
            _mac().cleanup_binaries()
        self.assertFalse(self.ssh.ran(_MAC_RM_BINARIES))
        self.assertIn(fakes.SKIP_LOG, logs.output)

    def test_cleanup_binaries_warns_on_nonzero_rc(self):
        self.ssh.responses[_MAC_RM_BINARIES] = completed(
            1, stderr='rm: permission denied'
        )
        with self.assertLogs(level='INFO') as logs:
            _mac().cleanup_binaries()
        self.assertFalse(any('Cleaned up remote' in l for l in logs.output))  # noqa: E741
        self.assertTrue(
            any(
                l.startswith('WARNING')
                and 'rc=1' in l
                and 'permission denied' in l
                for l in logs.output  # noqa: E741
            ),
            logs.output,
        )

    def test_cleanup_binaries_logs_success_on_rc_0(self):
        with self.assertLogs(level='INFO') as logs:
            _mac().cleanup_binaries()
        self.assertIn(
            'INFO:root:Cleaned up remote Chrome/Chromedriver directories.',
            logs.output,
        )

    def test_cleanup_binaries_never_raises(self):
        _mac().verify_connectivity()
        self.run.side_effect = TimeoutError('ssh hung')
        with self.assertLogs(level='WARNING'):
            _mac().cleanup_binaries()

    def test_cleanup_commands_per_os(self):
        expected = {
            'mac': ("sh -c 'rm -f /tmp/*.zip'", _MAC_RM_BINARIES),
            'linux': ("sh -c 'rm -f /tmp/*.zip'", _MAC_RM_BINARIES),
            'cros': (
                "sh -c 'rm -f /usr/local/tmp/*.zip'",
                "sh -c 'rm -rf /usr/local/tmp/chrome* "
                "/usr/local/tmp/chromedriver*'",
            ),
            'win': (
                'powershell -Command "Remove-Item -Path C:/cft_temp/*.zip '
                '-Force -ErrorAction SilentlyContinue"',
                'powershell -Command "Remove-Item -Path '
                'C:/cft_temp/chrome*,C:/cft_temp/chromedriver* '
                '-Recurse -Force -ErrorAction SilentlyContinue"',
            ),
        }
        for sender_os, (downloads, binaries) in expected.items():
            with self.subTest(sender_os=sender_os):
                self.ssh.remote_commands.clear()
                sender = senders.make_sender(make_args(sender_os=sender_os))
                with self.assertLogs(level='INFO'):
                    sender.cleanup_downloads()
                    sender.cleanup_binaries()
                self.assertTrue(self.ssh.ran(downloads), downloads)
                self.assertEqual(self.ssh.remote_commands[-1], binaries)


class MonitoringTest(fakes.SenderTestCase):
    def test_glances_start_and_stop(self):
        sender = _mac()
        sender.start_monitoring('/tmp/g.csv')
        spawned = self.popen.call_args[0][0][-1]
        self.assertEqual(
            spawned,
            'python3 -m glances -t 1 --export csv '
            '--export-csv-file /tmp/g.csv --quiet',
        )

        proc = mock.MagicMock()
        sender.stop_monitoring(proc, '/tmp/g.csv', '/out/g.csv')
        proc.terminate.assert_called_once()
        self.assertEqual(
            self.ssh.remote_commands,
            ['rm -f /tmp/g.csv', 'pkill -f glances', 'rm -f /tmp/g.csv'],
        )
        self.assertEqual(
            self.ssh.copies[0][-2:],
            [f'{fakes.USER}@{MAC_HOST}:/tmp/g.csv', '/out/g.csv'],
        )

    def test_stop_monitoring_removes_remote_csv_on_copy_timeout(self):
        sender = _win()
        with mock.patch.object(
            sender,
            'copy_from',
            side_effect=subprocess.TimeoutExpired('scp', 30),
        ):
            with self.assertRaises(subprocess.TimeoutExpired):
                sender.stop_monitoring(
                    None, 'C:/Users/Public/g.csv', '/out/g.csv'
                )
        self.assertIn(
            "powershell -Command \"Remove-Item -Path 'C:/Users/Public/g.csv' "
            "-Force -ErrorAction SilentlyContinue\"",
            self.ssh.remote_commands,
        )

    def test_stop_monitoring_removes_remote_csv_on_kill_timeout(self):
        sender = _mac()
        with mock.patch.object(
            sender,
            'run',
            side_effect=[
                subprocess.TimeoutExpired('ssh', 120),
                fakes.completed(),
            ],
        ) as mock_run:
            with self.assertRaises(subprocess.TimeoutExpired):
                sender.stop_monitoring(None, '/tmp/g.csv', '/out/g.csv')
        self.assertEqual(
            [c.args[0] for c in mock_run.call_args_list],
            ['pkill -f glances', 'rm -f /tmp/g.csv'],
        )

    def test_cros_uses_power_log(self):
        sender = _mac(sender_os='cros')
        sender.start_monitoring('/tmp/g.csv')
        self.assertIn('rm -f /tmp/cros_power.txt', self.ssh.remote_commands)
        spawned = self.popen.call_args[0][0][-1]
        # Battery current is 0 on AC, so the log uses the RAPL energy counter.
        self.assertIn('/sys/class/powercap/intel-rapl:0/energy_uj', spawned)
        self.assertNotIn('power_supply', spawned)

        self.ssh.remote_commands.clear()
        sender.stop_monitoring(None, '/tmp/g.csv', '/out/g.csv')
        self.assertIn('rm -f /tmp/cros_power.txt', self.ssh.remote_commands)
        self.assertEqual(self.ssh.copies[0][-1], '/out/g.csv')

    def test_windows_removes_csv_with_powershell(self):
        _win().stop_monitoring(None, 'C:/cft_temp/g.csv', '/out/g.csv')
        self.assertEqual(
            self.ssh.remote_commands[-1],
            "powershell -Command \"Remove-Item -Path 'C:/cft_temp/g.csv' "
            "-Force -ErrorAction SilentlyContinue\"",
        )
        self.assertFalse(self.ssh.ran_prefix('rm '))

    def test_windows_glances_and_terminate_commands_avoid_dollar_vars(self):
        self.assertNotIn('$', senders.WindowsSender.GLANCES_KILL_CMD)
        self.assertIn('taskkill', senders.WindowsSender.GLANCES_KILL_CMD)
        self.assertNotIn('$', senders.WindowsSender.TERMINATE_CHROMEDRIVER_CMD)
        self.assertIn(
            'C:/Users/Public/glances_*.csv',
            senders.WindowsSender.TERMINATE_CHROMEDRIVER_CMD,
        )
        self.assertIn(
            'scoped_dir*',
            senders.WindowsSender.TERMINATE_CHROMEDRIVER_CMD,
        )

    def test_kills_monitor_that_ignores_terminate(self):
        proc = mock.MagicMock()
        proc.wait.side_effect = subprocess.TimeoutExpired('ssh', 5)
        with self.assertLogs(level='WARNING'):
            _mac().stop_monitoring(proc, '/tmp/g.csv', '/out/g.csv')
        proc.terminate.assert_called_once()
        proc.kill.assert_called_once()


if __name__ == '__main__':
    unittest.main()
