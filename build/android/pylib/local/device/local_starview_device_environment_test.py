#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

# pylint: disable=protected-access

import os
import subprocess
import sys
import unittest
from unittest import mock

sys.path.append(
    os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
)

# pylib must be imported first to add devil to sys.path.
from pylib.local.device import local_device_environment as lde
from pylib.local.device import local_starview_device_environment as starview_env
from devil.android import device_errors


class LocalStarviewDeviceEnvironmentTest(unittest.TestCase):
    def setUp(self):
        super().setUp()
        self.helper = mock.Mock()
        self.helper.resolve_devices.return_value = ['usb-1']

        def fake_super_init(env_self, *_args):
            env_self._denylist = mock.Mock()
            env_self._device_serials = None
            env_self._received_sigterm = False

        for patcher in (
            mock.patch.object(
                starview_env, '_LoadProvisionHelper', return_value=self.helper
            ),
            mock.patch.object(
                lde.LocalDeviceEnvironment,
                '__init__',
                autospec=True,
                side_effect=fake_super_init,
            ),
            mock.patch.object(
                starview_env.adb_wrapper.AdbWrapper,
                'GetAdbPath',
                return_value='/mock/adb',
            ),
        ):
            patcher.start()
            self.addCleanup(patcher.stop)

    @mock.patch.object(lde.LocalDeviceEnvironment, 'TearDown')
    @mock.patch.object(lde.LocalDeviceEnvironment, '_InitDevices')
    def test_init_and_teardown(self, mock_init, mock_teardown):
        env = starview_env.LocalStarviewDeviceEnvironment(None, None, None)
        self.assertIsNone(env._denylist)
        env._InitDevices()
        self.helper.resolve_devices.assert_called_once_with(
            '/mock/adb', devices=None
        )
        self.assertEqual(env._device_serials, ['usb-1'])
        self.assertEqual(env._device_serial, 'usb-1')
        self.helper.provision_physical_device.assert_called_once_with(
            'usb-1', adb_path='/mock/adb'
        )
        mock_init.assert_called_once_with()

        env.TearDown()
        mock_teardown.assert_called_once_with()
        mock_teardown.side_effect = RuntimeError('boom')
        with self.assertRaisesRegex(RuntimeError, 'boom'):
            env.TearDown()
        self.assertEqual(
            self.helper.force_stop_packages.call_args_list,
            [mock.call('/mock/adb', 'usb-1')] * 2,
        )

        mock_teardown.side_effect = None
        env._received_sigterm = True
        env.TearDown()
        self.assertEqual(self.helper.force_stop_packages.call_count, 2)

    @mock.patch.object(lde.LocalDeviceEnvironment, 'TearDown')
    @mock.patch.object(lde.LocalDeviceEnvironment, '_InitDevices')
    def test_init_devices_failures(self, mock_init, _mock_teardown):
        for exc_cls, resolves, provisions in (
            (device_errors.NoDevicesError, ([], RuntimeError('none')), ()),
            (
                device_errors.DeviceUnreachableError,
                (
                    ['usb-1', 'usb-2'],
                    subprocess.SubprocessError('adb'),
                    OSError('adb'),
                ),
                (
                    subprocess.CalledProcessError(1, 'adb'),
                    TimeoutError('timed out'),
                    OSError('usb'),
                ),
            ),
        ):
            for resolve, provision in [(r, None) for r in resolves] + [
                (['usb-1'], p) for p in provisions
            ]:
                self.helper.reset_mock()
                self.helper.resolve_devices.side_effect = (
                    resolve if isinstance(resolve, BaseException) else None
                )
                self.helper.resolve_devices.return_value = resolve
                self.helper.provision_physical_device.side_effect = provision
                with self.subTest(resolve=resolve, provision=provision):
                    env = starview_env.LocalStarviewDeviceEnvironment(
                        None, None, None
                    )
                    with self.assertRaises(exc_cls) as ctx:
                        env._InitDevices()
                    self.assertTrue(ctx.exception.is_infra_error)
                    self.assertIsNone(env._device_serial)
                    mock_init.assert_not_called()
                    if provision is None:
                        self.helper.provision_physical_device.assert_not_called()
                    env.TearDown()
                    self.helper.force_stop_packages.assert_not_called()


if __name__ == '__main__':
    unittest.main()
