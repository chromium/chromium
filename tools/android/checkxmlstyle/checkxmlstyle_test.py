#!/usr/bin/env python3
# Copyright 2017 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import pathlib
import sys
import tempfile
import unittest
import unittest.mock

import checkxmlstyle
import helpers

sys.path.append(
  os.path.dirname(
    os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
  )
)
from PRESUBMIT_test_mocks import MockFile, MockInputApi, MockOutputApi


class IncludedFilesTest(unittest.TestCase):
  def testFileIncluded(self):
    lines = []
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('chrome/java/res_test/test.xml', lines),
      MockFile('ui/test/java/res/test.xml', lines),
      MockFile('content/java/res_test/test.xml', lines),
      MockFile('components/test/java/res_test/test.xml', lines),
    ]
    self.assertEqual(4, len(list(checkxmlstyle.IncludedFiles(mock_input_api))))

  def testFileExcluded(self):
    lines = []
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('chrome/res_test/test.xml', lines),
      MockFile('ui/test/test.xml', lines),
      MockFile('content/java/res.xml', lines),
      MockFile('components/java/test.xml', lines),
      MockFile('test/java/res/test.xml', lines),
    ]
    self.assertEqual(0, len(list(checkxmlstyle.IncludedFiles(mock_input_api))))


class ColorFormatTest(unittest.TestCase):
  def testColorFormatIgnoredFile(self):
    lines = [
      '<color name="color1">#61000000</color>',
      '<color name="color2">#FFFFFF</color>',
      '<color name="color3">#CCC</color>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/test.java', lines)]
    errors = checkxmlstyle._CheckColorFormat(mock_input_api, MockOutputApi())
    self.assertEqual(0, len(errors))

  def testColorFormatTooShort(self):
    lines = [
      '<color name="color1">#61000000</color>',
      '<color name="color2">#FFFFFF</color>',
      '<color name="color3">#CCC</color>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/test.xml', lines)]
    errors = checkxmlstyle._CheckColorFormat(mock_input_api, MockOutputApi())
    self.assertEqual(1, len(errors))
    self.assertEqual(1, len(errors[0].items))
    self.assertEqual(
      '  chrome/java/res_test/test.xml:3', errors[0].items[0].splitlines()[0]
    )

  def testColorInvalidAlphaValue(self):
    lines = [
      '<color name="color1">#61000000</color>',
      '<color name="color2">#FEFFFFFF</color>',
      '<color name="color3">#FFCCCCCC</color>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/test.xml', lines)]
    errors = checkxmlstyle._CheckColorFormat(mock_input_api, MockOutputApi())
    self.assertEqual(1, len(errors))
    self.assertEqual(1, len(errors[0].items))
    self.assertEqual(
      '  chrome/java/res_test/test.xml:3', errors[0].items[0].splitlines()[0]
    )

  def testColorFormatLowerCase(self):
    lines = [
      '<color name="color1">#61000000</color>',
      '<color name="color2">#EFFFFFFF</color>',
      '<color name="color3">#CcCcCC</color>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/test.xml', lines)]
    errors = checkxmlstyle._CheckColorFormat(mock_input_api, MockOutputApi())
    self.assertEqual(1, len(errors))
    self.assertEqual(1, len(errors[0].items))
    self.assertEqual(
      '  chrome/java/res_test/test.xml:3', errors[0].items[0].splitlines()[0]
    )


