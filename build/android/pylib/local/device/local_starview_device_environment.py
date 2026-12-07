# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""LocalDeviceEnvironment subclass for Starview devices."""

import os
import subprocess
import sys

from devil.android import device_errors
from devil.android.sdk import adb_wrapper
from pylib import constants
from pylib.local.device import local_device_environment

_PROVISION_HELPER_DIR = os.path.join(
    constants.DIR_SOURCE_ROOT, 'build', 'fuchsia', 'starview'
)


def IsSupported():
    return (
        bool(os.environ.get('ISOLATED_OUTDIR'))
        and os.path.exists(
            os.path.join(_PROVISION_HELPER_DIR, 'provision_starview_device.py')
        )
        and os.path.exists(os.path.join(constants.DIR_SOURCE_ROOT, 'starview'))
    )


def _LoadProvisionHelper():
    assert IsSupported()
    if _PROVISION_HELPER_DIR not in sys.path:
        sys.path.append(_PROVISION_HELPER_DIR)
    # pylint: disable=import-error,import-outside-toplevel
    import provision_starview_device

    return provision_starview_device


class LocalStarviewDeviceEnvironment(
    local_device_environment.LocalDeviceEnvironment
):
    """LocalDeviceEnvironment subclass for Starview devices."""

    def __init__(self, args, output_manager, error_func):
        self._provision_helper = _LoadProvisionHelper()
        self._device_serial = None
        super().__init__(args, output_manager, error_func)
        # Starview hosts attach a single dedicated device; avoid persisting
        # denylist entries across runs.
        self._denylist = None

    # override
    def _InitDevices(self):
        # Resolve and provision the single dedicated device before delegating.
        adb_path = adb_wrapper.AdbWrapper.GetAdbPath()
        try:
            serials = self._provision_helper.resolve_devices(
                adb_path, devices=self._device_serials
            )
        except RuntimeError as e:
            raise device_errors.NoDevicesError(str(e)) from e
        except (subprocess.SubprocessError, OSError) as e:
            raise device_errors.DeviceUnreachableError(
                f'Failed to resolve Starview device: {e}',
                is_infra_error=True,
            ) from e
        if not serials:
            raise device_errors.NoDevicesError()
        if len(serials) != 1:
            raise device_errors.DeviceUnreachableError(
                f'Expected a single Starview device, found: {serials}',
                is_infra_error=True,
            )
        self._device_serials = [serials[0]]
        try:
            self._provision_helper.provision_physical_device(
                serials[0], adb_path=adb_path
            )
        except (subprocess.SubprocessError, OSError) as e:
            raise device_errors.DeviceUnreachableError(
                f'Failed to provision Starview device {serials[0]}: {e}',
                is_infra_error=True,
            ) from e
        self._device_serial = serials[0]

        super()._InitDevices()

    # override
    def TearDown(self):
        try:
            super().TearDown()
        finally:
            if not self._received_sigterm and self._device_serial:
                self._provision_helper.force_stop_packages(
                    adb_wrapper.AdbWrapper.GetAdbPath(),
                    self._device_serial,
                )
