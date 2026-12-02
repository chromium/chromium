# Copyright 2017 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import logging
import unittest
import xml.dom.minidom
import xml.etree.ElementTree as ET

from parameterized import parameterized  # type: ignore

import setup_modules  # pylint: disable=unused-import


import chromium_src.tools.metrics.histograms.extract_histograms as extract_histograms
import chromium_src.tools.metrics.histograms.histogram_configuration_model as histogram_configuration_model


TEST_HISTOGRAM_WITH_TOKENS = """
<histogram-configuration>
<histograms>
<histogram name="HistogramName.{Color}{Size}" units="things"
    expires_after="2017-10-16">
  <owner>me@chromium.org</owner>
  <summary>
    This is a histogram for button of {Color} color and {Size} size.
  </summary>
  <token key="Color">
    <variant name="green">
      <owner>green@chromium.org</owner>
    </variant>
  </token>
  <token key="Size">
    <variant name="" summary="all"/>
    <variant name=".small" summary="small">
      <owner>small@chromium.org</owner>
    </variant>
    <variant name=".medium" summary="medium"/>
    <variant name=".large" summary="large"/>
  </token>
</histogram>
</histograms>
</histogram-configuration>
"""

TEST_HISTOGRAM_WITH_VARIANTS = """
<histogram-configuration>
<histograms>
<variants name="HistogramNameSize">
  <variant name="" summary="all"/>
  <variant name=".small" summary="small">
    <owner>small@chromium.org</owner>
  </variant>
  <variant name=".medium" summary="medium"/>
  <variant name=".large" summary="large"/>
</variants>

<histogram name="HistogramName.{Color}{Size}" units="things"
    expires_after="2017-10-16">
  <owner>me@chromium.org</owner>
  <summary>
    This is a histogram for button of {Color} color and {Size} size.
  </summary>
  <token key="Color">
    <variant name="green">
      <owner>green@chromium.org</owner>
    </variant>
  </token>
  <token key="Size" variants="HistogramNameSize"/>
</histogram>
</histograms>
</histogram-configuration>
"""

TEST_HISTOGRAM_WITH_IMPLICIT_VARIANTS = """
<histogram-configuration>
<histograms>
<variants name="Size">
  <variant name="" summary="all"/>
  <variant name=".small" summary="small">
    <owner>small@chromium.org</owner>
  </variant>
  <variant name=".medium" summary="medium"/>
  <variant name=".large" summary="large"/>
</variants>

<histogram name="HistogramName.{Color}{Size}" units="things"
    expires_after="2017-10-16">
  <owner>me@chromium.org</owner>
  <summary>
    This is a histogram for button of {Color} color and {Size} size.
  </summary>
  <token key="Color">
    <variant name="green">
      <owner>green@chromium.org</owner>
    </variant>
  </token>
</histogram>
</histograms>
</histogram-configuration>
"""

TEST_HISTOGRAM_TOKENS_DUPLICATE = """
<histogram-configuration>
<histograms>
<histogram name="Histogram{Color}{Size}" units="things"
    expires_after="2017-10-16">
  <owner>me@chromium.org</owner>
  <summary>
    This is a histogram for button of {Color} color and {Size} size.
  </summary>
  <token key="Color">
    <variant name="" summary="all"/>
    <variant name=".red" summary="red"/>
    <variant name=".green" summary="green"/>
  </token>
  <token key="Size">
    <variant name="" summary="all"/>
    <variant name=".red" summary="red"/>
    <variant name=".small" summary="small"/>
    <variant name=".medium" summary="medium"/>
    <variant name=".large" summary="large"/>
  </token>
</histogram>
</histograms>
</histogram-configuration>
"""

