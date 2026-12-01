#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for generate_pinlist.py."""

import pathlib
import random
import struct
import tempfile
import unittest
from unittest import mock

import generate_pinlist

_PAGE = 4096
_MIB = 1024 * 1024


def _Pinlist(*ranges):
  return b''.join(struct.pack('>ii', *r) for r in ranges)


def _ExpandPages(ranges, page_size=_PAGE):
  pages = []
  for offset, length in ranges:
    start = (offset // page_size) * page_size
    end = ((offset + length + page_size - 1) // page_size) * page_size
    pages.extend(range(start, end, page_size))
  return pages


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


class MergePinlistsTest(unittest.TestCase):
  def testPriorityOrderAndDeduplication(self):
    startup = [(2 * _PAGE, _PAGE), (10 * _PAGE, 2 * _PAGE)]
    load = [(_PAGE, 3 * _PAGE), (10 * _PAGE, 2 * _PAGE), (12 * _PAGE, _PAGE)]
    self.assertEqual(
      generate_pinlist._MergePinlists([startup, load], page_size=_PAGE),
      [
        (2 * _PAGE, _PAGE),
        (10 * _PAGE, 2 * _PAGE),
        (_PAGE, _PAGE),
        (3 * _PAGE, _PAGE),
        (12 * _PAGE, _PAGE),
      ],
    )

  def testCoalescesWithinWorkload(self):
    startup = [(2 * _PAGE, _PAGE), (_PAGE, _PAGE), (2 * _PAGE, 2 * _PAGE)]
    self.assertEqual(
      generate_pinlist._MergePinlists([startup], page_size=_PAGE),
      [(_PAGE, 3 * _PAGE)],
    )

  def testPageAlignmentAndDeduplication(self):
    startup = [(_PAGE, 1000)]
    load = [(_PAGE, _PAGE), (_PAGE + 2000, 1500), (2 * _PAGE + 100, 500)]
    self.assertEqual(
      generate_pinlist._MergePinlists([startup, load], page_size=_PAGE),
      [(_PAGE, _PAGE), (2 * _PAGE, _PAGE)],
    )

    page_16k = 16384
    self.assertEqual(
      generate_pinlist._MergePinlists(
        [[(page_16k, 4096)], [(page_16k + 4096, 4096), (2 * page_16k, 4096)]],
        page_size=page_16k,
      ),
      [(page_16k, page_16k), (2 * page_16k, page_16k)],
    )

  def testMoreThanTwentyMiBPreservesStartupFirst(self):
    startup = [(0, 15 * _MIB)]
    load = [(3 * _MIB, 12 * _MIB), (20 * _MIB, 10 * _MIB)]
    merged = generate_pinlist._MergePinlists([startup, load], page_size=_PAGE)
    self.assertEqual(merged, [(0, 15 * _MIB), (20 * _MIB, 10 * _MIB)])
    self.assertEqual(sum(length for _, length in merged), 25 * _MIB)

  def testRandomizedInvariants(self):
    rng = random.Random(0)
    for _ in range(50):
      pinlists = []
      for _ in range(3):
        count = rng.randint(0, 15)
        ranges = [
          (rng.randint(0, 40 * _PAGE), rng.randint(1, 6 * _PAGE))
          for _ in range(count)
        ]
        pinlists.append(ranges)

      merged = generate_pinlist._MergePinlists(pinlists, page_size=_PAGE)
      for offset, length in merged:
        self.assertEqual(offset % _PAGE, 0)
        self.assertEqual(length % _PAGE, 0)
        self.assertGreater(length, 0)

      merged_pages = _ExpandPages(merged, _PAGE)
      self.assertEqual(len(merged_pages), len(set(merged_pages)))

      expected_union = set()
      for pl in pinlists:
        expected_union.update(_ExpandPages(pl, _PAGE))
      self.assertEqual(set(merged_pages), expected_union)

      # Every page's position must be non-decreasing by the first workload that
      # touched it.
      first_workload = {}
      for idx, pl in enumerate(pinlists):
        for page in _ExpandPages(pl, _PAGE):
          first_workload.setdefault(page, idx)
      priorities = [first_workload[page] for page in merged_pages]
      self.assertEqual(priorities, sorted(priorities))


class GeneratePinlistTest(unittest.TestCase):
  def testRunsBothWorkloadsAndWritesMergedPinlist(self):
    device = mock.MagicMock()
    startup_bytes = _Pinlist((10 * _MIB, 4 * _MIB))
    load_bytes = _Pinlist((10 * _MIB, 6 * _MIB), (2 * _MIB, 2 * _MIB))

    device.RunShellCommand.side_effect = lambda cmd, **_: (
      '4096' if cmd == ['getconf', 'PAGESIZE'] else []
    )
    device.ReadFile.side_effect = [startup_bytes, load_bytes]

    with (
      tempfile.TemporaryDirectory() as tmpdir,
      mock.patch.object(generate_pinlist, '_SRC_PATH', pathlib.Path(tmpdir)),
      mock.patch.object(generate_pinlist, '_EnsureLowInitialResidency') as low,
      mock.patch.object(generate_pinlist, '_ClearPageCache') as clear,
      mock.patch.object(generate_pinlist.time, 'sleep'),
    ):
      out_dir = pathlib.Path(tmpdir) / 'out'
      generate_pinlist._GeneratePinlist(device, '/data/app/base.apk', out_dir)

      self.assertEqual(low.call_count, 1)
      self.assertEqual(clear.call_count, 2)
      am_calls = [
        call.args[0]
        for call in device.RunShellCommand.call_args_list
        if isinstance(call.args[0], list) and call.args[0][0] == 'am'
      ]
      self.assertEqual([cmd[-1] for cmd in am_calls], ['6', '3'])
      self.assertEqual(
        device.ForceStop.call_args_list,
        [
          mock.call('org.chromium.webview_shell'),
          mock.call('org.chromium.webview_shell'),
        ],
      )
      self.assertEqual(device.RemovePath.call_count, 4)

      expected = _Pinlist(
        (10 * _MIB, 4 * _MIB),
        (2 * _MIB, 2 * _MIB),
        (14 * _MIB, 2 * _MIB),
      )
      self.assertEqual((out_dir / 'pinlist.meta').read_bytes(), expected)
      self.assertEqual(
        (
          pathlib.Path(tmpdir) / 'android_webview/pinlist/pinlist.meta'
        ).read_bytes(),
        expected,
      )

  def testCleansUpWhenCaptureIsEmpty(self):
    device = mock.MagicMock()
    device.RunShellCommand.side_effect = lambda cmd, **_: (
      '4096' if cmd == ['getconf', 'PAGESIZE'] else []
    )
    device.ReadFile.return_value = b''

    with (
      tempfile.TemporaryDirectory() as tmpdir,
      mock.patch.object(generate_pinlist, '_SRC_PATH', pathlib.Path(tmpdir)),
      mock.patch.object(generate_pinlist, '_EnsureLowInitialResidency'),
      mock.patch.object(generate_pinlist, '_ClearPageCache'),
      mock.patch.object(generate_pinlist.time, 'sleep'),
    ):
      out_dir = pathlib.Path(tmpdir) / 'out'
      with self.assertRaisesRegex(RuntimeError, 'empty pinlist for startup'):
        generate_pinlist._GeneratePinlist(device, '/data/app/base.apk', out_dir)

      self.assertEqual(
        device.RemovePath.call_args_list,
        [
          mock.call('/data/local/tmp/pinlist.meta', force=True, as_root=True),
          mock.call('/data/local/tmp/pinlist.meta', force=True, as_root=True),
        ],
      )
      device.ForceStop.assert_called_once_with('org.chromium.webview_shell')
      self.assertFalse((out_dir / 'pinlist.meta').exists())

  def testDoesNotWritePinlistOnValidationFailure(self):
    device = mock.MagicMock()
    device.RunShellCommand.side_effect = lambda cmd, **_: (
      '4096' if cmd == ['getconf', 'PAGESIZE'] else []
    )
    device.ReadFile.side_effect = [
      _Pinlist((0, _PAGE)),
      _Pinlist((_PAGE, _PAGE)),
    ]

    with (
      tempfile.TemporaryDirectory() as tmpdir,
      mock.patch.object(generate_pinlist, '_SRC_PATH', pathlib.Path(tmpdir)),
      mock.patch.object(generate_pinlist, '_EnsureLowInitialResidency'),
      mock.patch.object(generate_pinlist, '_ClearPageCache'),
      mock.patch.object(generate_pinlist.time, 'sleep'),
    ):
      out_dir = pathlib.Path(tmpdir) / 'out'
      with self.assertRaisesRegex(RuntimeError, 'fewer than the minimum'):
        generate_pinlist._GeneratePinlist(device, '/data/app/base.apk', out_dir)

      self.assertEqual(device.RemovePath.call_count, 4)
      self.assertEqual(device.ForceStop.call_count, 2)
      self.assertFalse((out_dir / 'pinlist.meta').exists())


if __name__ == '__main__':
  unittest.main()
