# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import unittest

from generators import mojom_mojolpm_generator
from mojom.generate import module as mojom


class MojomMojolpmGeneratorTest(unittest.TestCase):
  def _MakeGenerator(self):
    module = mojom.Module('test.mojom', mojom_namespace='test')
    return mojom_mojolpm_generator.Generator(module)

  def testEnumHasDuplicateValuesUnique(self):
    gen = self._MakeGenerator()
    enum = mojom.Enum('UniqueEnum')
    enum.fields = [
      mojom.EnumField('kZero'),
      mojom.EnumField('kOne'),
      mojom.EnumField('kTen', value='0xA'),
      mojom.EnumField('kEleven'),
    ]
    self.assertFalse(gen._EnumHasDuplicateValues(enum))

  def testEnumHasDuplicateValuesExplicitDuplicate(self):
    gen = self._MakeGenerator()
    enum = mojom.Enum('DupEnum')
    enum.fields = [
      mojom.EnumField('kFirst', value='1'),
      mojom.EnumField('kSecond'),  # 2
      mojom.EnumField('kDuplicate', value='2'),
    ]
    self.assertTrue(gen._EnumHasDuplicateValues(enum))

  def testEnumHasDuplicateValuesAliasReference(self):
    gen = self._MakeGenerator()
    module = mojom.Module('test.mojom', mojom_namespace='test')
    enum = mojom.Enum('AliasEnum', module=module)
    first = mojom.EnumField('kFirst', value='0')
    alias = mojom.EnumField(
      'kAlias', value=mojom.EnumValue(module, enum, first)
    )
    enum.fields = [first, alias]
    self.assertTrue(gen._EnumHasDuplicateValues(enum))


if __name__ == '__main__':
  unittest.main()
