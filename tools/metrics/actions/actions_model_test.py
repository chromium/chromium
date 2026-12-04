# Copyright 2020 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

from parameterized import parameterized  # type: ignore
import unittest
import xml.dom.minidom

import setup_modules  # pylint: disable=unused-import


import chromium_src.tools.metrics.actions.actions_model as actions_model

PRETTY_XML = """
<actions>

<action name="Action1">
  <owner>owner@chromium.org</owner>
  <description>Description1</description>
</action>

<action name="Action2" not_user_triggered="true">
  <owner>owner@chromium.org</owner>
  <description>Description2</description>
</action>

<action name="Action3">
  <owner>owner@chromium.org</owner>
  <owner>owner2@chromium.org</owner>
  <description>Description3</description>
</action>

<action-suffix separator="." ordering="suffix">
  <suffix name="AppMenu" label="Users opened a new incognito tab by app menu"/>
  <suffix name="LongTapMenu"
      label="Users opened a new incognito tab by long tap menu"/>
</action-suffix>

<action-suffix separator="." ordering="suffix">
  <suffix name="LongTapMenu" label="Users closed a tab by long tap menu"/>
  <affected-action name="AnAction"/>
  <affected-action name="MobileMenuCloseTab"/>
</action-suffix>

</actions>
""".strip()

XML_WITH_WRONG_INDENT = """
<actions>

  <action name="Action1">
    <owner>owner@chromium.org</owner>
    <description>Description1</description>
  </action>

<action name="Action2" not_user_triggered="true">
    <owner>owner@chromium.org</owner>
    <description>Description2</description>
</action>

<action name="Action3">
<owner>owner@chromium.org</owner>
<owner>owner2@chromium.org</owner>
<description>Description3</description>
</action>

  <action-suffix separator="." ordering="suffix">
  <suffix name="AppMenu" label="Users opened a new incognito tab by app menu"/>
    <suffix name="LongTapMenu"
        label="Users opened a new incognito tab by long tap menu"/>
  </action-suffix>

  <action-suffix separator="." ordering="suffix">
    <suffix name="LongTapMenu" label="Users closed a tab by long tap menu"/>
    <affected-action name="AnAction"/>
    <affected-action name="MobileMenuCloseTab"/>
  </action-suffix>

</actions>
""".strip()

XML_WITH_WRONG_SINGLELINE = """
<actions>

<action name="Action1">
  <owner>
    owner@chromium.org
  </owner>
  <description>Description1</description>
</action>

<action name="Action2" not_user_triggered="true">
  <owner>
    owner@chromium.org
  </owner>
  <description>Description2</description>
</action>

<action name="Action3">
  <owner>owner@chromium.org</owner>
  <owner>owner2@chromium.org</owner>
  <description>
    Description3
  </description>
</action>

<action-suffix separator="." ordering="suffix">
  <suffix name="AppMenu" label="Users opened a new incognito tab by app menu"/>
  <suffix name="LongTapMenu"
      label="Users opened a new incognito tab by long tap menu"/>
</action-suffix>

<action-suffix separator="." ordering="suffix">
  <suffix name="LongTapMenu" label="Users closed a tab by long tap menu"/>
  <affected-action name="AnAction"/>
  <affected-action name="MobileMenuCloseTab"/>
</action-suffix>

</actions>
""".strip()

XML_WITH_WRONG_LINE_BREAK = """
<actions>
<action name="Action1">
  <owner>owner@chromium.org</owner>
  <description>Description1</description>
</action>

<action name="Action2" not_user_triggered="true">
  <owner>owner@chromium.org</owner>
  <description>Description2</description>
</action>
<action name="Action3">
  <owner>owner@chromium.org</owner>

  <owner>owner2@chromium.org</owner>
  <description>Description3</description>
</action>

<action-suffix separator="." ordering="suffix">
  <suffix name="AppMenu" label="Users opened a new incognito tab by app menu"/>
  <suffix name="LongTapMenu"
      label="Users opened a new incognito tab by long tap menu"/>
</action-suffix>

<action-suffix separator="." ordering="suffix">
  <suffix name="LongTapMenu"
      label="Users closed a tab by long tap menu"/>
  <affected-action name="AnAction"/>
  <affected-action name="MobileMenuCloseTab"/>
</action-suffix>
</actions>
""".strip()

XML_WITH_WRONG_ORDER = """
<actions>

<action name="Action2" not_user_triggered="true">
  <owner>owner@chromium.org</owner>
  <description>Description2</description>
</action>

<action name="Action1">
  <owner>owner@chromium.org</owner>
  <description>Description1</description>
</action>

<action name="Action3">
  <owner>owner@chromium.org</owner>
  <owner>owner2@chromium.org</owner>
  <description>Description3</description>
</action>

<action-suffix separator="." ordering="suffix">
  <suffix name="LongTapMenu"
      label="Users opened a new incognito tab by long tap menu"/>
  <suffix name="AppMenu" label="Users opened a new incognito tab by app menu"/>
</action-suffix>

<action-suffix separator="." ordering="suffix">
  <suffix name="LongTapMenu" label="Users closed a tab by long tap menu"/>
  <affected-action name="MobileMenuCloseTab"/>
  <affected-action name="AnAction"/>
</action-suffix>

</actions>
""".strip()

