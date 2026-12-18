#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""File for testing provision_starview_device.py."""

import json
import os
import socket
import subprocess
import tempfile
import threading
import unittest
from unittest import mock

import provision_starview_device


@unittest.skipIf(os.name == 'nt', 'Fuchsia tests not supported on Windows')
class ProvisionStarviewDeviceTest(unittest.TestCase):
    """Tests for provision_starview_device.py."""

    def test_resolve_devices_explicit_and_env(self) -> None:
        self.assertEqual(
            provision_starview_device.resolve_devices(
                '/usr/bin/adb', devices=('dev-1', 'dev-2')
            ),
            ['dev-1', 'dev-2'],
        )
        with mock.patch.dict(os.environ, {'ANDROID_SERIAL': 'env-1'}):
            self.assertEqual(
                provision_starview_device.resolve_devices('/usr/bin/adb'),
                ['env-1'],
            )

    @mock.patch('provision_starview.run_adb')
    def test_resolve_devices_from_adb_devices(
        self, mock_run_adb: mock.MagicMock
    ) -> None:
        mock_run_adb.return_value = subprocess.CompletedProcess(
            [],
            0,
            'List of devices attached\n'
            'usb-1\tdevice\n'
            'usb-2\toffline\n'
            '127.0.0.1:6525\tdevice\n',
            '',
        )
        with mock.patch.dict(os.environ, {}, clear=True):
            self.assertEqual(
                provision_starview_device.resolve_devices('/usr/bin/adb'),
                ['usb-1', '127.0.0.1:6525'],
            )

    @mock.patch('provision_starview.run_adb')
    def test_resolve_devices_none_found(
        self, mock_run_adb: mock.MagicMock
    ) -> None:
        mock_run_adb.return_value = subprocess.CompletedProcess(
            [], 0, 'List of devices attached\n\n', ''
        )
        with mock.patch.dict(os.environ, {}, clear=True):
            with self.assertRaises(RuntimeError):
                provision_starview_device.resolve_devices('/usr/bin/adb')

    @mock.patch('provision_starview.run_adb')
    def test_resolve_devices_fastboot_sernum_fallback_and_precedence(
        self, mock_adb: mock.MagicMock
    ) -> None:
        for out, env, want in (
            ('u\toffline\n', {'FUCHSIA_FASTBOOT_SERNUM': 'fb'}, ['fb']),
            (
                'u\toffline\n',
                {'ANDROID_SERIAL': 'a', 'FUCHSIA_FASTBOOT_SERNUM': 'fb'},
                ['a'],
            ),
            ('u\tdevice\n', {'FUCHSIA_FASTBOOT_SERNUM': 'fb'}, ['u']),
        ):
            mock_adb.return_value = subprocess.CompletedProcess([], 0, out, '')
            with mock.patch.dict(os.environ, env, clear=True):
                self.assertEqual(
                    provision_starview_device.resolve_devices('adb'), want
                )
        self.assertEqual(
            provision_starview_device.resolve_devices('adb', ('arg',)), ['arg']
        )

    @mock.patch('provision_starview.run_shell')
    def test_force_stop_packages(self, mock_shell: mock.MagicMock) -> None:
        mock_shell.side_effect = [
            'package:org.chromium.chrome\n'
            'package:com.android.settings\n'
            'not-a-package\n',
            '',
        ]

        provision_starview_device.force_stop_packages('/usr/bin/adb', 'usb-123')

        mock_shell.assert_has_calls(
            [
                mock.call(
                    '/usr/bin/adb',
                    'usb-123',
                    ['pm', 'list', 'packages', 'org.chromium'],
                    timeout=15,
                ),
                mock.call(
                    '/usr/bin/adb',
                    'usb-123',
                    ['am', 'force-stop', 'org.chromium.chrome'],
                    timeout=15,
                ),
            ]
        )

    @mock.patch('provision_starview.run_shell')
    def test_force_stop_packages_ignores_shell_errors(
        self, mock_shell: mock.MagicMock
    ) -> None:
        for err in (
            subprocess.TimeoutExpired('adb', 15),
            subprocess.CalledProcessError(1, 'adb'),
            OSError('device disconnected'),
        ):
            mock_shell.reset_mock()
            mock_shell.side_effect = err
            with self.subTest(err=type(err).__name__):
                with self.assertLogs(level='WARNING') as logs:
                    provision_starview_device.force_stop_packages(
                        '/usr/bin/adb', 'usb-123'
                    )
                self.assertIn(
                    'Failed to clean up packages on usb-123',
                    '\n'.join(logs.output),
                )

    def _setup_bundle(
        self, src_root: str, bid: str = '12345', write_build_info: bool = True
    ) -> str:
        starview_dir = os.path.join(src_root, 'starview')
        os.makedirs(starview_dir)
        bundle_path = os.path.join(starview_dir, 'fuchsia_product_bundle.zip')
        with open(bundle_path, 'w', encoding='utf-8') as f:
            f.write('bundle')
        if write_build_info:
            with open(
                os.path.join(starview_dir, 'BUILD_INFO'), 'w', encoding='utf-8'
            ) as f:
                json.dump({'bid': bid}, f)
        return bundle_path

    def _setup_ffx(self, src_root: str) -> str:
        ffx_path = os.path.join(
            src_root,
            'third_party',
            'fuchsia-sdk',
            'sdk',
            'tools',
            'x64',
            'ffx',
        )
        os.makedirs(os.path.dirname(ffx_path))
        with open(ffx_path, 'w', encoding='utf-8') as f:
            f.write('ffx')
        return ffx_path

    @mock.patch('subprocess.run')
    @mock.patch('provision_starview.run_adb')
    @mock.patch('provision_starview.run_shell')
    def test_flash_device_requires_ffx_binary(
        self,
        mock_shell: mock.MagicMock,
        mock_adb: mock.MagicMock,
        mock_run: mock.MagicMock,
    ) -> None:
        with tempfile.TemporaryDirectory() as src_root:
            with mock.patch('provision_starview.DIR_SRC_ROOT', src_root):
                with self.assertRaisesRegex(
                    AssertionError, 'Missing ffx binary'
                ):
                    provision_starview_device.flash_device_if_needed(
                        '/usr/bin/adb', 'usb-123'
                    )
        mock_shell.assert_not_called()
        mock_adb.assert_not_called()
        mock_run.assert_not_called()

    @mock.patch('subprocess.run')
    @mock.patch('provision_starview.run_adb')
    @mock.patch('provision_starview.run_shell')
    def test_flash_device_skips_without_bundle(
        self,
        mock_shell: mock.MagicMock,
        mock_adb: mock.MagicMock,
        mock_run: mock.MagicMock,
    ) -> None:
        with tempfile.TemporaryDirectory() as src_root:
            self._setup_ffx(src_root)
            with mock.patch('provision_starview.DIR_SRC_ROOT', src_root):
                provision_starview_device.flash_device_if_needed(
                    '/usr/bin/adb', 'usb-123'
                )
        mock_shell.assert_not_called()
        mock_adb.assert_not_called()
        mock_run.assert_not_called()

    def test_flash_device_requires_build_info_when_bundle_exists(self) -> None:
        with tempfile.TemporaryDirectory() as src_root:
            self._setup_ffx(src_root)
            self._setup_bundle(src_root, write_build_info=False)
            with mock.patch('provision_starview.DIR_SRC_ROOT', src_root):
                with self.assertRaisesRegex(
                    AssertionError, 'Missing BUILD_INFO'
                ):
                    provision_starview_device.flash_device_if_needed(
                        '/usr/bin/adb', 'usb-123'
                    )

    @mock.patch('subprocess.run')
    @mock.patch('provision_starview.run_adb')
    @mock.patch('provision_starview.run_shell', return_value='998877\n')
    def test_flash_device_skips_matching_build_id(
        self,
        mock_shell: mock.MagicMock,
        mock_adb: mock.MagicMock,
        mock_run: mock.MagicMock,
    ) -> None:
        with tempfile.TemporaryDirectory() as src_root:
            self._setup_ffx(src_root)
            self._setup_bundle(src_root, bid='998877')
            with mock.patch('provision_starview.DIR_SRC_ROOT', src_root):
                provision_starview_device.flash_device_if_needed(
                    '/usr/bin/adb', 'usb-123'
                )
        mock_shell.assert_called_once_with(
            '/usr/bin/adb',
            'usb-123',
            ['getprop', 'ro.build.version.incremental'],
            timeout=30,
        )
        mock_adb.assert_not_called()
        mock_run.assert_not_called()

    @mock.patch('provision_starview.run_adb')
    @mock.patch('provision_starview.run_shell', return_value='11111\n')
    def test_flash_device_flashes_when_build_id_differs(
        self,
        _mock_shell: mock.MagicMock,
        mock_adb: mock.MagicMock,
    ) -> None:
        with tempfile.TemporaryDirectory() as src_root:
            bundle_path = self._setup_bundle(src_root, bid='22222')
            ffx_path = self._setup_ffx(src_root)

            run_records = []

            def fake_run(cmd, **kwargs):
                self.assertTrue(os.path.isdir(cmd[2]))
                run_records.append((cmd, kwargs))
                return subprocess.CompletedProcess(cmd, 0)

            with mock.patch('provision_starview.DIR_SRC_ROOT', src_root):
                with mock.patch('subprocess.run', side_effect=fake_run):
                    provision_starview_device.flash_device_if_needed(
                        '/usr/bin/adb', 'usb-123'
                    )

            mock_adb.assert_called_once_with(
                '/usr/bin/adb',
                ['reboot', 'bootloader'],
                serial='usb-123',
                timeout=30,
            )
            self.assertEqual(len(run_records), 2)
            isolate_dir = run_records[0][0][2]
            self.assertFalse(os.path.exists(isolate_dir))

            expected_base = [
                ffx_path,
                '--isolate-dir',
                isolate_dir,
                '-c',
                'daemon.autostart=false',
                '-c',
                'ffx.fastboot.inline_target=true',
                '--target',
                'serial:usb-123',
            ]
            wait_cmd, wait_kwargs = run_records[0]
            self.assertEqual(
                wait_cmd,
                expected_base + ['target', 'wait', '--state', 'fastboot'],
            )
            self.assertTrue(wait_kwargs['check'])
            self.assertEqual(wait_kwargs['timeout'], 150)

            flash_cmd, flash_kwargs = run_records[1]
            self.assertEqual(
                flash_cmd,
                expected_base
                + [
                    'target',
                    'flash',
                    '--skip-authorized-keys',
                    '-b',
                    bundle_path,
                ],
            )
            self.assertTrue(flash_kwargs['check'])
            self.assertEqual(flash_kwargs['timeout'], 900)
            self.assertNotIn('env', flash_kwargs)
            self.assertNotIn('capture_output', flash_kwargs)
            self.assertNotIn('stdout', flash_kwargs)
            self.assertNotIn('stderr', flash_kwargs)

    @mock.patch(
        'subprocess.run', side_effect=subprocess.CalledProcessError(1, 'ffx')
    )
    @mock.patch('provision_starview.run_adb')
    @mock.patch('provision_starview.run_shell', return_value='11111')
    def test_flash_device_fastboot_wait_failure(
        self,
        _mock_shell: mock.MagicMock,
        _mock_adb: mock.MagicMock,
        mock_run: mock.MagicMock,
    ) -> None:
        with tempfile.TemporaryDirectory() as src_root:
            self._setup_bundle(src_root, bid='22222')
            ffx_path = self._setup_ffx(src_root)
            with mock.patch('provision_starview.DIR_SRC_ROOT', src_root):
                with self.assertRaises(subprocess.CalledProcessError):
                    provision_starview_device.flash_device_if_needed(
                        '/usr/bin/adb', 'usb-123'
                    )
            self.assertEqual(mock_run.call_args.args[0][0], ffx_path)

    @mock.patch('time.monotonic', side_effect=[0.0, 0.0, 0.1, 10.0])
    @mock.patch('subprocess.run')
    @mock.patch(
        'provision_starview.run_adb',
        side_effect=subprocess.CalledProcessError(1, 'adb'),
    )
    @mock.patch(
        'provision_starview.run_shell',
        side_effect=subprocess.CalledProcessError(1, 'adb'),
    )
    def test_flash_device_serial_socket_fallback_on_adb_failure(
        self, _shell, _adb, mock_run, _monotonic
    ) -> None:
        with tempfile.TemporaryDirectory() as src_root:
            self._setup_bundle(src_root, bid='2')
            self._setup_ffx(src_root)
            sock_path = os.path.join(src_root, 'serial.sock')
            ready, received = threading.Event(), bytearray()
            server = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            server.bind(sock_path)
            server.listen(1)

            def serve() -> None:
                with server.accept()[0] as conn:
                    conn.sendall(b'boot\r\n')
                    ready.set()
                    while chunk := conn.recv(4096):
                        received.extend(chunk)

            thread = threading.Thread(target=serve, daemon=True)
            thread.start()
            try:
                with mock.patch(
                    'provision_starview.DIR_SRC_ROOT', src_root
                ), mock.patch.dict(
                    os.environ,
                    {
                        'DMC_PATH': 'dmc',
                        'FUCHSIA_NODENAME': 'n1',
                        'FUCHSIA_SERIAL_SOCKET': sock_path,
                    },
                    clear=True,
                ), mock.patch(
                    'time.sleep', side_effect=lambda _: ready.wait(5)
                ):
                    provision_starview_device.flash_device_if_needed('adb', 'u')
            finally:
                server.close()
                thread.join(timeout=5)
            cmds = [c.args[0] for c in mock_run.call_args_list]
            self.assertIn(b'\r\nf\r\n', bytes(received))
            self.assertEqual(
                cmds[0],
                'dmc set-power-state -nodename n1 -state cycle'.split(),
            )
            self.assertEqual(
                cmds[1][-4:], ['target', 'wait', '--state', 'fastboot']
            )
            self.assertEqual(cmds[2][-5:-3], ['target', 'flash'])

    @mock.patch('subprocess.run')
    @mock.patch('socket.socket')
    @mock.patch(
        'provision_starview.run_adb',
        side_effect=subprocess.CalledProcessError(1, 'adb'),
    )
    @mock.patch('provision_starview.run_shell', return_value='1')
    def test_flash_device_adb_reboot_failure_requires_all_fallback_env(
        self, _shell, _adb, mock_sock, mock_run
    ) -> None:
        env = {
            'DMC_PATH': 'dmc',
            'FUCHSIA_NODENAME': 'n1',
            'FUCHSIA_SERIAL_SOCKET': '/tmp/s.sock',
        }
        with tempfile.TemporaryDirectory() as src_root:
            self._setup_bundle(src_root, bid='2')
            self._setup_ffx(src_root)
            with mock.patch('provision_starview.DIR_SRC_ROOT', src_root):
                for missing in env:
                    with self.subTest(missing=missing), mock.patch.dict(
                        os.environ,
                        {k: v for k, v in env.items() if k != missing},
                        clear=True,
                    ):
                        with self.assertRaises(subprocess.CalledProcessError):
                            provision_starview_device.flash_device_if_needed(
                                'adb', 'u'
                            )
            mock_run.assert_not_called()
            mock_sock.assert_not_called()

    @mock.patch('subprocess.run')
    @mock.patch('socket.socket')
    @mock.patch('provision_starview.run_adb')
    @mock.patch(
        'provision_starview.run_shell',
        side_effect=subprocess.TimeoutExpired('adb', 30),
    )
    def test_flash_device_getprop_failure_adb_reboot_succeeds(
        self, _mock_shell, mock_adb, mock_socket, mock_run
    ) -> None:
        with tempfile.TemporaryDirectory() as src_root:
            self._setup_bundle(src_root, bid='2')
            self._setup_ffx(src_root)
            with mock.patch('provision_starview.DIR_SRC_ROOT', src_root):
                provision_starview_device.flash_device_if_needed('adb', 'u')
            cmds = [c.args[0] for c in mock_run.call_args_list]
            mock_adb.assert_called_once()
            mock_socket.assert_not_called()
            self.assertEqual(
                cmds[0][-4:], ['target', 'wait', '--state', 'fastboot']
            )
            self.assertEqual(cmds[1][-5:-3], ['target', 'flash'])

    @mock.patch('provision_starview_device.force_stop_packages')
    @mock.patch('provision_starview.run_shell')
    @mock.patch('provision_starview.provision_device')
    @mock.patch('provision_starview_device.flash_device_if_needed')
    def test_provision_physical_device(
        self,
        mock_flash: mock.MagicMock,
        mock_provision: mock.MagicMock,
        mock_shell: mock.MagicMock,
        mock_force_stop: mock.MagicMock,
    ) -> None:
        manager = mock.MagicMock()
        manager.attach_mock(mock_flash, 'flash_device_if_needed')
        manager.attach_mock(mock_provision, 'provision_device')

        provision_starview_device.provision_physical_device(
            'usb-123', adb_path='/usr/bin/adb'
        )

        self.assertEqual(
            manager.mock_calls,
            [
                mock.call.flash_device_if_needed('/usr/bin/adb', 'usb-123'),
                mock.call.provision_device('usb-123', adb_path='/usr/bin/adb'),
            ],
        )
        mock_shell.assert_called_once_with(
            '/usr/bin/adb',
            'usb-123',
            'settings put system screen_brightness_mode 0; '
            'settings put system screen_brightness 1',
            check=False,
        )
        mock_force_stop.assert_called_once_with('/usr/bin/adb', 'usb-123')


if __name__ == '__main__':
    unittest.main()
