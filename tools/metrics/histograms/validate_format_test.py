# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import unittest
import xml.etree.ElementTree as ET

import setup_modules  # pylint: disable=unused-import

import chromium_src.tools.metrics.histograms.validate_format as validate_format


class ValidateFormatTest(unittest.TestCase):
  def testCheckAttributeNamesValid(self) -> None:
    xml_str = """
<histogram-configuration>
<enums>
  <enum name="Valid.Enum_1">
    <int value="0" label="Zero"/>
  </enum>
</enums>
<histograms>
  <variants name="Valid.Variants_1-a">
    <variant name="" summary="all"/>
    <variant name=".14+MP" summary="plus"/>
    <variant name="Deprecated PageEntities" summary="space"/>
  </variants>
  <histogram name="Foo.Bar::{Tok}{Inline_1-a}~Baz" enum="Valid.Enum_1"
      expires_after="M150">
    <token key="Tok" variants="Valid.Variants_1-a"/>
    <token key="Inline_1-a">
      <variant name=".Sub" summary="inline"/>
    </token>
  </histogram>
</histograms>
</histogram-configuration>
"""
    trees = {'test.xml': ET.fromstring(xml_str)}
    self.assertFalse(validate_format._CheckAttributeNames(trees))

  def testCheckAttributeNamesRejectsNonHistogramRoot(self) -> None:
    xml_str = (
      '<foo><variants name="TestVariants">'
      '<variant name="Bad&#10;" summary="bad"/>'
      '</variants></foo>'
    )
    self._AssertRejects(
      xml_str,
      'Root tag <foo> must be <histogram-configuration>. (in variants.xml)',
      'variants.xml',
    )

  def _AssertRejects(
    self, xml_str: str, expected_log: str, filename: str = 'test.xml'
  ) -> None:
    trees = {filename: ET.fromstring(xml_str)}
    with self.assertLogs(level='ERROR') as logs:
      self.assertTrue(validate_format._CheckAttributeNames(trees))
    self.assertIn(expected_log, '\n'.join(logs.output))

  def testCheckAttributeNamesRejectsMissingRequiredAttributes(self) -> None:
    cases = [
      (
        'histogram_name',
        'test.xml',
        '<histogram-configuration><histograms>'
        '<histogram units="ms" expires_after="M150"/>'
        '</histograms></histogram-configuration>',
        "<histogram> is missing required attribute 'name'. (in test.xml)",
      ),
      (
        'variant_name',
        'variants.xml',
        '<histogram-configuration><variants name="TestVariants">'
        '<variant summary="bad"/>'
        '</variants></histogram-configuration>',
        "<variant> is missing required attribute 'name'. (in variants.xml)",
      ),
      (
        'variants_name',
        'variants.xml',
        '<histogram-configuration>'
        '<variants><variant name=".Ok" summary="ok"/></variants>'
        '</histogram-configuration>',
        "<variants> is missing required attribute 'name'. (in variants.xml)",
      ),
      (
        'token_key',
        'test.xml',
        '<histogram-configuration><histograms>'
        '<histogram name="Foo.Bar" units="ms" expires_after="M150">'
        '<token variants="ValidVariants"/>'
        '</histogram></histograms></histogram-configuration>',
        "<token> is missing required attribute 'key'. (in test.xml)",
      ),
      (
        'enum_name',
        'enums.xml',
        '<histogram-configuration><enums>'
        '<enum><int value="0" label="Zero"/></enum>'
        '</enums></histogram-configuration>',
        "<enum> is missing required attribute 'name'. (in enums.xml)",
      ),
    ]
    for case_name, filename, xml_str, expected_log in cases:
      with self.subTest(case=case_name):
        self._AssertRejects(xml_str, expected_log, filename)

  def testCheckAttributeNamesRejectsInvalidValues(self) -> None:
    rule_cases = [
      (
        'histogram_name',
        'test.xml',
        '<histogram-configuration><histograms>'
        '<histogram name="__VAL__" units="ms" expires_after="M150"/>'
        '</histograms></histogram-configuration>',
        '<histogram name=',
        [
          ('empty', ''),
          ('attr_traversal', 'Foo.{a.__doc__}'),
          ('format_spec', 'Foo.{Tok:9999999999}'),
          ('newline', 'Foo&#10;Bar'),
          ('double_escaped_newline', 'Foo&amp;#10;Bar'),
          ('trailing_newline', 'Foo.Bar&#10;'),
          ('backslash', 'Foo.Bar\\'),
          ('digraph', 'Foo&lt;%int x;%&gt;'),
          ('space', 'Foo Bar'),
          ('unclosed_brace', 'Foo.{Unclosed'),
        ],
      ),
      (
        'variant_name',
        'variants.xml',
        '<histogram-configuration><variants name="TestVariants">'
        '<variant name="__VAL__" summary="bad"/>'
        '</variants></histogram-configuration>',
        '<variant name=',
        [
          ('newline', 'Bad&#10;Variant'),
          ('double_escaped_newline', 'Bad&amp;#10;Variant'),
          ('trailing_newline', 'BadVariant&#10;'),
          ('backslash', 'BadVariant\\'),
          ('quote', 'Bad&quot;Variant'),
          ('digraph', 'Bad&lt;%x%&gt;'),
          ('brace', 'Bad{Token}'),
        ],
      ),
      (
        'variants_name',
        'variants.xml',
        '<histogram-configuration>'
        '<variants name="__VAL__"><variant name=".Ok" summary="ok"/>'
        '</variants></histogram-configuration>',
        '<variants name=',
        [
          ('empty', ''),
          ('space', 'Bad Name'),
          ('newline', 'Bad&#10;Name'),
          ('backslash', 'Bad\\Name'),
        ],
      ),
      (
        'token_key',
        'test.xml',
        '<histogram-configuration><histograms>'
        '<histogram name="Foo.Bar" units="ms" expires_after="M150">'
        '<token key="__VAL__" variants="ValidVariants"/>'
        '</histogram></histograms></histogram-configuration>',
        '<token key=',
        [
          ('empty', ''),
          ('space', 'bad key'),
          ('dot', 'a.__doc__'),
          ('newline', 'Tok&#10;'),
        ],
      ),
      (
        'token_variants',
        'test.xml',
        '<histogram-configuration><histograms>'
        '<histogram name="Foo.{Tok}" units="ms" expires_after="M150">'
        '<token key="Tok" variants="__VAL__"/>'
        '</histogram></histograms></histogram-configuration>',
        '<token variants=',
        [
          ('space', 'Bad Variants'),
          ('newline', 'Bad&#10;Variants'),
          ('backslash', 'Bad\\Variants'),
        ],
      ),
      (
        'enum_name',
        'enums.xml',
        '<histogram-configuration><enums>'
        '<enum name="__VAL__"><int value="0" label="Zero"/></enum>'
        '</enums></histogram-configuration>',
        '<enum name=',
        [
          ('space', 'Bad Enum'),
          ('quote', 'Bad&quot;Enum'),
          ('newline', 'BadEnum&#10;'),
        ],
      ),
      (
        'histogram_enum',
        'test.xml',
        '<histogram-configuration><histograms>'
        '<histogram name="Foo.Bar" enum="__VAL__" expires_after="M150"/>'
        '</histograms></histogram-configuration>',
        '<histogram enum=',
        [
          ('space', 'Bad Enum'),
          ('quote', 'Bad&quot;Enum'),
          ('newline', 'BadEnum&#10;'),
        ],
      ),
    ]
    for rule_name, filename, template, expected_log, cases in rule_cases:
      for case_name, bad_value in cases:
        with self.subTest(rule=rule_name, case=case_name):
          self._AssertRejects(
            template.replace('__VAL__', bad_value), expected_log, filename
          )


if __name__ == '__main__':
  unittest.main()
