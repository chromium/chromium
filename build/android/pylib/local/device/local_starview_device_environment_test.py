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
from pylib.local.device import local_device_environment
from pylib.local.device import local_starview_device_environment


class LocalStarviewDeviceEnvironmentTest(unittest.TestCase):
    def setUp(self):
        super().setUp()
        self.helper = mock.Mock()
        self.helper.resolve_devices.return_value = ['usb-1']

        def fake_super_init(env_self, *_args):
            env_self._denylist = mock.Mock()
            env_self._device_serials = None
            env_self._received_sigterm = False

        patchers = [
            mock.patch.object(
                local_starview_device_environment,
                '_LoadProvisionHelper',
                return_value=self.helper,
            ),
            mock.patch.object(
                local_device_environment.LocalDeviceEnvironment,
                '__init__',
                autospec=True,
                side_effect=fake_super_init,
            ),
            mock.patch.object(
                local_starview_device_environment.adb_wrapper.AdbWrapper,
                'GetAdbPath',
                return_value='/mock/adb',
            ),
        ]
        for p in patchers:
            p.start()
            self.addCleanup(p.stop)

    def _create_env(self):
        return local_starview_device_environment.LocalStarviewDeviceEnvironment(
            mock.Mock(), mock.Mock(), mock.Mock()
        )

    def test_is_supported(self):
        with (
            mock.patch.dict(os.environ, {'ISOLATED_OUTDIR': '/tmp/out'}),
            mock.patch('os.path.exists', return_value=True),
        ):
            self.assertTrue(local_starview_device_environment.IsSupported())

        for env_vars, existing_name in (
            ({}, None),
            ({'ISOLATED_OUTDIR': ''}, None),
            ({'ISOLATED_OUTDIR': '/tmp/out'}, 'provision_starview_device.py'),
            ({'ISOLATED_OUTDIR': '/tmp/out'}, 'starview'),
        ):

            def exists_fn(p, missing=existing_name):
                return os.path.basename(p) != missing

            with (
                self.subTest(env_vars=env_vars, missing=existing_name),
                mock.patch.dict(os.environ, env_vars, clear=True),
                mock.patch('os.path.exists', side_effect=exists_fn),
            ):
                self.assertFalse(
                    local_starview_device_environment.IsSupported()
                )

    @mock.patch.object(
        local_device_environment.LocalDeviceEnvironment, '_InitDevices'
    )
    def test_init_devices_single_device(self, mock_super_init):
        env = self._create_env()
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
        mock_super_init.assert_called_once_with()

    @mock.patch.object(
        local_device_environment.LocalDeviceEnvironment, '_InitDevices'
    )
    def test_init_devices_invalid_or_provision_failure(self, mock_super_init):
        for serials in ([], ['usb-1', 'usb-2']):
            self.helper.reset_mock()
            self.helper.resolve_devices.return_value = serials
            with self.subTest(serials=serials):
                env = self._create_env()
                with self.assertRaisesRegex(
                    RuntimeError, 'Expected a single Starview device'
                ):
                    env._InitDevices()
                self.assertIsNone(env._device_serial)
                self.helper.provision_physical_device.assert_not_called()
                mock_super_init.assert_not_called()

        self.helper.reset_mock()
        self.helper.resolve_devices.return_value = ['usb-1']
        self.helper.provision_physical_device.side_effect = (
            subprocess.CalledProcessError(1, 'adb')
        )
        env = self._create_env()
        with self.assertRaises(subprocess.CalledProcessError):
            env._InitDevices()
        self.assertIsNone(env._device_serial)
        mock_super_init.assert_not_called()

    @mock.patch.object(
        local_device_environment.LocalDeviceEnvironment, 'TearDown'
    )
    @mock.patch.object(
        local_device_environment.LocalDeviceEnvironment, '_InitDevices'
    )
    def test_teardown(self, _mock_super_init, mock_super_teardown):
        env = self._create_env()
        env._InitDevices()
        env.TearDown()
        mock_super_teardown.assert_called_once_with()
        self.helper.force_stop_packages.assert_called_once_with(
            '/mock/adb', 'usb-1'
        )

        self.helper.force_stop_packages.reset_mock()
        mock_super_teardown.side_effect = RuntimeError('boom')
        with self.assertRaisesRegex(RuntimeError, 'boom'):
            env.TearDown()
        self.helper.force_stop_packages.assert_called_once_with(
            '/mock/adb', 'usb-1'
        )

        self.helper.force_stop_packages.reset_mock()
        mock_super_teardown.side_effect = None
        env._received_sigterm = True
        env.TearDown()
        self.helper.force_stop_packages.assert_not_called()

        self._create_env().TearDown()
        self.helper.force_stop_packages.assert_not_called()


if __name__ == '__main__':
    unittest.main()
