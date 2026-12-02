#!/usr/bin/env python3
# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import unittest
import xml.etree.ElementTree as ET

import setup_modules  # pylint: disable=unused-import


import chromium_src.tools.metrics.histograms.generate_allowlist_from_histograms_file as generate_allowlist_from_histograms_file

_EXPECTED_FILE_CONTENT = """\
// Generated from generate_allowlist_from_histograms_file.py. Do not edit!

#ifndef TEST_TEST_H_
#define TEST_TEST_H_

#include <algorithm>
#include <string_view>

namespace test_namespace {

inline constexpr std::string_view kTestNameAllowList[] = {
  "All",
  "DownloadView",
  "PageInfoView",
};

constexpr bool IsValidTestName(std::string_view s) {
  return std::binary_search(
    std::cbegin(kTestNameAllowList),
    std::cend(kTestNameAllowList),
    s);
}

}  // namespace test_namespace

#endif  // TEST_TEST_H_
"""

_EXPECTED_VARIANT_LIST = ['All', 'DownloadView', 'PageInfoView']

_TEST_VARIANT_INPUT = """
<variants name="BubbleName">
  <variant name="All"/>
  <variant name="DownloadView"/>
  <variant name="PageInfoView"/>
</variants>
"""

_EXPECTED_ENUM_LIST = [123, 456]

_TEST_ENUM_INPUT = """
<enum name="URLHashes">
  <int value="123" label="label1"/>
  <int value="456" label="label2"/>
</enum>
"""


class VariantAllowListTest(unittest.TestCase):
  def testGenerateSourceFileContent(self):
    namespace = 'test_namespace'

    allow_list_name = 'TestName'

    # Provide an unsorted list to ensure the list gets sorted since the check
    # function relies on being sorted.
    variant_list = ['DownloadView', 'All', 'PageInfoView']
    content = generate_allowlist_from_histograms_file._GenerateStaticFile(
      'test/test.h', namespace, variant_list, allow_list_name
    )
    self.assertEqual(_EXPECTED_FILE_CONTENT, content)

  def testGenerateListFromVariants(self):
    histograms = ET.fromstring(_TEST_VARIANT_INPUT)
    allow_list_name = 'BubbleName'
    variants = generate_allowlist_from_histograms_file._GenerateValueList(
      histograms, 'variant', allow_list_name
    )
    self.assertEqual(_EXPECTED_VARIANT_LIST, variants)

    # Has incorrect allow list name.
    allow_list_name = 'MissingVariantsName'
    with self.assertRaises(generate_allowlist_from_histograms_file.Error):
      generate_allowlist_from_histograms_file._GenerateValueList(
        histograms, 'variant', allow_list_name
      )

  def testGenerateListFromEnums(self):
    histograms = ET.fromstring(_TEST_ENUM_INPUT)
    allow_list_name = 'URLHashes'
    variants = generate_allowlist_from_histograms_file._GenerateValueList(
      histograms, 'enum', allow_list_name
    )
    self.assertEqual(_EXPECTED_ENUM_LIST, variants)

    # Has incorrect allow list name.
    allow_list_name = 'MissingVariantsName'
    with self.assertRaises(generate_allowlist_from_histograms_file.Error):
      generate_allowlist_from_histograms_file._GenerateValueList(
        histograms, 'enum', allow_list_name
      )

  def testGenerateSourceFileFromEnumsIncludesNegativeValues(self):
    enum_xml = ET.fromstring(
      '<enum name="SignedValues">'
      '<int value="-1" label="negative"/>'
      '<int value="0" label="zero"/>'
      '<int value="42" label="positive"/>'
      '</enum>'
    )
    values = generate_allowlist_from_histograms_file._GenerateValueList(
      enum_xml, 'enum', 'SignedValues'
    )
    content = generate_allowlist_from_histograms_file._GenerateStaticFile(
      'test/test.h', 'test_namespace', values, 'SignedValues'
    )
    self.assertIn('  "-1",', content)
    self.assertIn('  "0",', content)
    self.assertIn('  "42",', content)

  def testGenerateSourceFileAllowsValidSpecialVariantValues(self):
    content = generate_allowlist_from_histograms_file._GenerateStaticFile(
      'test/test.h',
      'test_namespace',
      ['', '.14+MP', 'Foo::Bar~Baz', 'With Space'],
      'SpecialValues',
    )
    self.assertIn('  "",', content)
    self.assertIn('  ".14+MP",', content)
    self.assertIn('  "Foo::Bar~Baz",', content)
    self.assertIn('  "With Space",', content)

  def testGenerateSourceFileRejectsUnsafeValues(self):
    unsafe_values = [
      'Bad"Quote',
      'Bad\\Backslash',
      'Bad\nNewline',
      'BadTrailingNewline\n',
      'Bad\x00Null',
      'Bad<%Digraph%>',
      'Bad??/Trigraph',
    ]
    for unsafe_value in unsafe_values:
      with self.subTest(unsafe_value=unsafe_value):
        with self.assertRaisesRegex(
          generate_allowlist_from_histograms_file.Error,
          'contains characters not allowed',
        ):
          generate_allowlist_from_histograms_file._GenerateStaticFile(
            'test/test.h', 'test_namespace', [unsafe_value], 'TestName'
          )

  def testGenerateFromXmlRejectsInjectedVariant(self):
    cases = [
      ('quote', 'Bad&quot;, injected, &quot;'),
      ('double_escaped_newline', 'Bad&amp;#10;injected'),
      ('backslash', 'Bad\\injected'),
      ('trigraph', 'Bad??/injected'),
    ]
    for case_name, bad_name in cases:
      with self.subTest(case=case_name):
        malicious_xml = ET.fromstring(
          '<variants name="BubbleName">'
          '<variant name="Good"/>'
          f'<variant name="{bad_name}"/>'
          '</variants>'
        )
        variants = generate_allowlist_from_histograms_file._GenerateValueList(
          malicious_xml, 'variant', 'BubbleName'
        )
        with self.assertRaisesRegex(
          generate_allowlist_from_histograms_file.Error,
          'contains characters not allowed',
        ):
          generate_allowlist_from_histograms_file._GenerateStaticFile(
            'test/test.h', 'test_namespace', variants, 'BubbleName'
          )


if __name__ == '__main__':
  unittest.main()