TEST_HISTOGRAM_VARIANTS_DUPLICATE = """
<histogram-configuration>
<variants name="HistogramNameSize">
  <variant name="" summary="all"/>
  <variant name=".red" summary="red"/>
  <variant name=".small" summary="small"/>
  <variant name=".medium" summary="medium"/>
  <variant name=".large" summary="large"/>
</variants>

<histograms>
<histogram name="Histogram{Color}{Size}" units="things"
    expires_after="2017-10-16">
  <owner>me@chromium.org</owner>
  <summary>
    This is a histogram for button of {Color} color and {Size} size.
  </summary>
  <token key="Color">
    <variant name="" summary="all"/>
    <variant name=".red" summary="red"/>
    <variant name=".green" summary="green"/>
  </token>
  <token key="Size" variants="HistogramNameSize"/>
</histogram>
</histograms>
</histogram-configuration>
"""

TEST_HISTOGRAM_WITH_MIXED_VARIANTS = """
<histogram-configuration>
<histograms>
<variants name="HistogramNameSize">
  <variant name=".medium" summary="medium"/>
  <variant name=".large" summary="large"/>
</variants>

<histogram name="HistogramName.{Color}{Size}" units="things"
    expires_after="2017-10-16">
  <owner>me@chromium.org</owner>
  <summary>
    This is a histogram for button of {Color} color and {Size} size.
  </summary>
  <token key="Color">
    <variant name="green">
      <owner>green@chromium.org</owner>
    </variant>
  </token>
  <token key="Size" variants="HistogramNameSize">
    <variant name="" summary="all"/>
  </token>
</histogram>
</histograms>
</histogram-configuration>
"""


