#!/usr/bin/env vpython3
# Copyright 2024 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import contextlib
import logging
import os
import subprocess
import sys

_SRC_ROOT = os.path.abspath(
  os.path.join(os.path.dirname(__file__), '..', '..', '..')
)

sys.path.append(os.path.join(_SRC_ROOT, 'third_party', 'catapult', 'devil'))
from devil import base_error
from devil.android import device_utils
from devil.android.sdk import adb_wrapper
from devil.utils import logging_common

sys.path.append(os.path.join(_SRC_ROOT, 'build', 'android'))
import devil_chromium


@contextlib.contextmanager
def _LogDevicesOnFailure(msg):
  try:
    yield
  except base_error.BaseError:
    logging.exception(msg)
    logging.error('Devices visible to adb:')
    for entry in adb_wrapper.AdbWrapper.Devices(
      desired_state=None, long_list=True
    ):
      logging.error('  %s: %s', entry[0].GetDeviceSerial(), ' '.join(entry[1:]))
    raise


def _IsMteEnabled(device):
  lines = device.RunShellCommand(['cat', '/proc/cpuinfo'], check_return=True)
  for line in lines:
    if line.startswith('Features'):
      _, _, features = line.partition(':')
      if 'mte' in features.split():
        return True
  return False


_BOOTCTL_PROP = 'arm64.memtag.bootctl'


def _GetBootctlFlags(device):
  raw = device.GetProp(_BOOTCTL_PROP)
  return [
    flag
    for flag in (part.strip() for part in raw.split(','))
    if flag and flag != 'none'
  ]


def _SetBootctlMte(device, enable):
  flags = _GetBootctlFlags(device)
  if enable:
    if (
      'memtag' in flags
      and 'memtag-once' not in flags
      and 'memtag-off' not in flags
    ):
      return
    # Clear 'forced' when modifying the userspace mode so mtectrl does not
    # reset the mode to 'none' under a 'default' bootloader_override.
    new_flags = [
      f for f in flags if f not in ('memtag-once', 'memtag-off', 'forced')
    ]
    if 'memtag' not in new_flags:
      new_flags.append('memtag')
  else:
    new_flags = [
      f for f in flags if f not in ('memtag', 'memtag-once', 'forced')
    ]

  if new_flags == flags:
    return

  value = ','.join(new_flags) if new_flags else 'none'
  output = device.SetProp(_BOOTCTL_PROP, value)
  logging.debug('Received the following output from adb: %s', output)


@contextlib.contextmanager
def Mte(args):
  device = None
  try:
    with _LogDevicesOnFailure('Failed to set up the device.'):
      device = device_utils.DeviceUtils.HealthyDevices(device_arg=args.device)[
        0
      ]
      bootctl_supported = device.GetProp('ro.arm64.memtag.bootctl_supported')
      if bootctl_supported != '1':
        raise Exception('MTE is not supported on this device')
      _SetBootctlMte(device, enable=True)
      if _IsMteEnabled(device):
        logging.info('MTE is already enabled; skipping setup reboot.')
      else:
        device.Reboot()
        if not _IsMteEnabled(device):
          raise Exception('MTE is still not enabled after reboot')
      yield
  finally:
    if args.disable_on_exit and device is not None:
      with _LogDevicesOnFailure('Failed to tear down the device.'):
        _SetBootctlMte(device, enable=False)
        device.Reboot()


def main(raw_args):
  parser = argparse.ArgumentParser()
  logging_common.AddLoggingArguments(parser)
  parser.add_argument(
    '--adb', type=os.path.realpath, required=True, help='Path to adb binary.'
  )
  parser.add_argument('--device', help='Device serial.')
  parser.add_argument(
    '--disable-on-exit',
    action='store_true',
    help='Disable MTE and reboot the device after the command completes.',
  )
  parser.add_argument(
    'command', nargs='*', help='Command to run with MTE enabled.'
  )
  args = parser.parse_args()

  logging_common.InitializeLogging(args)
  devil_chromium.Initialize(adb_path=args.adb)

  with Mte(args):
    if args.command:
      return subprocess.call(args.command)

  return 0


if __name__ == '__main__':
  sys.exit(main(sys.argv[1:]))
