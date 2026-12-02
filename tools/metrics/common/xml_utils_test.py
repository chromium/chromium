# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import unittest
import xml.dom.minidom
import xml.etree.ElementTree as ET

import setup_modules  # pylint: disable=unused-import

import chromium_src.tools.metrics.common.xml_utils as xml_utils


class XmlUtilsTest(unittest.TestCase):
  def testNormalizeStringCollapsesWhitespaceWithoutUnescaping(self) -> None:
    self.assertEqual(xml_utils.NormalizeString('\n\n  a \t\n b  '), 'a b')
    self.assertEqual(
      xml_utils.NormalizeString('Foo&#10;Bar &quot;baz&quot; &gt; qux'),
      'Foo&#10;Bar &quot;baz&quot; &gt; qux',
    )

  def testNormalizeAllAttributeValuesDoesNotDoubleUnescape(self) -> None:
    xml_str = (
      '<histogram-configuration>'
      '<histogram name="Foo&amp;#10;Bar&amp;#x0a;Baz"'
      ' summary="a &gt; b &quot;c&quot; &amp;quot;d&amp;quot;"/>'
      '<histogram name="Multi&#10;Line  Name"/>'
      '</histogram-configuration>'
    )
    et_root = xml_utils.NormalizeAllAttributeValues(ET.fromstring(xml_str))
    dom_doc = xml.dom.minidom.parseString(xml_str)
    xml_utils.NormalizeAllAttributeValues(dom_doc)

    parsed_cases = (
      (
        'et',
        [
          (h.get('name', ''), h.get('summary', ''))
          for h in et_root.iter('histogram')
        ],
      ),
      (
        'minidom',
        [
          (h.getAttribute('name'), h.getAttribute('summary'))
          for h in dom_doc.getElementsByTagName('histogram')
        ],
      ),
    )
    for parser_name, histograms in parsed_cases:
      with self.subTest(parser=parser_name):
        # Double-escaped entities must stay literal, not decode a second time.
        self.assertEqual(histograms[0][0], 'Foo&#10;Bar&#x0a;Baz')
        self.assertNotIn('\n', histograms[0][0])
        self.assertEqual(histograms[0][1], 'a > b "c" &quot;d&quot;')
        # Raw whitespace / XML-decoded newline collapses to a single space.
        self.assertEqual(histograms[1][0], 'Multi Line Name')

  def testGetTextFromChildNodes(self) -> None:
    summary_template = (
      '<summary>\n'
      '  UI&gt;Browser &amp; &quot;quoted&quot; &apos;apos&apos;\n'
      '  literal &amp;#10; entity.\n\n'
      '{comment}'
      '  Second <b title="x&#10;y &quot;q&quot;">'
      'a &lt; b &gt; c &amp; d &amp;#10; &amp;#x0a; &amp;quot; &amp;lt;'
      ' &amp;copy;</b> paragraph.\n'
      '</summary>'
    )
    expected = (
      'UI>Browser & "quoted" \'apos\' literal &#10; entity.\n\n'
      'Second<b title="x y "q"">a < b > c & d &#10; &#x0a; &quot; &lt;'
      ' &copy;</b>paragraph.'
    )
    minidom_root = xml.dom.minidom.parseString(
      summary_template.format(comment='  <!-- comment -->\n\n')
    ).documentElement
    assert minidom_root is not None
    for parser_name, node in (
      ('et', ET.fromstring(summary_template.format(comment=''))),
      ('minidom', minidom_root),
    ):
      with self.subTest(parser=parser_name):
        self.assertEqual(xml_utils.GetTextFromChildNodes(node), expected)

  def testGetTextFromChildNodesETWithComments(self) -> None:
    parser = ET.XMLParser(target=ET.TreeBuilder(insert_comments=True))
    node = ET.fromstring(
      '<summary>\n'
      '  First paragraph.\n\n'
      '  <!-- comment -->\n\n'
      '  Second paragraph.\n'
      '</summary>',
      parser=parser,
    )
    text = xml_utils.GetTextFromChildNodes(node)
    self.assertNotIn('comment', text)
    self.assertIn('First paragraph.', text)
    self.assertIn('Second paragraph.', text)


if __name__ == '__main__':
  unittest.main()