class ExtractHistogramsTest(unittest.TestCase):
  def testValidateAttributeNamesIgnoresNonHistogramRoot(self):
    tree = ET.fromstring(
      '<actions><action name="Foo"/><variant name="Bad&#10;"/></actions>'
    )
    self.assertEqual(extract_histograms.ValidateAttributeNames(tree), [])

  def testExpiryFormat(self):
    chrome_histogram_pattern = """<histogram-configuration>

<histograms>

<histogram name="Histogram.Name" units="units" {}>
  <owner>SomeOne@google.com</owner>
  <summary>Summary</summary>
</histogram>

</histograms>

</histogram-configuration>
"""
    chrome_histogram_correct_expiry_date = chrome_histogram_pattern.format(
      'expires_after="2211-11-22"'
    )
    _, had_errors = extract_histograms.ExtractHistogramsFromDom(
      xml.dom.minidom.parseString(chrome_histogram_correct_expiry_date)
    )
    self.assertFalse(had_errors)

    chrome_histogram_wrong_expiry_date_format = chrome_histogram_pattern.format(
      'expires_after="2211/11/22"'
    )
    _, had_errors = extract_histograms.ExtractHistogramsFromDom(
      xml.dom.minidom.parseString(chrome_histogram_wrong_expiry_date_format)
    )
    self.assertTrue(had_errors)

    chrome_histogram_wrong_expiry_date_value = chrome_histogram_pattern.format(
      'expires_after="2211-22-11"'
    )
    _, had_errors = extract_histograms.ExtractHistogramsFromDom(
      xml.dom.minidom.parseString(chrome_histogram_wrong_expiry_date_value)
    )
    self.assertTrue(had_errors)

    chrome_histogram_correct_expiry_milestone = chrome_histogram_pattern.format(
      'expires_after="M22"'
    )
    _, had_errors = extract_histograms.ExtractHistogramsFromDom(
      xml.dom.minidom.parseString(chrome_histogram_correct_expiry_milestone)
    )
    self.assertFalse(had_errors)

    chrome_histogram_wrong_expiry_milestone = chrome_histogram_pattern.format(
      'expires_after="22"'
    )
    _, had_errors = extract_histograms.ExtractHistogramsFromDom(
      xml.dom.minidom.parseString(chrome_histogram_wrong_expiry_milestone)
    )
    self.assertTrue(had_errors)

    chrome_histogram_wrong_expiry_milestone = chrome_histogram_pattern.format(
      'expires_after="MM22"'
    )
    _, had_errors = extract_histograms.ExtractHistogramsFromDom(
      xml.dom.minidom.parseString(chrome_histogram_wrong_expiry_milestone)
    )
    self.assertTrue(had_errors)

    chrome_histogram_no_expiry = chrome_histogram_pattern.format('')
    _, had_errors = extract_histograms.ExtractHistogramsFromDom(
      xml.dom.minidom.parseString(chrome_histogram_no_expiry)
    )
    self.assertTrue(had_errors)

  def testExpiryDateExtraction(self):
    chrome_histogram_pattern = """<histogram-configuration>

<histograms>

<histogram name="Histogram.Name" units="units" {}>
  <owner>SomeOne@google.com</owner>
  <summary>Summary</summary>
</histogram>

</histograms>

</histogram-configuration>
"""
    date_str = '2211-11-22'
    chrome_histogram_correct_expiry_date = chrome_histogram_pattern.format(
      'expires_after="{}"'.format(date_str)
    )
    histograms, _ = extract_histograms.ExtractHistogramsFromDom(
      xml.dom.minidom.parseString(chrome_histogram_correct_expiry_date)
    )
    histogram_content = histograms['Histogram.Name']
    self.assertIn('expires_after', histogram_content)
    self.assertEqual(date_str, histogram_content['expires_after'])

    milestone_str = 'M22'
    chrome_histogram_correct_expiry_milestone = chrome_histogram_pattern.format(
      'expires_after="{}"'.format(milestone_str)
    )
    histograms, _ = extract_histograms.ExtractHistogramsFromDom(
      xml.dom.minidom.parseString(chrome_histogram_correct_expiry_milestone)
    )
    histogram_content = histograms['Histogram.Name']
    self.assertIn('expires_after', histogram_content)
    self.assertEqual(milestone_str, histogram_content['expires_after'])

    chrome_histogram_no_expiry = chrome_histogram_pattern.format('')
    histograms, _ = extract_histograms.ExtractHistogramsFromDom(
      xml.dom.minidom.parseString(chrome_histogram_no_expiry)
    )
    histogram_content = histograms['Histogram.Name']
    self.assertNotIn('expires_after', histogram_content)

  def testMultiParagraphSummary(self):
    multiple_paragraph_pattern = ET.fromstring("""
<histogram-configuration>
<histograms>
  <histogram name="MultiParagraphTest.Test1" units="units"
      expires_after="2019-01-01">
    <owner>chrome-metrics-team@google.com</owner>
    <summary>
      Sample description
      Sample description.
    </summary>
  </histogram>

  <histogram name="MultiParagraphTest.Test2" units="units"
      expires_after="2019-01-01">
    <owner>chrome-metrics-team@google.com</owner>
    <summary>
      Multi-paragraph sample description UI&gt;Browser.
      Words.

      Still multi-paragraph sample description.

      <!--Comments are allowed.-->

      Here.
    </summary>
  </histogram>
</histograms>
</histogram-configuration>
""")
    histograms, _, _ = extract_histograms.ExtractHistogramsFromXmlTree(
      multiple_paragraph_pattern, {}
    )
    self.assertEqual(
      histograms['MultiParagraphTest.Test1']['description'],
      'Sample description Sample description.',
    )
    self.assertEqual(
      histograms['MultiParagraphTest.Test2']['description'],
      'Multi-paragraph sample description UI>Browser. Words.\n\n'
      'Still multi-paragraph sample description.\n\nHere.',
    )

  def testComponentExtraction(self):
    """Checks that components are successfully extracted from histograms."""
    histogram = xml.dom.minidom.parseString("""
<histogram-configuration>
<histograms>
  <histogram name="Coffee" expires_after="2022-01-01" units="cups">
    <owner>histogram_owner@google.com</owner>
    <summary>An ode to coffee.</summary>
    <component>Liquid&gt;Hot</component>
    <component>Caffeine</component>
  </histogram>
</histograms>
</histogram-configuration>
""")
    histograms, _ = extract_histograms.ExtractHistogramsFromDom(histogram)
    self.assertEqual(
      histograms['Coffee']['components'], ['Liquid>Hot', 'Caffeine']
    )

  def testNewHistogramWithoutSummary(self):
    histogram_without_summary = ET.fromstring("""
<histogram-configuration>
<histograms>
 <histogram name="Test.Histogram" units="things" expires_after="2019-01-01">
   <owner>person@chromium.org</owner>
 </histogram>
</histograms>
</histogram-configuration>
""")
    _, _, errors = extract_histograms.ExtractHistogramsFromXmlTree(
      histogram_without_summary, {}
    )
    self.assertTrue(errors)

  def testNewHistogramWithEmptySummary(self):
    histogram_with_empty_summary = ET.fromstring("""
<histogram-configuration>
<histograms>
 <histogram name="Test.Histogram" units="things" expires_after="2019-01-01">
   <owner>person@chromium.org</owner>
   <summary/>
 </histogram>
</histograms>
</histogram-configuration>
""")
    _, _, errors = extract_histograms.ExtractHistogramsFromXmlTree(
      histogram_with_empty_summary, {}
    )
    self.assertTrue(errors)

  def testNewHistogramWithoutEnumOrUnit(self):
    histogram_without_enum_or_unit = ET.fromstring("""
<histogram-configuration>
<histograms>
 <histogram name="Test.Histogram" expires_after="2019-01-01">
  <owner>chrome-metrics-team@google.com</owner>
  <summary> This is a summary </summary>
 </histogram>
</histograms>
</histogram-configuration>
""")
    _, _, errors = extract_histograms.ExtractHistogramsFromXmlTree(
      histogram_without_enum_or_unit, {}
    )
    self.assertTrue(errors)

  def testNewHistogramWithEnumAndUnit(self):
    histogram_with_enum_and_unit = ET.fromstring("""
<histogram-configuration>
<histograms>
 <histogram name="Test.Histogram" enum="MyEnumType" units="things"
    expires_after="2019-01-01">
  <owner>chrome-metrics-team@google.com</owner>
  <summary> This is a summary </summary>
 </histogram>
</histograms>
</histogram-configuration>
""")
    _, _, errors = extract_histograms.ExtractHistogramsFromXmlTree(
      histogram_with_enum_and_unit, {}
    )
    self.assertTrue(errors)

  def testEmptyEnum(self):
    empty_enum = ET.fromstring("""
<histogram-configuration>
<enums>
  <enum name="MyEnumType">
    <summary>This is an empty enum</summary>
  </enum>
</enums>
</histogram-configuration>
""")
    _, errors = extract_histograms.ExtractEnumsFromXmlTree(empty_enum)
    self.assertTrue(errors)

  def testNewHistogramWithEnum(self):
    histogram_with_enum = xml.dom.minidom.parseString("""
<histogram-configuration>
<enums>
  <enum name="MyEnumType">
    <summary>This is an example enum type</summary>
    <int value="1" label="FIRST_VALUE">This is the first value.</int>
    <int value="2" label="SECOND_VALUE">This is the second value.</int>
  </enum>
</enums>

<histograms>
 <histogram name="Test.Histogram.Enum" enum="MyEnumType"
    expires_after="2019-01-01">
  <owner>chrome-metrics-team@google.com</owner>
  <summary> This is a summary </summary>
 </histogram>
</histograms>
</histogram-configuration>
""")
    _, errors = extract_histograms.ExtractHistogramsFromDom(histogram_with_enum)
    self.assertFalse(errors)

  def testEnumWithDuplicateValues(self):
    bad_enum = ET.fromstring("""
<histogram-configuration>
<enums>
  <enum name="MyEnumType">
    <int value="1" label="FIRST_VALUE">This is the first value.</int>
    <int value="1" label="SECOND_VALUE">This is the second value.</int>
  </enum>
</enums>
</histogram-configuration>
""")
    _, errors = extract_histograms.ExtractEnumsFromXmlTree(bad_enum)
    self.assertTrue(errors)

  def testEnumWithDuplicateLabels(self):
    bad_enum = ET.fromstring("""
<histogram-configuration>
<enums>
  <enum name="MyEnumType">
    <int value="1" label="FIRST_VALUE">This is the first value.</int>
    <int value="2" label="FIRST_VALUE">This is the second value.</int>
  </enum>
</enums>
</histogram-configuration>
""")
    _, errors = extract_histograms.ExtractEnumsFromXmlTree(bad_enum)
    self.assertTrue(errors)

  def testNewHistogramWithUnits(self):
    histogram_with_units = ET.fromstring("""
<histogram-configuration>
<histograms>
 <histogram name="Test.Histogram" units="units" expires_after="2019-01-01">
  <owner>chrome-metrics-team@google.com</owner>
  <summary> This is a summary </summary>
 </histogram>
</histograms>
</histogram-configuration>
""")
    _, _, errors = extract_histograms.ExtractHistogramsFromXmlTree(
      histogram_with_units, {}
    )
    self.assertFalse(errors)

  def testNewHistogramWithEmptyOwnerTag(self):
    histogram_with_empty_owner_tag = ET.fromstring("""
<histogram-configuration>
<histograms>
 <histogram name="Test.Histogram" units="things" expires_after="2019-01-01">
  <owner></owner>
  <summary> This is a summary </summary>
 </histogram>
</histograms>
</histogram-configuration>
""")
    _, _, errors = extract_histograms.ExtractHistogramsFromXmlTree(
      histogram_with_empty_owner_tag, {}
    )
    self.assertTrue(errors)

  def testNewHistogramWithoutOwnerTag(self):
    histogram_without_owner_tag = ET.fromstring("""
<histogram-configuration>
<histograms>
 <histogram name="Test.Histogram" units="things" expires_after="2019-01-01">
  <summary> This is a summary </summary>
 </histogram>
</histograms>
</histogram-configuration>
""")
    _, _, errors = extract_histograms.ExtractHistogramsFromXmlTree(
      histogram_without_owner_tag, {}
    )
    self.assertTrue(errors)

  def testNewHistogramWithCommaSeparatedOwners(self):
    histogram_with_comma_separated_owners = ET.fromstring("""
<histogram-configuration>
<histograms>
 <histogram name="Test.Histogram" units="things" expires_after="2019-01-01">
  <owner>cait@chromium.org, paul@chromium.org</owner>
  <summary> This is a summary </summary>
 </histogram>
</histograms>
</histogram-configuration>
""")
    _, _, errors = extract_histograms.ExtractHistogramsFromXmlTree(
      histogram_with_comma_separated_owners, {}
    )
    self.assertTrue(errors)

  def testNewHistogramWithInvalidOwner(self):
    histogram_with_invalid_owner = ET.fromstring("""
<histogram-configuration>
<histograms>
 <histogram name="Test.Histogram" units="things" expires_after="2019-01-01">
  <owner>sarah</owner>
  <summary> This is a summary </summary>
 </histogram>
</histograms>
</histogram-configuration>
""")
    _, _, errors = extract_histograms.ExtractHistogramsFromXmlTree(
      histogram_with_invalid_owner, {}
    )
    self.assertTrue(errors)

  def testHistogramWithEscapeCharacters(self):
    histogram_with_owner_placeholder = ET.fromstring("""
<histogram-configuration>
<histograms>
 <histogram name="Test.Histogram" units="things" expires_after="2019-01-01">
  <owner>histogram_owner@google.com</owner>
  <summary>This is a summary with &amp; and &quot; and &apos;</summary>
 </histogram>
</histograms>
</histogram-configuration>
""")
    hists, _, errors = extract_histograms.ExtractHistogramsFromXmlTree(
      histogram_with_owner_placeholder, {}
    )
    self.assertFalse(errors)
    self.assertIn('Test.Histogram', hists)
    self.assertIn('description', hists['Test.Histogram'])
    self.assertEqual(
      'This is a summary with & and " and \'',
      hists['Test.Histogram']['description'],
    )

  @parameterized.expand(
    [
      ('InlineTokens', TEST_HISTOGRAM_WITH_TOKENS),
      ('InlineTokenAndOutOfLineVariants', TEST_HISTOGRAM_WITH_VARIANTS),
      ('ImplicitAndOutOfLineVariants', TEST_HISTOGRAM_WITH_IMPLICIT_VARIANTS),
      ('MixedVariants', TEST_HISTOGRAM_WITH_MIXED_VARIANTS),
    ]
  )
  def testUpdateNameWithTokens(self, _, input_xml):
    histogram_with_token = ET.fromstring(input_xml)
    histograms_dict, tokens_dict, _ = (
      extract_histograms.ExtractHistogramsFromXmlTree(histogram_with_token, {})
    )
    histograms_dict, _ = extract_histograms._UpdateHistogramsWithTokens(
      histograms_dict, tokens_dict
    )
    self.assertIn('HistogramName.green.medium', histograms_dict)
    self.assertIn('HistogramName.green.large', histograms_dict)
    self.assertIn('HistogramName.green', histograms_dict)
    self.assertNotIn('HistogramName.{Color}{Size}', histograms_dict)

    # Make sure generated histograms do not have tokens.
    self.assertNotIn('tokens', histograms_dict['HistogramName.green.large'])

  @parameterized.expand(
    [
      ('InlineTokens', TEST_HISTOGRAM_WITH_TOKENS),
      ('InlineTokenAndOutOfLineVariants', TEST_HISTOGRAM_WITH_VARIANTS),
      ('ImplicitAndOutOfLineVariants', TEST_HISTOGRAM_WITH_IMPLICIT_VARIANTS),
      ('MixedVariants', TEST_HISTOGRAM_WITH_MIXED_VARIANTS),
    ]
  )
  def testUpdateSummaryWithTokens(self, _, input_xml):
    histogram_with_token = ET.fromstring(input_xml)
    histograms_dict, tokens_dict, _ = (
      extract_histograms.ExtractHistogramsFromXmlTree(histogram_with_token, {})
    )
    histograms_dict, _ = extract_histograms._UpdateHistogramsWithTokens(
      histograms_dict, tokens_dict
    )
    # Use the variant's name to format the summary when the variant's summary
    # attribute is omitted.
    self.assertEqual(
      'This is a histogram for button of green color and medium size.',
      histograms_dict['HistogramName.green.medium']['description'],
    )
    self.assertEqual(
      'This is a histogram for button of green color and large size.',
      histograms_dict['HistogramName.green.large']['description'],
    )
    self.assertEqual(
      'This is a histogram for button of green color and all size.',
      histograms_dict['HistogramName.green']['description'],
    )

  @parameterized.expand(
    [
      ('InlineTokens', TEST_HISTOGRAM_WITH_TOKENS),
      ('InlineTokenAndOutOfLineVariants', TEST_HISTOGRAM_WITH_VARIANTS),
      ('ImplicitAndOutOfLineVariants', TEST_HISTOGRAM_WITH_IMPLICIT_VARIANTS),
      ('MixedVariants', TEST_HISTOGRAM_WITH_MIXED_VARIANTS),
    ]
  )
  def testUpdateWithTokenOwner(self, _, input_xml):
    histogram_with_token = ET.fromstring(input_xml)
    histograms_dict, tokens_dict, _ = (
      extract_histograms.ExtractHistogramsFromXmlTree(histogram_with_token, {})
    )
    histograms_dict, _ = extract_histograms._UpdateHistogramsWithTokens(
      histograms_dict, tokens_dict
    )

    self.assertEqual(
      ['green@chromium.org'],
      histograms_dict['HistogramName.green.medium']['owners'],
    )
    self.assertEqual(
      ['green@chromium.org'],
      histograms_dict['HistogramName.green.large']['owners'],
    )
    self.assertEqual(
      ['green@chromium.org'], histograms_dict['HistogramName.green']['owners']
    )

  @parameterized.expand(
    [
      ('InlineTokens', TEST_HISTOGRAM_TOKENS_DUPLICATE),
      ('InlineTokenAndOutOfLineVariants', TEST_HISTOGRAM_VARIANTS_DUPLICATE),
    ]
  )
  def testUpdateNameDuplicateVariant(self, _, input_xml):
    """Tests that if duplicate names are generated due to multiple tokens
    having the same variant and empty string variant, an error is reported."""
    histogram_with_duplicate_variant = ET.fromstring(input_xml)
    histograms_dict, tokens_dict, _ = (
      extract_histograms.ExtractHistogramsFromXmlTree(
        histogram_with_duplicate_variant, {}
      )
    )
    _, errors = extract_histograms._UpdateHistogramsWithTokens(
      histograms_dict, tokens_dict
    )
    self.assertTrue(errors)

  def testVariantsNotExists(self):
    histogram_without_corresponding_variants = ET.fromstring("""
<histogram-configuration>
<histograms>
<histogram name="Histogram{Color}{SizeNone}" units="things"
    expires_after="2017-10-16">
  <owner>me@chromium.org</owner>
  <summary>
    This is a histogram for button of {Color} color and {SizeNone} size.
  </summary>
  <token key="Color">
    <variant name="" summary="all"/>
    <variant name=".red" summary="red"/>
    <variant name=".green" summary="green"/>
  </token>
  <token key="SizeNone" variants="HistogramNameSize"/>
</histogram>
</histograms>
</histogram-configuration>
""")
    _, _, errors = extract_histograms.ExtractHistogramsFromXmlTree(
      histogram_without_corresponding_variants, {}
    )
    self.assertTrue(errors)

  def testExtractImprovementDirection(self):
    histogram_name = 'Histogram.With.InterpretationTag'
    config = """
<histogram-configuration>

<histograms>

<histogram name="{histogram_name}" expires_after="M100" units="units">
  <owner>owner@chromium.org</owner>
  {improvement_tag}
  <summary>The improvement tag says a higher value is good!</summary>
</histogram>

</histograms>

</histogram-configuration>"""

    improvement_tag_good = '<improvement direction="HIGHER_IS_BETTER"/>'
    improvement_tag_bad = '<improvement>HIGHER_IS_BETTER</improvement>'

    config_good = config.format(
      histogram_name=histogram_name, improvement_tag=improvement_tag_good
    )
    config_bad = config.format(
      histogram_name=histogram_name, improvement_tag=improvement_tag_bad
    )

    histograms_dict, errors = extract_histograms.ExtractHistogramsFromDom(
      xml.dom.minidom.parseString(config_good)
    )
    self.assertFalse(errors)
    self.assertIn(histogram_name, histograms_dict)
    self.assertIn('improvement', histograms_dict[histogram_name])
    self.assertEqual(
      histogram_configuration_model.IMPROVEMENT_DIRECTION_HIGHER_IS_BETTER,
      histograms_dict[histogram_name]['improvement'],
    )

    histograms_dict, errors = extract_histograms.ExtractHistogramsFromDom(
      xml.dom.minidom.parseString(config_bad)
    )
    self.assertTrue(errors)
    self.assertNotIn('improvement', histograms_dict[histogram_name])

  def _ExtractTokenHistogram(
    self,
    name: str,
    summary: str,
    token_key: str,
    variants: list[tuple[str, str]],
  ) -> tuple[
    dict[str, extract_histograms.HistogramDict],
    extract_histograms.ExtractionErrors,
  ]:
    variant_tags = '\n    '.join(
      f'<variant name="{v_name}" summary="{v_summary}"/>'
      for v_name, v_summary in variants
    )
    tree = ET.fromstring(f"""
<histogram-configuration>
<histograms>
<histogram name="{name}" units="ms" expires_after="M150">
  <owner>owner@chromium.org</owner>
  <summary>{summary}</summary>
  <token key="{token_key}">
    {variant_tags}
  </token>
</histogram>
</histograms>
</histogram-configuration>
""")
    return extract_histograms.ExtractHistogramsFromXmlET(tree)

  def testTokenSummaryEscapedBraces(self):
    histograms_dict, errors = self._ExtractTokenHistogram(
      'Test.{Token}',
      'Uses {{literal}} braces alongside {Token}.',
      'Token',
      [('One', 'first')],
    )
    self.assertFalse(errors)
    self.assertEqual(
      histograms_dict['Test.One']['description'],
      'Uses {literal} braces alongside first.',
    )

  def testTokenSummaryRejectsFormatExpressions(self):
    for case_name, bad_placeholder in (
      ('attribute_traversal', '{Tok.__class__}'),
      ('format_spec_padding', '{Tok:9999999999}'),
    ):
      with self.subTest(case=case_name):
        histograms_dict, errors = self._ExtractTokenHistogram(
          'Test.{Tok}',
          f'Unsafe {bad_placeholder} summary.',
          'Tok',
          [('One', 'one')],
        )
        self.assertTrue(errors)
        self.assertIn(bad_placeholder[1:-1], errors[0])
        self.assertNotIn('Test.One', histograms_dict)

  def testAllDigitTokenKeyExpandsCleanly(self):
    histograms_dict, errors = self._ExtractTokenHistogram(
      'Foo.{0}', 'Value for {0}.', '0', [('Bar', 'bar')]
    )
    self.assertFalse(errors)
    self.assertIn('Foo.Bar', histograms_dict)
    self.assertEqual(
      histograms_dict['Foo.Bar']['description'], 'Value for bar.'
    )

  def testUnmatchedBracesReportErrorsWithoutRaising(self):
    cases = [
      (
        'histogram_name',
        'Foo.{Tok}.{Unclosed',
        'Summary for {Tok}.',
        'Could not format histogram name',
      ),
      (
        'summary',
        'Foo.{Tok}',
        'Unmatched { in {Tok}.',
        'Could not format summary text',
      ),
    ]
    for location, name, summary, expected_error in cases:
      with self.subTest(location=location):
        histograms_dict, errors = self._ExtractTokenHistogram(
          name, summary, 'Tok', [('A', 'a'), ('B', 'b')]
        )
        self.assertEqual(len(errors), 1)
        self.assertIn(expected_error, errors[0])
        self.assertIn("Single '{'", errors[0])
        self.assertEqual(histograms_dict, {})