XML_WITH_WRONG_CHILDREN_ORDER = """
<actions>

<action name="Action1">
  <description>Description1</description>
  <owner>owner@chromium.org</owner>
</action>

<action name="Action2" not_user_triggered="true">
  <description>Description2</description>
  <owner>owner@chromium.org</owner>
</action>

<action name="Action3">
  <owner>owner@chromium.org</owner>
  <description>Description3</description>
  <owner>owner2@chromium.org</owner>
</action>

<action-suffix separator="." ordering="suffix">
  <suffix name="AppMenu" label="Users opened a new incognito tab by app menu"/>
  <suffix name="LongTapMenu"
      label="Users opened a new incognito tab by long tap menu"/>
</action-suffix>

<action-suffix separator="." ordering="suffix">
  <affected-action name="AnAction"/>
  <affected-action name="MobileMenuCloseTab"/>
  <suffix name="LongTapMenu" label="Users closed a tab by long tap menu"/>
</action-suffix>

</actions>
""".strip()

XML_WITH_WRONG_ATTRIBUTE_ORDER = """
<actions>

<action name="Action1">
  <owner>owner@chromium.org</owner>
  <description>Description1</description>
</action>

<action not_user_triggered="true" name="Action2">
  <owner>owner@chromium.org</owner>
  <description>Description2</description>
</action>

<action name="Action3">
  <owner>owner@chromium.org</owner>
  <owner>owner2@chromium.org</owner>
  <description>Description3</description>
</action>

<action-suffix ordering="suffix" separator=".">
  <suffix name="AppMenu" label="Users opened a new incognito tab by app menu"/>
  <suffix name="LongTapMenu"
      label="Users opened a new incognito tab by long tap menu"/>
</action-suffix>

<action-suffix separator="." ordering="suffix">
  <suffix label="Users closed a tab by long tap menu" name="LongTapMenu"/>
  <affected-action name="AnAction"/>
  <affected-action name="MobileMenuCloseTab"/>
</action-suffix>

</actions>
""".strip()

PRETTY_PATTERNED_XML = """
<actions>

<variants name="SurfaceType">
  <variant name="" summary="base"/>
  <variant name=".Desktop" summary="desktop"/>
</variants>

<action name="PatternedAction{Surface}{Mode}">
  <owner>owner@chromium.org</owner>
  <description>Patterned action description.</description>
  <token key="Surface" variants="SurfaceType"/>
  <token key="Mode">
    <variant name="" summary="default"/>
    <variant name=".Fast" summary="fast"/>
  </token>
</action>

</actions>
""".strip()