class ColorReferencesTest(unittest.TestCase):
  def testVectorDrawbleIgnored(self):
    lines = [
      '<vector',
      'tools:targetApi="21"',
      'android:fillColor="#CCCCCC">',
      '</vector>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/test.xml', lines)]
    result = checkxmlstyle._CheckColorReferences(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(1, len(result))
    self.assertEqual(result[0].type, 'warning')

  def testInvalidReference(self):
    lines = ['<TextView', 'android:textColor="#FFFFFF" />']
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/test.xml', lines)]
    errors = checkxmlstyle._CheckColorReferences(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(1, len(errors))
    self.assertEqual(1, len(errors[0].items))
    self.assertEqual(
      '  chrome/java/res_test/test.xml:2', errors[0].items[0].splitlines()[0]
    )

  def testValidReference(self):
    lines = ['<TextView', 'android:textColor="@color/color1" />']
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/test.xml', lines)]
    errors = checkxmlstyle._CheckColorReferences(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(0, len(errors))

  def testValidReferenceInColorResources(self):
    lines = ['<color name="color1">#61000000</color>']
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile(helpers.COLOR_PALETTE_RELATIVE_PATH, lines)
    ]
    errors = checkxmlstyle._CheckColorReferences(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(0, len(errors))

  def testReferenceInSemanticColors(self):
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile(
        helpers.COLOR_PALETTE_PATH,
        ['<resources><color name="a">#f0f0f0</color></resources>'],
      ),
      MockFile(
        'ui/android/java/res/values/semantic_colors_non_adaptive.xml',
        [
          '<resources>',
          '<color name="b">@color/hello</color>',
          '<color name="c">@color/a</color>',
          '</resources>',
        ],
      ),
      MockFile(
        'ui/android/java/res/values/semantic_colors_adaptive.xml',
        ['<color name="c">@color/a</color>'],
      ),
    ]
    errors = checkxmlstyle._CheckSemanticColorsReferences(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(1, len(errors))

  def testReferenceInColorPalette(self):
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile(
        helpers.COLOR_PALETTE_PATH,
        ['<resources><color name="foo">#f0f0f0</color></resources>'],
      ),
      MockFile(
        'ui/android/java/res/values/semantic_colors_adaptive.xml',
        ['<color name="b">@color/foo</color>'],
      ),
      MockFile(
        'ui/android/java/res/values/colors.xml',
        [
          '<color name="c">@color/b</color>',
          '<color name="d">@color/b</color>',
          '<color name="e">@color/foo</color>',
        ],
      ),
    ]
    warnings = checkxmlstyle._CheckColorPaletteReferences(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(1, len(warnings))

  def testValidReferenceInNonAdaptive(self):
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile(
        helpers.COLOR_PALETTE_PATH,
        ['<resources><color name="a">#f0f0f0</color></resources>'],
      ),
      MockFile(
        'ui/android/java/res/values/semantic_colors_non_adaptive.xml',
        [
          '<resources>',
          '<color name="b">@color/a</color>',
          '<color name="c">@color/b</color>',
          '</resources>',
        ],
      ),
    ]
    errors = checkxmlstyle._CheckSemanticColorsReferences(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(0, len(errors))


class DuplicateColorsTest(unittest.TestCase):
  def testFailure(self):
    lines = [
      '<color name="color1">#61000000</color>',
      '<color name="color2">#61000000</color>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile(helpers.COLOR_PALETTE_RELATIVE_PATH, lines)
    ]
    errors = checkxmlstyle._CheckDuplicateColors(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(1, len(errors))
    self.assertEqual(2, len(errors[0].items))
    self.assertEqual(
      '  %s:1' % helpers.COLOR_PALETTE_RELATIVE_PATH,
      errors[0].items[0].splitlines()[0],
    )
    self.assertEqual(
      '  %s:2' % helpers.COLOR_PALETTE_RELATIVE_PATH,
      errors[0].items[1].splitlines()[0],
    )

  def testSuccess(self):
    lines = [
      '<color name="color1">#61000000</color>',
      '<color name="color1">#FFFFFF</color>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/colors.xml', lines)]
    errors = checkxmlstyle._CheckDuplicateColors(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(0, len(errors))


class NonDynamicColorsTest(unittest.TestCase):
  class MockColorStateListSet:
    def get(self):
      return {'color_state_list'}

  def testFailure(self):
    lines = [
      'app:tint="@color/tint_color" />',
      'android:background="@color/bg_color"',
      '<color name="fake_semantic_color">@color/palettele_color</color>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/colors.xml', lines)]
    errors = checkxmlstyle._CheckNonDynamicColorReference(
      mock_input_api,
      MockOutputApi(),
      lazy_color_state_list_set=self.MockColorStateListSet(),
    )
    self.assertEqual(1, len(errors))
    self.assertEqual(len(lines), len(errors[0].items))

  def testSuccess(self):
    lines = [
      'app:tint="@color/color_state_list" />',
      'android:background="@color/color_state_list"',
      '<color name="fake_semantic_color">@color/color_state_list</color>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('chrome/java/res_test/colors.xml', lines),
    ]
    errors = checkxmlstyle._CheckNonDynamicColorReference(
      mock_input_api,
      MockOutputApi(),
      lazy_color_state_list_set=self.MockColorStateListSet(),
    )
    self.assertEqual(0, len(errors))


class XmlNamespacePrefixesTest(unittest.TestCase):
  def testFailure(self):
    lines = ['xmlns:chrome="http://schemas.android.com/apk/res-auto"']
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/file.xml', lines)]
    errors = checkxmlstyle._CheckXmlNamespacePrefixes(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(1, len(errors))
    self.assertEqual(1, len(errors[0].items))
    self.assertEqual(
      '  chrome/java/res_test/file.xml:1', errors[0].items[0].splitlines()[0]
    )

  def testSuccess(self):
    lines = ['xmlns:app="http://schemas.android.com/apk/res-auto"']
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/file.xml', lines)]
    errors = checkxmlstyle._CheckXmlNamespacePrefixes(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(0, len(errors))


class TextAppearanceTest(unittest.TestCase):
  def testFailure_Style(self):
    lines = [
      '<resource>',
      '<style name="TestTextAppearance">',
      '<item name="android:textColor">@color/default_text_color_link</item>',
      '<item name="android:textSize">14sp</item>',
      '<item name="android:textStyle">bold</item>',
      '<item name="android:fontFamily">some-font</item>',
      '<item name="android:textAllCaps">true</item>',
      '</style>',
      '</resource>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/test.xml', lines)]
    errors = checkxmlstyle._CheckTextAppearance(mock_input_api, MockOutputApi())
    self.assertEqual(1, len(errors))
    self.assertEqual(5, len(errors[0].items))
    self.assertEqual(
      (
        '  chrome/java/res_test/test.xml:2 contains attribute android:textColor'
      ),
      errors[0].items[0].splitlines()[0],
    )
    self.assertEqual(
      '  chrome/java/res_test/test.xml:2 contains attribute android:textSize',
      errors[0].items[1].splitlines()[0],
    )
    self.assertEqual(
      (
        '  chrome/java/res_test/test.xml:2 contains attribute android:textStyle'
      ),
      errors[0].items[2].splitlines()[0],
    )
    self.assertEqual(
      (
        '  chrome/java/res_test/test.xml:2 contains attribute '
        'android:fontFamily'
      ),
      errors[0].items[3].splitlines()[0],
    )
    self.assertEqual(
      (
        '  chrome/java/res_test/test.xml:2 contains attribute '
        'android:textAllCaps'
      ),
      errors[0].items[4].splitlines()[0],
    )

  def testSuccess_Style(self):
    lines = [
      '<resource>',
      '<style name="TextAppearance.Test">',
      '<item name="android:textColor">@color/default_text_color_link</item>',
      '<item name="android:textSize">14sp</item>',
      '<item name="android:textStyle">bold</item>',
      '<item name="android:fontFamily">some-font</item>',
      '<item name="android:textAllCaps">true</item>',
      '</style>',
      '<style name="TestStyle">',
      '<item name="android:background">some_background</item>',
      '</style>',
      '</resource>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/test.xml', lines)]
    errors = checkxmlstyle._CheckTextAppearance(mock_input_api, MockOutputApi())
    self.assertEqual(0, len(errors))

  def testFailure_Widget(self):
    lines_top_level = [
      '<TextView',
      'xmlns:android="http://schemas.android.com/apk/res/android"',
      'android:layout_width="match_parent"',
      'android:layout_height="@dimen/snippets_article_header_height"',
      'android:textColor="@color/snippets_list_header_text_color"',
      'android:textSize="14sp" />',
    ]
    lines_subcomponent_widget = [
      '<RelativeLayout',
      'xmlns:android="http://schemas.android.com/apk/res/android"',
      'android:layout_width="match_parent"',
      'android:layout_height="wrap_content">',
      '<View',
      'android:textColor="@color/error_text_color"',
      'android:textSize="@dimen/text_size_medium"',
      'android:textAllCaps="true"',
      'android:background="@drawable/infobar_shadow_top"',
      'android:visibility="gone" />',
      '</RelativeLayout>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('chrome/java/res_test/test1.xml', lines_top_level),
      MockFile('chrome/java/res_test/test2.xml', lines_subcomponent_widget),
    ]
    errors = checkxmlstyle._CheckTextAppearance(mock_input_api, MockOutputApi())
    self.assertEqual(1, len(errors))
    self.assertEqual(5, len(errors[0].items))
    self.assertEqual(
      (
        '  chrome/java/res_test/test1.xml:5 contains attribute '
        'android:textColor'
      ),
      errors[0].items[0].splitlines()[0],
    )
    self.assertEqual(
      (
        '  chrome/java/res_test/test1.xml:6 contains attribute android:textSize'
      ),
      errors[0].items[1].splitlines()[0],
    )
    self.assertEqual(
      (
        '  chrome/java/res_test/test2.xml:6 contains attribute '
        'android:textColor'
      ),
      errors[0].items[2].splitlines()[0],
    )
    self.assertEqual(
      (
        '  chrome/java/res_test/test2.xml:7 contains attribute android:textSize'
      ),
      errors[0].items[3].splitlines()[0],
    )
    self.assertEqual(
      (
        '  chrome/java/res_test/test2.xml:8 contains attribute '
        'android:textAllCaps'
      ),
      errors[0].items[4].splitlines()[0],
    )

  def testSuccess_Widget(self):
    lines = [
      '<RelativeLayout',
      'xmlns:android="http://schemas.android.com/apk/res/android"',
      'android:layout_width="match_parent"',
      'android:layout_height="wrap_content">',
      '<View',
      'android:background="@drawable/infobar_shadow_top"',
      'android:visibility="gone" />',
      '</RelativeLayout>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/test.xml', lines)]
    errors = checkxmlstyle._CheckTextAppearance(mock_input_api, MockOutputApi())
    self.assertEqual(0, len(errors))


class NewTextAppearanceTest(unittest.TestCase):
  def testFailure(self):
    lines = [
      '<resource>',
      '<style name="TextAppearance.Test">',
      '<item name="android:textColor">@color/default_text_color_link</item>',
      '<item name="android:textSize">14sp</item>',
      '</style>',
      '</resource>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/test.xml', lines)]
    errors = checkxmlstyle._CheckNewTextAppearance(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(1, len(errors))
    self.assertEqual(1, len(errors[0].items))
    self.assertEqual(
      '  chrome/java/res_test/test.xml:2', errors[0].items[0].splitlines()[0]
    )

  def testSuccess(self):
    lines = [
      '<resource>',
      '<style name="TextAppearanceTest">',
      '<item name="android:textColor">@color/default_text_color_link</item>',
      '<item name="android:textSize">14sp</item>',
      '</style>',
      '</resource>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/test.xml', lines)]
    errors = checkxmlstyle._CheckNewTextAppearance(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(0, len(errors))


class ImageAccessibilityTextTest(unittest.TestCase):
  def testIgnoreContentDescription(self):
    xmlChanges = [
      '<ImageView',
      '    android:id="@+id/obvious_image"',
      '    tools:ignore="ContentDescription"',
      '    android:layout_width="wrap_content"',
      '    android:layout_height="match_parent"',
      '    android:gravity="center_vertical"',
      '/>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('chrome/android/java/res/layout/new_imageview.xml', xmlChanges)
    ]
    result = checkxmlstyle._CheckImportantForAccessibility(
      mock_input_api, MockOutputApi()
    )

    self.assertEqual(1, len(result))
    self.assertEqual(1, len(result[0].items))
    self.assertEqual(
      '  chrome/android/java/res/layout/new_imageview.xml:3',
      result[0].items[0].splitlines()[0],
    )


class UnfavoredLayoutAttributesTest(unittest.TestCase):
  def testLineSpacingAttributesUsage(self):
    xmlChanges = [
      '<TextView android:id="@+id/test"',
      '    android:lineSpacingExtra="42dp"',
      '    android:lineSpacingMultiplier="42dp"',
      '/>',
      '<TextViewWithLeading android:id="@+id/test2"',
      '    app:leading="42dp"',
      '/>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('ui/android/java/res/layout/new_textview.xml', xmlChanges)
    ]
    result = checkxmlstyle._CheckLineSpacingAttribute(
      mock_input_api, MockOutputApi()
    )

    self.assertEqual(1, len(result))
    self.assertEqual(2, len(result[0].items))
    self.assertEqual(
      '  ui/android/java/res/layout/new_textview.xml:2',
      result[0].items[0].splitlines()[0],
    )
    self.assertEqual(
      '  ui/android/java/res/layout/new_textview.xml:3',
      result[0].items[1].splitlines()[0],
    )

  def testLayoutTranslationAttributesUsage(self):
    xmlChanges = [
      '<ImageButton android:id="@+id/close_button"',
      '    android:layout_width="24dp"',
      '    android:layout_height="24dp"',
      '    android:translationX="4dp"',
      '    android:translationY="-2dp"',
      '/>',
      '<!-- android:translationX="8dp" -->',
      '<ImageButton android:id="@+id/aligned_button"',
      '    android:layout_marginStart="4dp"',
      '/>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('chrome/android/java/res/layout/custom_toolbar.xml', xmlChanges),
      MockFile(
        'chrome/android/java/res/layout-sw600dp/custom_toolbar.xml',
        ['<View android:translationX="2dp" />'],
      ),
      MockFile(
        'chrome/android/java/res/anim/slide_in.xml',
        ['<objectAnimator android:translationX="16dp" />'],
      ),
    ]
    result = checkxmlstyle._CheckLayoutTranslationAttributes(
      mock_input_api, MockOutputApi()
    )

    self.assertEqual(1, len(result))
    self.assertEqual(3, len(result[0].items))
    self.assertEqual(
      '  chrome/android/java/res/layout/custom_toolbar.xml:4',
      result[0].items[0].splitlines()[0],
    )
    self.assertEqual(
      '  chrome/android/java/res/layout/custom_toolbar.xml:5',
      result[0].items[1].splitlines()[0],
    )
    self.assertEqual(
      '  chrome/android/java/res/layout-sw600dp/custom_toolbar.xml:1',
      result[0].items[2].splitlines()[0],
    )


class UnfavoredWidgetsTest(unittest.TestCase):
  def testButtonCompatUsage(self):
    xmlChanges = [
      '<Button',
      '   android:text="@string/hello"',
      '   android:text="@color/modern_blue_600"',
      '/>',
      '',
      '<android.support.v7.widget.AppCompatButton',
      '   android:text="@string/welcome"',
      '   android:color="@color/modern_purple_300"',
      '/>',
      '<org.chromium.ui.widget.ButtonCompat',
      '   android:id="@+id/action_button"',
      '/>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('ui/android/java/res/layout/dropdown_item.xml', xmlChanges)
    ]
    result = checkxmlstyle._CheckButtonCompatWidgetUsage(
      mock_input_api, MockOutputApi()
    )

    self.assertEqual(1, len(result))
    self.assertEqual(2, len(result[0].items))
    self.assertEqual(
      '  ui/android/java/res/layout/dropdown_item.xml:1',
      result[0].items[0].splitlines()[0],
    )
    self.assertEqual(
      '  ui/android/java/res/layout/dropdown_item.xml:6',
      result[0].items[1].splitlines()[0],
    )


class StringResourcesTest(unittest.TestCase):
  def testInfavoredQuotations(self):
    xmlChanges = (
      '''<grit><release><messages>
      <message name="IDS_TEST_0">
          <ph><ex>Hi</ex></ph>, it\u0027s a good idea
      </message>
      <message name="IDS_TEST_1">
          <ph><ex>Yes</ex></ph>, it\u2019s a good idea
      </message>
      <message name="IDS_TEST_2">
        Go to \u0022Settings\u0022 and
        \u0022Menus\u0022
      </message>
      <message name="IDS_TEST_3">
        Go to \u201cSettings\u201d
        \u0022Menus\u0023
      </message>
      <message name="IDS_TEST_4">
        Go to \u201cSettings\u201d
        \u201cMenus\u201d
      </message>
        <part file="site_settings.grdp" />
          </messages></release></grit>'''
    ).splitlines()

    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('ui/android/string/chrome_android_string.grd', xmlChanges)
    ]
    result = checkxmlstyle._CheckStringResourceQuotesPunctuations(
      mock_input_api, MockOutputApi()
    )

    self.assertEqual(1, len(result))
    self.assertEqual(4, len(result[0].items))
    self.assertEqual(
      '  ui/android/string/chrome_android_string.grd:3',
      result[0].items[0].splitlines()[0],
    )
    self.assertEqual(
      '  ui/android/string/chrome_android_string.grd:9',
      result[0].items[1].splitlines()[0],
    )
    self.assertEqual(
      '  ui/android/string/chrome_android_string.grd:10',
      result[0].items[2].splitlines()[0],
    )
    self.assertEqual(
      '  ui/android/string/chrome_android_string.grd:14',
      result[0].items[3].splitlines()[0],
    )

  def testInfavoredEllipsis(self):
    xmlChanges = (
      '''<grit><release><messages>
      <message name="IDS_TEST_0">
          <ph><ex>Hi</ex></ph>, file is downloading\u002e\u002e\u002e
      </message>
      <message name="IDS_TEST_1">
          <ph><ex>Yes</ex></ph>, file is downloading\u2026
      </message>
      <message name="IDS_TEST_2">
          <ph><ex>Oh</ex></ph>, file is downloaded\u002e
      </message>
        <part file="site_settings.grdp" />
          </messages></release></grit>'''
    ).splitlines()

    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('ui/android/string/chrome_android_string.grd', xmlChanges)
    ]
    result = checkxmlstyle._CheckStringResourceEllipsisPunctuations(
      mock_input_api, MockOutputApi()
    )

    self.assertEqual(1, len(result))
    self.assertEqual(1, len(result[0].items))
    self.assertEqual(
      '  ui/android/string/chrome_android_string.grd:3',
      result[0].items[0].splitlines()[0],
    )