class ExpandTokenPlaceholdersTest(unittest.TestCase):
  def testValidInputs(self):
    cases = [
      ('plain_text', 'No placeholders here.', {}, 'No placeholders here.'),
      (
        'escaped_braces',
        'Uses {{literal}} with {Tok}.',
        {'Tok': 'val'},
        'Uses {literal} with val.',
      ),
      ('triple_braces', '{{{Tok}}}', {'Tok': 'val'}, '{val}'),
      ('numeric_key', 'Foo.{0}', {'0': 'bar'}, 'Foo.bar'),
    ]
    for case_name, text, pairings, expected in cases:
      with self.subTest(case=case_name):
        self.assertEqual(
          extract_histograms.ExpandTokenPlaceholders(text, pairings), expected
        )

  def testKeyErrors(self):
    cases = [
      ('attribute_traversal', '{Tok.__class__}'),
      ('width_specifier', '{Tok:9999999999}'),
      ('unknown_key', '{Unknown}'),
      ('empty_placeholder', '{}'),
    ]
    for case_name, text in cases:
      with self.subTest(case=case_name):
        with self.assertRaises(KeyError):
          extract_histograms.ExpandTokenPlaceholders(text, {'Tok': 'val'})

  def testValueErrors(self):
    cases = [
      ('unclosed_brace', '{Tok'),
      ('unmatched_close_brace', 'Tok}'),
      ('nested_braces', '{a{b}}'),
    ]
    for case_name, text in cases:
      with self.subTest(case=case_name):
        with self.assertRaises(ValueError):
          extract_histograms.ExpandTokenPlaceholders(text, {'Tok': 'val'})


if __name__ == '__main__':
  logging.basicConfig(level=logging.ERROR + 1)
  unittest.main()