class ActionXmlTest(unittest.TestCase):
  def __init__(self, *args, **kwargs):
    super(ActionXmlTest, self).__init__(*args, **kwargs)
    self.maxDiff = None

  @parameterized.expand(
    [
      # Test prettify already pretty XML to verify the pretty-printed version
      # is the same.
      ('AlreadyPrettyXml', PRETTY_XML, PRETTY_XML),
      ('AlreadyPrettyPatternedXml', PRETTY_PATTERNED_XML, PRETTY_PATTERNED_XML),
      ('Indent', XML_WITH_WRONG_INDENT, PRETTY_XML),
      ('SingleLine', XML_WITH_WRONG_SINGLELINE, PRETTY_XML),
      ('LineBreak', XML_WITH_WRONG_LINE_BREAK, PRETTY_XML),
      ('Order', XML_WITH_WRONG_ORDER, PRETTY_XML),
      # The children of <action> should be sorted in the order of
      # <owner> and <description>
      ('ChildrenOrder', XML_WITH_WRONG_CHILDREN_ORDER, PRETTY_XML),
    ]
  )
  def testPrettify(self, _, input_xml, expected_xml):
    result = actions_model.PrettifyTree(xml.dom.minidom.parseString(input_xml))
    self.assertMultiLineEqual(result.strip(), expected_xml)

  @parameterized.expand(
    [
      ('BadAttributeBoolean', PRETTY_XML, 'true', 'hello', 'hello'),
      (
        'BadAttributeBooleanWithNewline',
        PRETTY_XML,
        'not_user_triggered="true"',
        'not_user_triggered="true&#10;"',
        'true\n',
      ),
      ('BadActionNameWithSpace', PRETTY_XML, 'Action1', 'Action 1', 'Action 1'),
      (
        'BadActionNameWithNewline',
        PRETTY_XML,
        'Action1',
        'Action1&#10;',
        'Action1\n',
      ),
      (
        'BadActionNameWithDottedToken',
        PRETTY_XML,
        'Action1',
        'Action{Token.__doc__}',
        'Action{Token.__doc__}',
      ),
      (
        'BadActionNameWithUnbalancedBrace',
        PRETTY_XML,
        'Action1',
        'Action{Token',
        'Action{Token',
      ),
      (
        'BadVariantsNameWithSpace',
        PRETTY_PATTERNED_XML,
        'name="SurfaceType"',
        'name="Surface Type"',
        'Surface Type',
      ),
      (
        'BadVariantsNameWithNewline',
        PRETTY_PATTERNED_XML,
        'name="SurfaceType"',
        'name="SurfaceType&#10;"',
        'SurfaceType\n',
      ),
      (
        'BadVariantNameWithSpace',
        PRETTY_PATTERNED_XML,
        '.Desktop',
        '.Desk top',
        '.Desk top',
      ),
      (
        'BadVariantNameWithNewline',
        PRETTY_PATTERNED_XML,
        '.Desktop',
        '.Desktop&#10;',
        '.Desktop\n',
      ),
      (
        'BadTokenKeyWithDot',
        PRETTY_PATTERNED_XML,
        'key="Surface"',
        'key="Token.Key"',
        'Token.Key',
      ),
      (
        'BadTokenKeyWithSpace',
        PRETTY_PATTERNED_XML,
        'key="Surface"',
        'key="Bad Key"',
        'Bad Key',
      ),
      (
        'BadTokenKeyWithNewline',
        PRETTY_PATTERNED_XML,
        'key="Surface"',
        'key="Surface&#10;"',
        'Surface\n',
      ),
      (
        'EmptyTokenKey',
        PRETTY_PATTERNED_XML,
        'key="Surface"',
        'key=""',
        'key ""',
      ),
      (
        'EmptyActionName',
        PRETTY_XML,
        'name="Action1"',
        'name=""',
        'name ""',
      ),
      (
        'EmptyVariantsName',
        PRETTY_PATTERNED_XML,
        'name="SurfaceType"',
        'name=""',
        'name ""',
      ),
      (
        'BadActionNameWithEmptyPlaceholder',
        PRETTY_XML,
        'Action1',
        'Action{}',
        'Action{}',
      ),
      (
        'BadActionNameWithFormatSpec',
        PRETTY_XML,
        'Action1',
        'Action{Token:10}',
        'Action{Token:10}',
      ),
      (
        'BadTokenVariantsWithSpace',
        PRETTY_PATTERNED_XML,
        'variants="SurfaceType"',
        'variants="Surface Type"',
        'Surface Type',
      ),
      (
        'BadTokenVariantsWithNewline',
        PRETTY_PATTERNED_XML,
        'variants="SurfaceType"',
        'variants="SurfaceType&#10;"',
        'SurfaceType\n',
      ),
      ('BadSuffixNameWithSpace', PRETTY_XML, 'AppMenu', 'App Menu', 'App Menu'),
      ('BadSuffixNameWithSlash', PRETTY_XML, 'AppMenu', 'App/Menu', 'App/Menu'),
      (
        'BadSuffixNameWithNewline',
        PRETTY_XML,
        'AppMenu',
        'AppMenu&#10;',
        'AppMenu\n',
      ),
      (
        'BadAffectedActionNameWithSpace',
        PRETTY_XML,
        'AnAction',
        'An Action',
        'An Action',
      ),
      (
        'BadAffectedActionNameWithSlash',
        PRETTY_XML,
        'AnAction',
        'An/Action',
        'An/Action',
      ),
      (
        'BadAffectedActionNameWithNewline',
        PRETTY_XML,
        'AnAction',
        'AnAction&#10;',
        'AnAction\n',
      ),
      ('SuffixWithBadSeparator', PRETTY_XML, '.', '-', '-'),
      (
        'SuffixWithNewlineSeparator',
        PRETTY_XML,
        'separator="."',
        'separator=".&#10;"',
        '.\n',
      ),
      (
        'BadOrdering_IllegalWord',
        PRETTY_XML,
        'ordering="suffix"',
        'ordering="hello"',
        'hello',
      ),
      (
        'BadOrderingWithNewline',
        PRETTY_XML,
        'ordering="suffix"',
        'ordering="suffix&#10;"',
        'suffix\n',
      ),
    ]
  )
  def testRegex(
    self, _, pretty_input_xml, original_string, bad_string, error_string
  ):
    BAD_XML = pretty_input_xml.replace(original_string, bad_string)
    with self.assertRaises(ValueError) as context:
      actions_model.PrettifyTree(xml.dom.minidom.parseString(BAD_XML))
    self.assertIn(error_string, str(context.exception))
    self.assertIn('does not match regex', str(context.exception))


if __name__ == '__main__':
  unittest.main()
