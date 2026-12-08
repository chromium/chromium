#!/usr/bin/env python3
# Copyright 2017 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import argparse
import datetime
import pathlib
import tempfile
import unittest
import xml.dom.minidom
import xml.etree.ElementTree as ET

import setup_modules  # pylint: disable=unused-import


import chromium_src.tools.metrics.histograms.extract_histograms as extract_histograms
import chromium_src.tools.metrics.histograms.generate_expired_histograms_array as generate_expired_histograms_array

_EXPECTED_HEADER_FILE_CONTENT = """// Generated from generate_expired_histograms_array.py. Do not edit!

#ifndef TEST_TEST_H_
#define TEST_TEST_H_

#include <stdint.h>

namespace some_namespace {{

// Contains hashes of expired histograms.
{array_definition}

}}  // namespace some_namespace

#endif  // TEST_TEST_H_
"""

_EXPECTED_NON_EMPTY_ARRAY_DEFINITION = """const uint32_t kExpiredHistogramsHashes[] = {
  0x0557fa92,  // Back
  0x290eb683,  // NewTab
  0x67d2f674,  // Forward
};"""

_EXPECTED_EMPTY_ARRAY_DEFINITION = """const uint32_t kExpiredHistogramsHashes[] = {
  0x00000000,  // Dummy.Histogram
};"""