class BadStyleReferenceTest(unittest.TestCase):
  def testFailure(self):
    lines = [
      ' android:theme="style/foo"',
      ' android:theme="@stylefoo"',
      ' android:theme="@foo"',
      ' android:theme="@foo/foo"',
      ' android:theme="attr/foo"',
      ' android:theme="?attrfoo"',
      ' android:theme="@attr/foo"',
      ' android:theme="?anroid:attrfoo"',
      ' android:theme="?foo"',
      ' android:theme="?foo/foo"',
      ' android:textAppearance="foo"',
      ' style="foo"',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile(helpers.COLOR_PALETTE_RELATIVE_PATH, lines)
    ]
    warnings = checkxmlstyle._CheckBadStyleReference(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(1, len(warnings))
    self.assertEqual(12, len(warnings[0].items))

  def testSuccess(self):
    lines = [
      ' android:theme="@style/foo"',
      ' android:theme="?attr/foo"',
      ' android:theme="?android:attr/foo"',
      ' android:textAppearance="@style/foo"',
      ' android:textAppearance="?attr/foo"',
      ' android:textAppearance="?android:attr/foo"',
      ' style="@style/foo"',
      ' style="?attr/foo"',
      ' style="?android:attr/foo"',
      ' foo="foo/stuff"',
      ' foo="foo"',
      ' foo="@foo"',
      ' foo="?foo"',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [MockFile('chrome/java/res_test/colors.xml', lines)]
    warnings = checkxmlstyle._CheckBadStyleReference(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(0, len(warnings))


class CheckThemeColorAttributesTest(unittest.TestCase):
  def testValidMacroUsage(self):
    """Tests that semantic macros in layout.xml are not flagged."""
    lines = [
      '<View',
      '    android:background="@macro/divider_line_bg_color" />',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('chrome/android/java/res/layout/test_layout_valid.xml', lines)
    ]
    warnings = checkxmlstyle._CheckThemeColorAttributes(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(0, len(warnings))

  def testInvalidThemeAttributeUsage(self):
    """Tests that direct theme attribute usage is flagged."""
    lines = [
      '<TextView',
      '    android:textColor="?attr/colorPrimary" />',
      '<View',
      '    app:backgroundTint="?attr/colorSurfaceContainer" />',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('chrome/android/java/res/layout/test_layout_invalid.xml', lines)
    ]
    warnings = checkxmlstyle._CheckThemeColorAttributes(
      mock_input_api, MockOutputApi()
    )
    # The check should return one warning object.
    self.assertEqual(1, len(warnings))
    # That warning object should contain two items for the two flagged lines.
    self.assertEqual(2, len(warnings[0].items))
    self.assertIn('test_layout_invalid.xml:2', warnings[0].items[0])
    self.assertIn('test_layout_invalid.xml:4', warnings[0].items[1])

  def testNonLayoutFileIsIgnored(self):
    """Tests that non-layout files are not checked."""
    lines = [
      '<style name="OverflowMenuButton">',
      '    <item name="android:textColor">?attr/colorPrimary</item>',
      '</style>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('chrome/android/java/res/values/styles.xml', lines)
    ]
    warnings = checkxmlstyle._CheckThemeColorAttributes(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(0, len(warnings))

  def testValidNonColorThemeAttribute(self):
    """Tests that non-color theme attributes are not flagged."""
    lines = [
      '<View',
      '    android:layout_width="?attr/testWidth" />',
      '<Button',
      '    style="?attr/testCustomButtonStyle" />',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('chrome/android/java/res/layout/test_non_color_attr.xml', lines)
    ]
    warnings = checkxmlstyle._CheckThemeColorAttributes(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(0, len(warnings))

  def testQualifiedLayoutDirectoryIsChecked(self):
    """Tests that qualified layout directories (e.g. layout-sw600dp) are checked."""
    lines = [
      '<TextView',
      '    android:textColor="?attr/colorPrimary" />',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('chrome/android/java/res/layout-sw600dp/test_layout.xml', lines)
    ]
    warnings = checkxmlstyle._CheckThemeColorAttributes(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(1, len(warnings))
    self.assertEqual(1, len(warnings[0].items))
    self.assertIn('test_layout.xml:2', warnings[0].items[0])


class AttrChecksTest(unittest.TestCase):
  def testAttrFileChanges_Success(self):
    lines = [
      '<resources>',
      '<string name="app_name">Test</string>',
      '</resources>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('ui/android/java/res/values/strings.xml', lines)
    ]
    warnings = checkxmlstyle._CheckAttrFileChanges(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(0, len(warnings))

  def testAttrFileChanges_Failure(self):
    lines = [
      '<resources>',
      '<attr name="myAttr" format="reference" />',
      '</resources>',
    ]
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('ui/android/java/res/values/attr.xml', lines)
    ]
    warnings = checkxmlstyle._CheckAttrFileChanges(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(1, len(warnings))
    self.assertEqual(1, len(warnings[0].items))
    self.assertIn('ui/android/java/res/values/attr.xml', warnings[0].items[0])

  def testAttrReferenceInUi_Success(self):
    lines = ['<TextView', '    android:textColor="@color/my_color" />']
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('ui/android/java/res/layout/my_layout.xml', lines)
    ]
    warnings = checkxmlstyle._CheckAttrReferenceInUi(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(0, len(warnings))

  def testAttrReferenceInUi_Failure(self):
    lines = ['<TextView', '    android:textColor="?attr/myTextColor" />']
    mock_input_api = MockInputApi()
    mock_input_api.files = [
      MockFile('ui/android/java/res/layout/my_layout.xml', lines)
    ]
    warnings = checkxmlstyle._CheckAttrReferenceInUi(
      mock_input_api, MockOutputApi()
    )
    self.assertEqual(1, len(warnings))
    self.assertEqual(1, len(warnings[0].items))
    self.assertIn(
      'ui/android/java/res/layout/my_layout.xml:2', warnings[0].items[0]
    )


class SettingsXmlTest(unittest.TestCase):
  """Tests for _CheckSettingsXml in checkxmlstyle.py"""

  def testXmlChanges(self):
    preference_content = [
      '<PreferenceScreen xmlns:android="balabizo">',
      '</PreferenceScreen>',
    ]
    mock_input = MockInputApi()
    mock_output = MockOutputApi()

    mock_input.files = [
      MockFile('chrome/android/java/res/xml/pref.xml', preference_content),
      MockFile('chrome/android/java/res/layout/xyz.xml', ['<LinearLayout />']),
    ]

    results = checkxmlstyle._CheckSettingsXml(mock_input, mock_output)

    self.assertEqual(
      mock_output.more_cc, ['jinsukkim@chromium.org', 'adelm@google.com']
    )

    self.assertEqual(len(results), 1)
    self.assertIn('SearchIndexProviderRegistry.java', results[0].message)

  def testXmlModifiedIgnored(self):
    preference_content = [
      '<PreferenceScreen xmlns:android="balabizo">',
      '</PreferenceScreen>',
    ]
    mock_input = MockInputApi()
    mock_output = MockOutputApi()

    mock_input.files = [
      MockFile('chrome/android/java/pref.xml', preference_content, action='M')
    ]

    results = checkxmlstyle._CheckSettingsXml(mock_input, mock_output)

    self.assertEqual(len(results), 0)
    self.assertEqual(len(mock_output.more_cc), 0)


class VectorDrawableIconTest(unittest.TestCase):
  """Tests for _CheckVectorDrawableTinting and _CheckDuplicateVectorPathData."""

  def _make_vector(
    self,
    fill='@macro/default_icon_color',
    root_attrs='',
    comment='',
    path_data='M0,0h960v960z',
    width='24dp',
    height='24dp',
  ):
    lines = ['<?xml version="1.0" encoding="utf-8"?>']
    if comment:
      lines.append(comment)
    lines.extend(
      [
        '<vector xmlns:android="http://schemas.android.com/apk/res/android"',
        f'    android:width="{width}"',
        f'    android:height="{height}"',
        '    android:viewportWidth="960"',
        '    android:viewportHeight="960"',
      ]
    )
    if root_attrs:
      lines.append(f'    {root_attrs}')
    lines.extend(
      [
        '>',
        f'  <path android:fillColor="{fill}" android:pathData="{path_data}"/>',
        '</vector>',
      ]
    )
    return lines

  def testValidMonochromeVector(self):
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'components/browser_ui/icons/android/java/res/drawable/'
        'ic_close_24dp.xml',
        self._make_vector(
          comment='<!-- icon: name=close style=gm3 wght=400 opsz=24 fill=0 -->'
        ),
        action='A',
      )
    ]
    results = checkxmlstyle._CheckVectorDrawableTinting(
      mock_input, MockOutputApi()
    )
    self.assertEqual(0, len(results))

  def testRejectsRootTintAndColorControlNormalOnNewVector(self):
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'components/browser_ui/icons/android/java/res/drawable/ic_bad_24dp.xml',
        self._make_vector(
          fill='@android:color/white',
          root_attrs='android:tint="?attr/colorControlNormal"',
        ),
        action='A',
      )
    ]
    results = checkxmlstyle._CheckVectorDrawableTinting(
      mock_input, MockOutputApi()
    )
    self.assertEqual(1, len(results))
    self.assertEqual('error', results[0].type)
    joined = '\n'.join(results[0].items)
    self.assertIn('root android:tint', joined)
    self.assertIn('?attr/colorControlNormal', joined)
    self.assertIn('@macro/default_icon_color', joined)

  def testRejectsAddedRootTintOnModifiedVector(self):
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'chrome/android/java/res/drawable/ic_legacy.xml',
        self._make_vector(
          fill='@android:color/white',
          root_attrs='android:tint="@macro/default_icon_color"',
        ),
        old_contents=self._make_vector(fill='@android:color/white'),
        action='M',
      )
    ]
    results = checkxmlstyle._CheckVectorDrawableTinting(
      mock_input, MockOutputApi()
    )
    self.assertEqual(1, len(results))
    self.assertEqual('error', results[0].type)

  def testReformattingPreExistingRootTintDoesNotFalseFail(self):
    old_lines = self._make_vector(
      fill='@android:color/white',
      root_attrs='android:tint="?attr/colorControlNormal"',
    )
    # Re-indent existing tint line and add autoMirrored="true".
    new_lines = [
      line.replace(
        '    android:tint="?attr/colorControlNormal"',
        '        android:tint="?attr/colorControlNormal"\n'
        '        android:autoMirrored="true"',
      )
      for line in old_lines
    ]
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'chrome/android/java/res/drawable/ic_legacy.xml',
        '\n'.join(new_lines).splitlines(),
        old_contents=old_lines,
        action='M',
      )
    ]
    results = checkxmlstyle._CheckVectorDrawableTinting(
      mock_input, MockOutputApi()
    )
    self.assertEqual(0, len(results))

  def testSkipsUiAndContentDirectories(self):
    # ui/ and content/ cannot depend on browser_ui @macro/default_icon_color.
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'ui/android/java/res/drawable/ic_ui_local.xml',
        self._make_vector(
          fill='@android:color/white',
          root_attrs='android:tint="?android:attr/colorControlNormal"',
        ),
        action='A',
      ),
      MockFile(
        'content/public/android/java/res/drawable/ic_content_local.xml',
        self._make_vector(fill='@android:color/white'),
        action='A',
      ),
    ]
    results = checkxmlstyle._CheckVectorDrawableTinting(
      mock_input, MockOutputApi()
    )
    self.assertEqual(0, len(results))

  def testMultiColorAndFixedColorOptOuts(self):
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'components/browser_ui/icons/android/java/res/drawable/ic_brand.xml',
        self._make_vector(fill='#4285F4', comment='<!-- icon: multi-color -->'),
        action='A',
      ),
      MockFile(
        'chrome/android/java/res/drawable/ic_fixed.xml',
        self._make_vector(fill='#EA4335', comment='<!-- icon: fixed-color -->'),
        action='A',
      ),
      MockFile(
        'components/browser_ui/icons/android/java/res/drawable/ic_stacked.xml',
        self._make_vector(
          fill='#34A853',
          comment=(
            '<!-- icon: name=spark style=custom -->\n<!-- icon: multi-color -->'
          ),
        ),
        action='A',
      ),
    ]
    results = checkxmlstyle._CheckVectorDrawableTinting(
      mock_input, MockOutputApi()
    )
    self.assertEqual(0, len(results))

  def testChecksNonJavaResDirectories(self):
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'components/permissions/android/res/drawable/ic_perm_bad.xml',
        self._make_vector(fill='#FF0000'),
        action='A',
      ),
      MockFile(
        'chrome/browser/hub/internal/android/res/drawable/ic_hub_bad.xml',
        self._make_vector(fill='#00FF00'),
        action='A',
      ),
    ]
    results = checkxmlstyle._CheckVectorDrawableTinting(
      mock_input, MockOutputApi()
    )
    self.assertEqual(1, len(results))
    self.assertEqual('error', results[0].type)
    joined = '\n'.join(results[0].items)
    self.assertIn('ic_perm_bad.xml', joined)
    self.assertIn('ic_hub_bad.xml', joined)

  def testExcludesWebViewSharedStandaloneAndTestDirectories(self):
    bad_vector = self._make_vector(
      fill='@android:color/white',
      root_attrs='android:tint="?android:attr/colorControlNormal"',
    )
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'components/embedder_support/android/java/res/drawable/ic_wv.xml',
        bad_vector,
        action='A',
      ),
      MockFile(
        'components/browser_ui/widget/android/shared_with_webview/java/res/'
        'drawable/ic_wv_widget.xml',
        bad_vector,
        action='A',
      ),
      MockFile(
        'components/autofill/android/java/res/drawable/ic_autofill_wv.xml',
        bad_vector,
        action='A',
      ),
      MockFile(
        'chrome/android/webapk/shell_apk/res/drawable/ic_webapk.xml',
        bad_vector,
        action='A',
      ),
      MockFile(
        'chrome/browser/android/examples/custom_tabs_client/src/res/drawable/'
        'ic_sample.xml',
        bad_vector,
        action='A',
      ),
      MockFile(
        'components/cronet/android/sample/res/drawable/ic_cronet.xml',
        bad_vector,
        action='A',
      ),
      MockFile(
        'components/browser_ui/widget/android/test/java/res/drawable/'
        'ic_test.xml',
        bad_vector,
        action='A',
      ),
      MockFile(
        'components/signin/public/android/javatests/res/drawable/'
        'ic_javatest.xml',
        bad_vector,
        action='A',
      ),
    ]
    results = checkxmlstyle._CheckVectorDrawableTinting(
      mock_input, MockOutputApi()
    )
    self.assertEqual(0, len(results))

  def testNoDiffsAndEmptyDiffsReturnEarlyWithoutReadingOldContents(self):
    class _FailingOldContentsFile(MockFile):
      def OldContents(self):
        raise AssertionError('OldContents should not be called')

    mock_no_diffs = MockInputApi()
    mock_no_diffs.no_diffs = True
    mock_no_diffs.files = [
      _FailingOldContentsFile(
        'chrome/android/java/res/drawable/ic_bad.xml',
        self._make_vector(fill='#FF0000'),
        action='A',
      )
    ]
    self.assertEqual(
      0,
      len(
        checkxmlstyle._CheckVectorDrawableTinting(
          mock_no_diffs, MockOutputApi()
        )
      ),
    )
    self.assertEqual(
      0,
      len(
        checkxmlstyle._CheckDuplicateVectorPathData(
          mock_no_diffs, MockOutputApi()
        )
      ),
    )

    # Unrelated line edit on a modified vector must not invoke OldContents().
    old_lines = self._make_vector(fill='@android:color/white')
    new_lines = [
      *old_lines[:-2],
      '  <!-- unrelated comment -->',
      *old_lines[-2:],
    ]
    mock_unrelated = MockInputApi()
    mock_unrelated.files = [
      _FailingOldContentsFile(
        'chrome/android/java/res/drawable/ic_legacy.xml',
        new_lines,
        old_contents=old_lines,
        action='M',
      )
    ]
    self.assertEqual(
      0,
      len(
        checkxmlstyle._CheckVectorDrawableTinting(
          mock_unrelated, MockOutputApi()
        )
      ),
    )

  def testMultiColorStillBansRootTint(self):
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'chrome/android/java/res/drawable/ic_brand.xml',
        self._make_vector(
          fill='#4285F4',
          root_attrs='android:tint="@macro/default_icon_color"',
          comment='<!-- icon: multi-color -->',
        ),
        action='A',
      )
    ]
    results = checkxmlstyle._CheckVectorDrawableTinting(
      mock_input, MockOutputApi()
    )
    self.assertEqual(1, len(results))
    self.assertEqual('error', results[0].type)

  def testNotificationStencilContract(self):
    bad_stroke = [
      '<?xml version="1.0" encoding="utf-8"?>',
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"',
      '    android:width="24dp"',
      '    android:height="24dp"',
      '    android:viewportWidth="24"',
      '    android:viewportHeight="24">',
      '  <path android:strokeColor="#FF0000" android:pathData="M0,0h24v24z"/>',
      '</vector>',
    ]
    bad_gradient = [
      '<?xml version="1.0" encoding="utf-8"?>',
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"',
      '    xmlns:aapt="http://schemas.android.com/aapt"',
      '    android:width="24dp"',
      '    android:height="24dp"',
      '    android:viewportWidth="24"',
      '    android:viewportHeight="24">',
      '  <path android:pathData="M0,0h24v24z">',
      '    <aapt:attr name="android:fillColor">',
      '      <gradient android:startColor="#FF0000"',
      '          android:endColor="#00FF00"/>',
      '    </aapt:attr>',
      '  </path>',
      '</vector>',
    ]
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'components/browser_ui/icons/android/java/res/drawable/ic_sys_ok.xml',
        self._make_vector(fill='@android:color/white'),
        action='A',
      ),
      MockFile(
        'components/browser_ui/icons/android/java/res/drawable/ic_sys_bad.xml',
        self._make_vector(fill='@macro/default_icon_color'),
        action='A',
      ),
      MockFile(
        'components/browser_ui/icons/android/java/res/drawable/'
        'ic_sys_bad_stroke.xml',
        bad_stroke,
        action='A',
      ),
      MockFile(
        'components/browser_ui/icons/android/java/res/drawable/'
        'ic_sys_bad_gradient.xml',
        bad_gradient,
        action='A',
      ),
    ]
    results = checkxmlstyle._CheckVectorDrawableTinting(
      mock_input, MockOutputApi()
    )
    self.assertEqual(1, len(results))
    self.assertEqual('error', results[0].type)
    joined = '\n'.join(results[0].items)
    self.assertIn('ic_sys_bad.xml', joined)
    self.assertIn('ic_sys_bad_stroke.xml', joined)
    self.assertIn('ic_sys_bad_gradient.xml', joined)
    self.assertNotIn('ic_sys_ok.xml', joined)

  def testMultiLineXmlCommentIgnoredOnModifiedVector(self):
    old_lines = self._make_vector(fill='@android:color/white')
    new_lines = [
      '<?xml version="1.0" encoding="utf-8"?>',
      '<!--',
      '  Do not use android:tint="?attr/colorControlNormal" here.',
      '-->',
      *old_lines[1:],
    ]
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'chrome/android/java/res/drawable/ic_legacy.xml',
        new_lines,
        old_contents=old_lines,
        action='M',
      )
    ]
    results = checkxmlstyle._CheckVectorDrawableTinting(
      mock_input, MockOutputApi()
    )
    self.assertEqual(0, len(results))

  def testExcludesShadowsResChromiumNightAndLarge(self):
    icon_utils = checkxmlstyle._get_icon_utils()
    dimens = icon_utils.DimenResolver({'hero_width': '348dp'})
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'components/browser_ui/widget/android/java/res/drawable/shadow.xml',
        self._make_vector(
          fill='#FFFFFF',
          root_attrs='android:tint="#33000000" android:tintMode="multiply"',
        ),
        action='A',
      ),
      MockFile(
        'chrome/android/java/res_chromium/drawable/themed_app_icon.xml',
        self._make_vector(fill='#FFFFFF', root_attrs='android:tint="#000000"'),
        action='A',
      ),
      MockFile(
        'chrome/android/java/res_chromium_base/drawable/themed_icon.xml',
        self._make_vector(fill='#FFFFFF', root_attrs='android:tint="#000000"'),
        action='A',
      ),
      MockFile(
        'chrome/android/java/res/drawable-night/illustration.xml',
        self._make_vector(fill='#FFFFFF', root_attrs='android:tint="#000000"'),
        action='A',
      ),
      MockFile(
        'chrome/android/java/res/drawable-night-xhdpi/illustration.xml',
        self._make_vector(fill='#FFFFFF', root_attrs='android:tint="#000000"'),
        action='A',
      ),
      MockFile(
        'chrome/android/java/res/drawable-night-v21/illustration.xml',
        self._make_vector(fill='#FFFFFF', root_attrs='android:tint="#000000"'),
        action='A',
      ),
      MockFile(
        'chrome/android/java/res/drawable/large_hero.xml',
        self._make_vector(fill='#1A73E8', width='200dp', height='120dp'),
        action='A',
      ),
      MockFile(
        'chrome/android/java/res/drawable/large_dimen_hero.xml',
        self._make_vector(
          fill='#1A73E8', width='@dimen/hero_width', height='24dp'
        ),
        action='A',
      ),
    ]
    results = checkxmlstyle._CheckVectorDrawableTinting(
      mock_input,
      MockOutputApi(),
      dimen_resolver=dimens,
    )
    self.assertEqual(0, len(results))

    # Confirm the dimen resolver actually decided large_dimen_hero.xml (with a
    # small dimen, the same 24dp-tall vector must fail).
    small_dimens = icon_utils.DimenResolver({'hero_width': '24dp'})
    small_input = MockInputApi()
    small_input.files = [
      MockFile(
        'chrome/android/java/res/drawable/small_dimen_icon.xml',
        self._make_vector(
          fill='#1A73E8', width='@dimen/hero_width', height='24dp'
        ),
        action='A',
      )
    ]
    small_results = checkxmlstyle._CheckVectorDrawableTinting(
      small_input, MockOutputApi(), dimen_resolver=small_dimens
    )
    self.assertEqual(1, len(small_results))

  def testDuplicatePathDataDetectionAndMoveExemption(self):
    with tempfile.TemporaryDirectory() as tmp:
      repo = pathlib.Path(tmp)
      existing_dir = repo / 'chrome/android/java/res/drawable'
      existing_dir.mkdir(parents=True)
      existing_rel_xml = '\n'.join(
        self._make_vector(path_data='M100,100h200v200h-200z')
      )
      (existing_dir / 'ic_existing.xml').write_text(
        existing_rel_xml, encoding='utf-8'
      )

      # Adding a new vector with equivalent absolute pathData warns.
      mock_input = MockInputApi()
      mock_input.files = [
        MockFile(
          'components/browser_ui/icons/android/java/res/drawable/ic_dup.xml',
          self._make_vector(path_data='M100,100L300,100L300,300L100,300Z'),
          action='A',
        )
      ]
      results = checkxmlstyle._CheckDuplicateVectorPathData(
        mock_input, MockOutputApi(), repo_root=repo
      )
      self.assertEqual(1, len(results))
      self.assertEqual('warning', results[0].type)
      self.assertIn('ic_existing.xml', results[0].items[0])

      # Moving (delete old + add new in same CL) must pass.
      mock_move = MockInputApi()
      mock_move.files = [
        MockFile(
          'chrome/android/java/res/drawable/ic_existing.xml',
          [],
          old_contents=existing_rel_xml.splitlines(),
          action='D',
        ),
        MockFile(
          'components/browser_ui/icons/android/java/res/drawable/ic_moved.xml',
          self._make_vector(path_data='M100,100L300,100L300,300L100,300Z'),
          action='A',
        ),
      ]
      move_results = checkxmlstyle._CheckDuplicateVectorPathData(
        mock_move, MockOutputApi(), repo_root=repo
      )
      self.assertEqual(0, len(move_results))

      # ic_sys_* notification stencils are exempt from duplicate pathData.
      mock_notif = MockInputApi()
      mock_notif.files = [
        MockFile(
          'components/browser_ui/icons/android/java/res/drawable/'
          'ic_sys_dup.xml',
          self._make_vector(
            fill='@android:color/white',
            path_data='M100,100L300,100L300,300L100,300Z',
          ),
          action='A',
        )
      ]
      self.assertEqual(
        0,
        len(
          checkxmlstyle._CheckDuplicateVectorPathData(
            mock_notif, MockOutputApi(), repo_root=repo
          )
        ),
      )

      # Editing an existing vector into a duplicate warns.
      mock_edit = MockInputApi()
      mock_edit.files = [
        MockFile(
          'chrome/android/java/res/drawable/ic_other_existing.xml',
          self._make_vector(path_data='M100,100L300,100L300,300L100,300Z'),
          old_contents=self._make_vector(path_data='M0,0h10v10z'),
          action='M',
        )
      ]
      edit_results = checkxmlstyle._CheckDuplicateVectorPathData(
        mock_edit, MockOutputApi(), repo_root=repo
      )
      self.assertEqual(1, len(edit_results))
      self.assertEqual('warning', edit_results[0].type)

      # Large (>48dp) vectors and multiply shadows are exempt from duplicates.
      mock_exempt = MockInputApi()
      mock_exempt.files = [
        MockFile(
          'chrome/android/java/res/drawable/hero_dup.xml',
          self._make_vector(
            path_data='M100,100L300,100L300,300L100,300Z',
            width='200dp',
            height='120dp',
          ),
          action='A',
        ),
        MockFile(
          'chrome/android/java/res/drawable/shadow_dup.xml',
          self._make_vector(
            path_data='M100,100L300,100L300,300L100,300Z',
            root_attrs='android:tint="#33000000" android:tintMode="multiply"',
          ),
          action='A',
        ),
      ]
      self.assertEqual(
        0,
        len(
          checkxmlstyle._CheckDuplicateVectorPathData(
            mock_exempt, MockOutputApi(), repo_root=repo
          )
        ),
      )

      # Two newly added files in the same CL with identical pathData warn,
      # and mixed modified+added duplicates report identically regardless of
      # input file order.
      mock_within_cl = MockInputApi()
      mock_within_cl.files = [
        MockFile(
          'components/browser_ui/icons/android/java/res/drawable/ic_b.xml',
          self._make_vector(path_data='M10,10L60,10L60,60L10,60Z'),
          action='A',
        ),
        MockFile(
          'components/browser_ui/icons/android/java/res/drawable/ic_a.xml',
          self._make_vector(path_data='M10,10h50v50h-50z'),
          action='A',
        ),
      ]
      within_results = checkxmlstyle._CheckDuplicateVectorPathData(
        mock_within_cl, MockOutputApi(), repo_root=repo
      )
      self.assertEqual(1, len(within_results))
      self.assertEqual('warning', within_results[0].type)
      self.assertIn('ic_b.xml', within_results[0].items[0])
      self.assertIn('ic_a.xml', within_results[0].items[0])

      file_added = MockFile(
        'components/browser_ui/icons/android/java/res/drawable/ic_new.xml',
        self._make_vector(path_data='M20,20L70,20L70,70L20,70Z'),
        action='A',
      )
      file_modified = MockFile(
        'chrome/android/java/res/drawable/ic_mod.xml',
        self._make_vector(path_data='M20,20h50v50h-50z'),
        old_contents=self._make_vector(path_data='M0,0h5v5z'),
        action='M',
      )
      mock_order_a = MockInputApi()
      mock_order_a.files = [file_added, file_modified]
      mock_order_b = MockInputApi()
      mock_order_b.files = [file_modified, file_added]
      res_a = checkxmlstyle._CheckDuplicateVectorPathData(
        mock_order_a, MockOutputApi(), repo_root=repo
      )
      res_b = checkxmlstyle._CheckDuplicateVectorPathData(
        mock_order_b, MockOutputApi(), repo_root=repo
      )
      self.assertEqual(res_a[0].items, res_b[0].items)
      self.assertIn('ic_new.xml', res_a[0].items[0])
      self.assertIn('ic_mod.xml', res_a[0].items[0])

  def testDuplicateIndexExcludesUnshareableLargeAndMultiplyTargets(self):
    with tempfile.TemporaryDirectory() as tmp:
      repo = pathlib.Path(tmp)
      # Unshareable WebView-shared icon, standalone WebAPK icon, large hero,
      # and multiply shadow all share pathData with new Chrome icons, and must
      # not trigger duplicate warnings.
      wv_dir = repo / 'components/embedder_support/android/java/res/drawable'
      wv_dir.mkdir(parents=True)
      (wv_dir / 'ic_wv.xml').write_text(
        '\n'.join(self._make_vector(path_data='M1,1h10v10h-10z')),
        encoding='utf-8',
      )
      webapk_dir = repo / 'chrome/android/webapk/shell_apk/res/drawable'
      webapk_dir.mkdir(parents=True)
      (webapk_dir / 'ic_webapk.xml').write_text(
        '\n'.join(self._make_vector(path_data='M2,2h10v10h-10z')),
        encoding='utf-8',
      )
      chrome_dir = repo / 'chrome/android/java/res/drawable'
      chrome_dir.mkdir(parents=True)
      (chrome_dir / 'existing_large.xml').write_text(
        '\n'.join(
          self._make_vector(
            path_data='M3,3h10v10h-10z', width='200dp', height='120dp'
          )
        ),
        encoding='utf-8',
      )
      (chrome_dir / 'existing_shadow.xml').write_text(
        '\n'.join(
          self._make_vector(
            path_data='M4,4h10v10h-10z',
            root_attrs='android:tint="#33000000" android:tintMode="multiply"',
          )
        ),
        encoding='utf-8',
      )

      mock_input = MockInputApi()
      mock_input.files = [
        MockFile(
          'components/browser_ui/icons/android/java/res/drawable/ic_c1.xml',
          self._make_vector(path_data='M1,1h10v10h-10z'),
          action='A',
        ),
        MockFile(
          'components/browser_ui/icons/android/java/res/drawable/ic_c2.xml',
          self._make_vector(path_data='M2,2h10v10h-10z'),
          action='A',
        ),
        MockFile(
          'components/browser_ui/icons/android/java/res/drawable/ic_c3.xml',
          self._make_vector(path_data='M3,3h10v10h-10z'),
          action='A',
        ),
        MockFile(
          'components/browser_ui/icons/android/java/res/drawable/ic_c4.xml',
          self._make_vector(path_data='M4,4h10v10h-10z'),
          action='A',
        ),
      ]
      results = checkxmlstyle._CheckDuplicateVectorPathData(
        mock_input, MockOutputApi(), repo_root=repo
      )
      self.assertEqual(0, len(results))

  def testDistinctColoredPaletteVariantsNotFlaggedAsDuplicates(self):
    with tempfile.TemporaryDirectory() as tmp:
      repo = pathlib.Path(tmp)
      existing_dir = repo / 'chrome/android/java/res/drawable'
      existing_dir.mkdir(parents=True)
      viridian_xml = '\n'.join(
        self._make_vector(
          fill='@color/ntp_color_viridian_primary',
          comment='<!-- icon: fixed-color -->',
          path_data='M100,100h200v200h-200z',
        )
      )
      (existing_dir / 'ntp_palette_viridian.xml').write_text(
        viridian_xml, encoding='utf-8'
      )

      mock_input = MockInputApi()
      mock_input.files = [
        MockFile(
          'chrome/android/java/res/drawable/ntp_palette_blue.xml',
          self._make_vector(
            fill='@color/ntp_color_blue_primary',
            comment='<!-- icon: fixed-color -->',
            path_data='M100,100L300,100L300,300L100,300Z',
          ),
          action='A',
        )
      ]
      results = checkxmlstyle._CheckDuplicateVectorPathData(
        mock_input, MockOutputApi(), repo_root=repo
      )
      self.assertEqual(0, len(results))

  def testCanonicalLargeVectorIsStillChecked(self):
    # Vectors >48dp inside //components/browser_ui/icons/android must not
    # bypass tinting or duplicate pathData checks.
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'components/browser_ui/icons/android/java/res/drawable/ic_big_64dp.xml',
        self._make_vector(fill='#1A73E8', width='64dp', height='64dp'),
        action='A',
      )
    ]
    tinting_results = checkxmlstyle._CheckVectorDrawableTinting(
      mock_input, MockOutputApi()
    )
    self.assertEqual(1, len(tinting_results))
    self.assertEqual('error', tinting_results[0].type)

    with tempfile.TemporaryDirectory() as tmp:
      repo = pathlib.Path(tmp)
      canon_dir = repo / 'components/browser_ui/icons/android/java/res/drawable'
      canon_dir.mkdir(parents=True)
      (canon_dir / 'ic_big_existing.xml').write_text(
        '\n'.join(
          self._make_vector(
            path_data='M5,5h20v20h-20z', width='64dp', height='64dp'
          )
        ),
        encoding='utf-8',
      )
      dup_input = MockInputApi()
      dup_input.files = [
        MockFile(
          'components/browser_ui/icons/android/java/res/drawable/'
          'ic_big_dup.xml',
          self._make_vector(
            path_data='M5,5L25,5L25,25L5,25Z', width='64dp', height='64dp'
          ),
          action='A',
        )
      ]
      dup_results = checkxmlstyle._CheckDuplicateVectorPathData(
        dup_input, MockOutputApi(), repo_root=repo
      )
      self.assertEqual(1, len(dup_results))
      self.assertEqual('warning', dup_results[0].type)

  def testLiteralLargeBoundSkipsDimenResolverLookup(self):
    class _FailingLazyResolver(checkxmlstyle._LazyDimenResolver):
      def get(self, icon_utils):
        raise AssertionError('DimenResolver.from_repo should not be called')

    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'chrome/android/java/res/drawable/large_mixed_dimen.xml',
        self._make_vector(
          fill='#1A73E8', width='@dimen/unknown_width', height='120dp'
        ),
        action='A',
      )
    ]
    results = checkxmlstyle._CheckVectorDrawableTinting(
      mock_input, MockOutputApi(), dimen_resolver=_FailingLazyResolver()
    )
    self.assertEqual(0, len(results))

  def testMultiLinePathDataContinuationEditDetected(self):
    with tempfile.TemporaryDirectory() as tmp:
      repo = pathlib.Path(tmp)
      existing_dir = repo / 'chrome/android/java/res/drawable'
      existing_dir.mkdir(parents=True)
      (existing_dir / 'ic_existing.xml').write_text(
        '\n'.join(self._make_vector(path_data='M10,10L60,10L60,60L10,60Z')),
        encoding='utf-8',
      )

      old_lines = [
        '<?xml version="1.0" encoding="utf-8"?>',
        '<vector xmlns:android="http://schemas.android.com/apk/res/android"',
        '    android:width="24dp"',
        '    android:height="24dp"',
        '    android:viewportWidth="960"',
        '    android:viewportHeight="960">',
        '  <path android:fillColor="@macro/default_icon_color"',
        '      android:pathData="M10,10',
        '      L99,99Z"/>',
        '</vector>',
      ]
      new_lines = [
        *old_lines[:8],
        '      L60,10L60,60L10,60Z"/>',
        '</vector>',
      ]
      wrapped_file = MockFile(
        'chrome/android/java/res/drawable/ic_wrapped_edit.xml',
        new_lines,
        old_contents=old_lines,
        action='M',
      )
      # MockFile populates ChangedContents with every line; narrow to ONLY the
      # continuation line (line 9) to verify multi-line span detection.
      wrapped_file._changed_contents = [(9, new_lines[8])]
      mock_input = MockInputApi()
      mock_input.files = [wrapped_file]
      results = checkxmlstyle._CheckDuplicateVectorPathData(
        mock_input, MockOutputApi(), repo_root=repo
      )
      self.assertEqual(1, len(results))
      self.assertEqual('warning', results[0].type)
      self.assertIn('ic_existing.xml', results[0].items[0])

      # Editing only an unrelated attribute on a modified vector is skipped.
      unrelated_old = [
        *old_lines[:6],
        '  <path android:fillColor="#000000"',
        '      android:pathData="M10,10',
        '      L60,10L60,60L10,60Z"/>',
        '</vector>',
      ]
      unrelated_new = [
        *old_lines[:6],
        '  <path android:fillColor="@macro/default_icon_color"',
        '      android:pathData="M10,10',
        '      L60,10L60,60L10,60Z"/>',
        '</vector>',
      ]
      unrelated_file = MockFile(
        'chrome/android/java/res/drawable/ic_fill_only_edit.xml',
        unrelated_new,
        old_contents=unrelated_old,
        action='M',
      )
      unrelated_file._changed_contents = [(7, unrelated_new[6])]
      mock_unrelated = MockInputApi()
      mock_unrelated.files = [unrelated_file]
      self.assertEqual(
        0,
        len(
          checkxmlstyle._CheckDuplicateVectorPathData(
            mock_unrelated, MockOutputApi(), repo_root=repo
          )
        ),
      )

  def testDuplicateCheckRunsOnUploadOnlyNotCommit(self):
    mock_input = MockInputApi()
    mock_input.files = [
      MockFile(
        'chrome/android/java/res/drawable/ic_a.xml',
        self._make_vector(path_data='M1,2L3,4L5,6Z'),
        action='A',
      ),
      MockFile(
        'chrome/android/java/res/drawable/ic_b.xml',
        self._make_vector(path_data='M1,2L3,4L5,6Z'),
        action='A',
      ),
    ]
    with unittest.mock.patch.object(
      checkxmlstyle, '_CheckDuplicateVectorPathData', return_value=['dup']
    ) as mock_dup:
      commit_res = checkxmlstyle.CheckStyleOnCommit(mock_input, MockOutputApi())
      self.assertNotIn('dup', commit_res)
      mock_dup.assert_not_called()

      upload_res = checkxmlstyle.CheckStyleOnUpload(mock_input, MockOutputApi())
      self.assertIn('dup', upload_res)
      mock_dup.assert_called_once()


if __name__ == '__main__':
  unittest.main()
