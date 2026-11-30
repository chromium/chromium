#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for generate_pinlist.py"""

import pathlib
import struct
import tempfile
import unittest
from unittest import mock

import generate_pinlist

_MIB = 1024 * 1024


def _Pinlist(*ranges):
  return b''.join(struct.pack('>ii', *r) for r in ranges)


class ValidatePinlistTest(unittest.TestCase):
  def testValid(self):
    generate_pinlist._ValidatePinlist(_Pinlist((0, 5 * _MIB)))

  def testAboveDefaultQuota(self):
    generate_pinlist._ValidatePinlist(
      _Pinlist((0, 16 * _MIB), (16 * _MIB, 8 * _MIB))
    )

  def testEmpty(self):
    with self.assertRaisesRegex(RuntimeError, 'pinlist.meta is empty'):
      generate_pinlist._ValidatePinlist(b'')

  def testMisaligned(self):
    with self.assertRaisesRegex(
      RuntimeError, r'size \(12 bytes\) is not a multiple of 8 bytes'
    ):
      generate_pinlist._ValidatePinlist(b'\x00' * 12)

  def testInvalidRange(self):
    with self.assertRaisesRegex(
      RuntimeError, r'ranges: \[\(-4096, 4096\), \(8192, 0\)\]'
    ):
      generate_pinlist._ValidatePinlist(_Pinlist((-4096, 4096), (8192, 0)))

  def testUnderMinimum(self):
    with self.assertRaisesRegex(
      RuntimeError, 'pins 5242879 bytes, fewer than the minimum of 5242880'
    ):
      generate_pinlist._ValidatePinlist(_Pinlist((0, 5 * _MIB - 1)))


class GeneratePinlistCleanupTest(unittest.TestCase):
  def testCleansUpDeviceAndHostOnValidationFailure(self):
    device = mock.MagicMock()

    def pull(_device_path, host_path):
      pathlib.Path(host_path).write_bytes(_Pinlist((0, 4096)))

    device.adb.Pull.side_effect = pull

    with tempfile.TemporaryDirectory() as tmpdir:
      out_dir = pathlib.Path(tmpdir)
      with self.assertRaisesRegex(RuntimeError, 'fewer than the minimum'):
        generate_pinlist._GeneratePinlist(
          device, '/data/app/base.apk', [], out_dir
        )

      self.assertFalse((out_dir / 'pinlist.meta').exists())
      self.assertEqual(
        device.RemovePath.call_args_list,
        [
          mock.call('/data/local/tmp/pinconfig.txt', force=True, as_root=True),
          mock.call('/data/local/tmp/pinlist.meta', force=True, as_root=True),
        ],
      )


if __name__ == '__main__':
  unittest.main()