class ExpiredHistogramsTest(unittest.TestCase):
  def testGetExpiredHistograms(self):
    histograms: dict[str, extract_histograms.HistogramDict] = {
      'FirstHistogram': {'expires_after': '2000-10-01'},
      'SecondHistogram': {'expires_after': '2002-10-01'},
      'ThirdHistogram': {'expires_after': '2001-10-01'},
      'FourthHistogram': {},
      'FifthHistogram': {'expires_after': '2000-10-01'},
      'SixthHistogram': {'expires_after': 'M22'},
      'SeventhHistogram': {'expires_after': 'M60'},
      'EighthHistogram': {'expires_after': 'M65'},
    }

    base_date = datetime.date(2001, 10, 1)
    current_milestone = 60

    expired_histograms_names = (
      generate_expired_histograms_array._GetExpiredHistograms(
        histograms, base_date, current_milestone
      )
    )

    self.assertEqual(3, len(expired_histograms_names))
    self.assertIn('FirstHistogram', expired_histograms_names)
    self.assertIn('SixthHistogram', expired_histograms_names)
    self.assertIn('FifthHistogram', expired_histograms_names)

  def testBadExpiryDate(self):
    histograms: dict[str, extract_histograms.HistogramDict] = {
      'FirstHistogram': {'expires_after': '2000-10-01'},
      'SecondHistogram': {'expires_after': '2000/10/01'},
    }
    base_date = datetime.date(2000, 10, 1)
    current_milestone = 60

    with self.assertRaises(generate_expired_histograms_array.Error) as error:
      generate_expired_histograms_array._GetExpiredHistograms(
        histograms, base_date, current_milestone
      )

    self.assertEqual(
      generate_expired_histograms_array._DATE_FORMAT_ERROR.format(
        date='2000/10/01', name='SecondHistogram'
      ),
      str(error.exception),
    )

  def testGetBaseDate(self):
    regex = generate_expired_histograms_array._DATE_FILE_RE

    # Does not match the pattern.
    content = 'MAJOR_BRANCH__FAKE_DATE=2017-09-09'
    with self.assertRaises(generate_expired_histograms_array.Error):
      generate_expired_histograms_array._GetBaseDate(content, regex)

    # Has invalid format.
    content = 'MAJOR_BRANCH_DATE=2010/01/01'
    with self.assertRaises(generate_expired_histograms_array.Error):
      generate_expired_histograms_array._GetBaseDate(content, regex)

    # Has invalid format.
    content = 'MAJOR_BRANCH_DATE=2010-20-02'
    with self.assertRaises(generate_expired_histograms_array.Error):
      generate_expired_histograms_array._GetBaseDate(content, regex)

    # Has invalid date.
    content = 'MAJOR_BRANCH_DATE=2017-02-29'
    with self.assertRaises(generate_expired_histograms_array.Error):
      generate_expired_histograms_array._GetBaseDate(content, regex)

    content = '!!FOO!\nMAJOR_BRANCH_DATE=2010-01-01\n!FOO!!'
    base_date = generate_expired_histograms_array._GetBaseDate(content, regex)
    self.assertEqual(base_date, datetime.date(2010, 1, 1))

  def testGenerateHeaderFileContent(self):
    header_filename = 'test/test.h'
    namespace = 'some_namespace'

    histogram_map = generate_expired_histograms_array._GetHashToNameMap(
      ['Back', 'NewTab', 'Forward']
    )
    expected_histogram_map = {
      '0x0557fa92': 'Back',
      '0x290eb683': 'NewTab',
      '0x67d2f674': 'Forward',
    }
    self.assertEqual(expected_histogram_map, histogram_map)

    content = generate_expired_histograms_array._GenerateHeaderFileContent(
      header_filename, namespace, histogram_map
    )

    self.assertEqual(
      _EXPECTED_HEADER_FILE_CONTENT.format(
        array_definition=_EXPECTED_NON_EMPTY_ARRAY_DEFINITION
      ),
      content,
    )

  def testGenerateFileHistogramExpiryWithGrace(self):
    histograms = xml.dom.minidom.parseString("""
<histogram-configuration>
<histograms><!-- Must be alphabetical. -->
  <histogram name="FirstHistogram" expires_after="2010-11-01" units="units">
    <owner>me@chromium.org</owner>
    <summary>
      This is a summary.
    </summary>
  </histogram>
  <histogram name="FourthHistogram" expires_after="M61" units="units">
    <owner>me@chromium.org</owner>
    <summary>
      This is a summary.
    </summary>
  </histogram>
  <histogram name="SecondHistogram" expires_after="2010-09-01" units="units">
    <owner>me@chromium.org</owner>
  <summary>
    This is a summary.
  </summary>
    </histogram>
  <histogram name="ThirdHistogram" expires_after="M59" units="units">
    <owner>me@chromium.org</owner>
    <summary>
      This is a summary.
    </summary>
  </histogram>
</histograms>
</histogram-configuration>
""")

    branch_data = 'MAJOR_BRANCH_DATE=2011-01-01\n'
    mstone_data = 'MAJOR=63\n'

    content = generate_expired_histograms_array._GenerateFileContent(
      histograms, branch_data, mstone_data, 'header.h', 'uma'
    )
    # These have expired but are within the 14-week/2-milestone grace period.
    self.assertNotIn('FirstHistogram', content)
    self.assertNotIn('FourthHistogram', content)
    # These have expired and are outside of the grace period.
    self.assertIn('SecondHistogram', content)
    self.assertIn('ThirdHistogram', content)

  def testGenerateHeaderFileContentEmptyArray(self):
    header_filename = 'test/test.h'
    namespace = 'some_namespace'
    content = generate_expired_histograms_array._GenerateHeaderFileContent(
      header_filename, namespace, dict()
    )
    self.assertEqual(
      _EXPECTED_HEADER_FILE_CONTENT.format(
        array_definition=_EXPECTED_EMPTY_ARRAY_DEFINITION
      ),
      content,
    )

  def testGenerateHeaderFileContentAllowsValidSpecialCharacters(self):
    histogram_map = generate_expired_histograms_array._GetHashToNameMap(
      [
        'Accessibility.Foo::~Foo',
        'Blink.DecodedImage.AvifDensity.Count.14+MP',
        'OptimizationGuide.Deprecated PageEntities',
      ]
    )
    content = generate_expired_histograms_array._GenerateHeaderFileContent(
      'test/test.h', 'some_namespace', histogram_map
    )
    self.assertIn('// Accessibility.Foo::~Foo', content)
    self.assertIn('// Blink.DecodedImage.AvifDensity.Count.14+MP', content)
    self.assertIn('// OptimizationGuide.Deprecated PageEntities', content)

  def testGenerateHeaderFileContentRejectsUnsafeNames(self):
    unsafe_names = [
      '',
      'Foo\nint injected = 1;',
      'Foo\n',
      'Foo\rBar',
      'Foo\\',
      'Foo\x00Bar',
      'Foo\tBar',
      'Foo\u2028Bar',
      'Foo<%int x;%>',
      'Foo??/',
      'Foo"Bar',
      'Foo&#10;Bar',
    ]
    for unsafe_name in unsafe_names:
      with self.subTest(unsafe_name=unsafe_name):
        with self.assertRaisesRegex(
          generate_expired_histograms_array.Error,
          'contains characters not allowed',
        ):
          generate_expired_histograms_array._GenerateHeaderFileContent(
            'test/test.h',
            'some_namespace',
            {'0x12345678': unsafe_name},
          )

  def testGenerateFileRejectsInjectionPayloadsFromXml(self):
    xml_template = (
      '<histogram-configuration><histograms>'
      '<histogram name="{name}" expires_after="2010-01-01" units="units">'
      '<owner>me@chromium.org</owner><summary>Summary.</summary>{extra}'
      '</histogram>'
      '</histograms></histogram-configuration>'
    )
    payloads = [
      # Double-escaped newline and C++ digraph payload (crbug.com/592201798).
      (
        'double_escaped_newline_and_digraph',
        'Bad&amp;#10;int x = 0;&amp;#10;&lt;%%&gt;',
        '',
      ),
      # Trailing backslash C++ line-splicing payload.
      ('trailing_backslash', 'Bad\\', ''),
      # Injection via expanded variant name.
      (
        'expanded_variant_injection',
        'Bad.{Tok}',
        '<token key="Tok"><variant name="Val&amp;#10;injected\\"/></token>',
      ),
    ]
    branch_data = 'MAJOR_BRANCH_DATE=2011-01-01\n'
    mstone_data = 'MAJOR=63\n'
    for case_name, name, extra in payloads:
      xml_str = xml_template.format(name=name, extra=extra)
      for parser_name, tree in (
        ('et', ET.fromstring(xml_str)),
        ('minidom', xml.dom.minidom.parseString(xml_str)),
      ):
        with self.subTest(case=case_name, parser=parser_name):
          with self.assertRaisesRegex(
            generate_expired_histograms_array.Error,
            'contains characters not allowed',
          ):
            generate_expired_histograms_array._GenerateFileContent(
              tree,
              branch_data,
              mstone_data,
              'header.h',
              'uma',
            )

  def testCheckUnsyncedHistograms(self) -> None:
    all_inputs = (
      generate_expired_histograms_array.histogram_paths.HISTOGRAMS_XMLS
      + generate_expired_histograms_array.histogram_paths.VARIANTS_XMLS
    )
    platform_groups = (
      generate_expired_histograms_array.histogram_paths.PLATFORM_HISTOGRAMS_XMLS
    )
    all_platform_inputs = {f for group in platform_groups for f in group}
    common_inputs = [f for f in all_inputs if f not in all_platform_inputs]

    self.assertEqual(
      (set(), set()),
      generate_expired_histograms_array.CheckUnsyncedHistograms(common_inputs),
    )
    for group in platform_groups:
      self.assertEqual(
        (set(), set()),
        generate_expired_histograms_array.CheckUnsyncedHistograms(
          common_inputs + list(group)
        ),
      )

    missing_one = common_inputs[1:]
    to_add, to_remove = (
      generate_expired_histograms_array.CheckUnsyncedHistograms(missing_one)
    )
    self.assertEqual({common_inputs[0]}, to_add)
    self.assertEqual(set(), to_remove)

  def testGenerateFileSubset(self) -> None:
    with tempfile.TemporaryDirectory() as tmp_dir:
      tmp = pathlib.Path(tmp_dir)
      xml_path = tmp / 'histograms.xml'
      xml_path.write_text(
        '<histogram-configuration><histograms>'
        '<histogram name="Expired.Hist" expires_after="2010-01-01" units="ms">'
        '<owner>me@chromium.org</owner><summary>Summary.</summary>'
        '</histogram>'
        '<histogram name="Active.Hist" expires_after="2099-01-01" units="ms">'
        '<owner>me@chromium.org</owner><summary>Summary.</summary>'
        '</histogram>'
        '</histograms></histogram-configuration>'
      )
      branch_path = tmp / 'MAJOR_BRANCH_DATE'
      branch_path.write_text('MAJOR_BRANCH_DATE=2011-01-01\n')
      mstone_path = tmp / 'VERSION'
      mstone_path.write_text('MAJOR=63\n')

      args = argparse.Namespace(
        inputs=[str(xml_path)],
        header_filename='subset.h',
        namespace='test_ns',
        output_dir=str(tmp),
        major_branch_date_filepath=str(branch_path),
        milestone_filepath=str(mstone_path),
        subset=False,
      )
      with self.assertRaises(AssertionError):
        generate_expired_histograms_array._GenerateFile(args)

      args.subset = True
      generate_expired_histograms_array._GenerateFile(args)
      content = (tmp / 'subset.h').read_text()
      self.assertIn('// Expired.Hist', content)
      self.assertNotIn('Active.Hist', content)


if __name__ == '__main__':
  unittest.main()
