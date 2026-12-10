#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import unittest
import unittest.mock

import orderfile_shared
import symbol_extractor
import test_utils


def _Sym(name, offset=0, size=16):
  return symbol_extractor.SymbolInfo(name, offset, size, '.text')


class OrderfileSharedTest(unittest.TestCase):
  def testAugmentArm64InsertsAtomicsV8BlobAndVirtualThunks(self):
    ordered = ['_ZN3foo3BarEv', '_ZN3foo3BazEv']
    symbol_infos = [
      _Sym('__aarch64_ldadd4_acq_rel', 0x10),
      _Sym('__aarch64_cas4_relax', 0x20),
      _Sym('v8_Default_embedded_blob_code_', 0x30, size=0),
      _Sym('_ZThn16_N3foo3BarEv', 0x40),
      _Sym('_ZTv0_n24_N3foo3BarEv', 0x50),
      _Sym('_ZTchn8_h8_N3foo3BarEv', 0x58),
      _Sym('_ZThn8_N3foo6UnusedEv', 0x60),
      _Sym('_ZN3foo3BarEv', 0x70),
      _Sym('_ZN3foo3BazEv', 0x80),
    ]

    result = orderfile_shared.AugmentArm64OrderfileSymbols(
      ordered, symbol_infos
    )

    self.assertEqual(
      result,
      [
        '__aarch64_cas4_relax',
        '__aarch64_ldadd4_acq_rel',
        'v8_Default_embedded_blob_code_',
        '_ZTchn8_h8_N3foo3BarEv',
        '_ZThn16_N3foo3BarEv',
        '_ZTv0_n24_N3foo3BarEv',
        '_ZN3foo3BarEv',
        '_ZN3foo3BazEv',
      ],
    )

  def testAugmentArm64DeduplicatesAlreadyOrderedSymbols(self):
    ordered = ['__aarch64_cas4_relax', '_ZThn16_N3foo3BarEv', '_ZN3foo3BarEv']
    symbol_infos = [
      _Sym('__aarch64_cas4_relax', 0x10),
      _Sym('__aarch64_swp4_acq', 0x20),
      _Sym('_ZThn16_N3foo3BarEv', 0x30),
      _Sym('_ZN3foo3BarEv', 0x40),
    ]

    result = orderfile_shared.AugmentArm64OrderfileSymbols(
      ordered, symbol_infos
    )

    self.assertEqual(
      result,
      [
        '__aarch64_swp4_acq',
        '__aarch64_cas4_relax',
        '_ZThn16_N3foo3BarEv',
        '_ZN3foo3BarEv',
      ],
    )

  def testAugmentArm64ResolvesD1EvThunksViaAliasAndD2EvFallback(self):
    ordered = [
      '_ZN3foo3BarD2Ev',
      '_ZN3foo3BazD2Ev',
      '_ZN3foo3QuxD2Ev.llvm.1234',
      '_ZN3foo5OtherEv',
    ]
    symbol_infos = [
      _Sym('_ZN3foo3BarD2Ev', 0x100, size=32),
      _Sym('_ZN3foo3BarD1Ev', 0x100, size=32),
      _Sym('_ZThn72_N3foo3BarD1Ev', 0x120),
      _Sym('_ZN3foo3BazD2Ev', 0x200, size=32),
      _Sym('_ZThn8_N3foo3BazD1Ev', 0x220),
      _Sym('_ZN3foo3QuxD2Ev.llvm.1234', 0x300, size=32),
      _Sym('_ZThn8_N3foo3QuxD1Ev.llvm.1234', 0x320),
      _Sym('_ZN3foo5OtherEv', 0x400, size=32),
      _Sym('_ZN3foo9ZeroSizedEv', 0x400, size=0),
      _Sym('_ZThn8_N3foo9ZeroSizedEv', 0x420),
    ]

    result = orderfile_shared.AugmentArm64OrderfileSymbols(
      ordered, symbol_infos
    )

    self.assertEqual(
      result,
      [
        '_ZThn72_N3foo3BarD1Ev',
        '_ZN3foo3BarD2Ev',
        '_ZThn8_N3foo3BazD1Ev',
        '_ZN3foo3BazD2Ev',
        '_ZThn8_N3foo3QuxD1Ev.llvm.1234',
        '_ZN3foo3QuxD2Ev.llvm.1234',
        '_ZN3foo5OtherEv',
      ],
    )

  def testProcessProfilesScopesAugmentationToArm64Chrome(self):
    symbol_infos = [
      _Sym('__aarch64_cas4_relax', 0x10, size=16),
      _Sym('v8_Default_embedded_blob_code_', 0x20, size=0),
      _Sym('_ZThn16_N3foo3BarEv', 0x30, size=16),
      _Sym('_ZN3foo3BarEv', 0x40, size=16),
    ]
    processor = test_utils.TestSymbolOffsetProcessor(symbol_infos)

    with (
      unittest.mock.patch('process_profiles.ProfileManager'),
      unittest.mock.patch(
        'process_profiles.SymbolOffsetProcessor', return_value=processor
      ),
      unittest.mock.patch(
        'cluster.ClusterOffsets', return_value=['_ZN3foo3BarEv']
      ),
    ):
      arm64_chrome, arm64_size = orderfile_shared.ProcessProfiles(
        ['p'], 'libchrome.so', arch='arm64', profile_webview=False
      )
      arm32_chrome, arm32_size = orderfile_shared.ProcessProfiles(
        ['p'], 'libchrome.so', arch='arm', profile_webview=False
      )
      arm64_webview, webview_size = orderfile_shared.ProcessProfiles(
        ['p'], 'libwebviewchromium.so', arch='arm64', profile_webview=True
      )

    self.assertEqual(
      arm64_chrome,
      [
        '__aarch64_cas4_relax',
        'v8_Default_embedded_blob_code_',
        '_ZThn16_N3foo3BarEv',
        '_ZN3foo3BarEv',
      ],
    )
    self.assertEqual(arm64_size, 48)
    self.assertEqual(arm32_chrome, ['_ZN3foo3BarEv'])
    self.assertEqual(arm32_size, 16)
    self.assertEqual(arm64_webview, ['_ZN3foo3BarEv'])
    self.assertEqual(webview_size, 16)


if __name__ == '__main__':
  unittest.main()
