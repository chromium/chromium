# Copyright 2018 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Script that is used by PRESUBMIT.py to check Android XML files.

This file checks for the following:
  - Colors are defined as RRGGBB or AARRGGBB
  - No (A)RGB values are referenced outside color_palette.xml
  - No duplicate (A)RGB values are referenced in color_palette.xml
  - Colors in semantic_colors are only referecing colors in color_palette.xml
  - XML namspace "app" is used for "http://schemas.android.com/apk/res-auto"
  - Android text attributes are only defined in text appearance styles
  - Warning on adding new text appearance styles
  - Encourages using TextViewWithLeading rather than android:lineSpacingExtra
    and android:lineSpacingMultiplier
  - Encourages using ButtonCompat rather than Button, AppButtonCompat
  - Checks whether inappropriate quotes are used in string resources
  - Checks whether inappropriate ellipsis are used in string resources
  - Encourages android:importantForAccessibility="no" rather than
    tools:ignore="ContentDescription" for images that don't need content
    descriptions
  - Checks whether style attribute reference could work
  - Checks whether direct theme color attributes are used in xml files in
    layout, encouraging the usage of Chrome's semantically named colors
  - Checks if new preference XML files are added and encourages search indexing
    and registration.
  - Encourages using android:layout_margin* for stationary view positioning in
    layout XML files when android:translationX or android:translationY is added.
"""

from collections import defaultdict
import importlib.util
import os
import pathlib
import re
import sys
import xml.etree.ElementTree as ET

import helpers

_ICON_UTILS = None


def _get_icon_utils():
  """Lazily loads tools/android/icons/icon_utils.py without mutating sys."""
  global _ICON_UTILS
  if _ICON_UTILS is None:
    module_path = os.path.join(helpers.ICONS_TOOLS_PATH, 'icon_utils.py')
    spec = importlib.util.spec_from_file_location(
      '_checkxmlstyle_icon_utils', module_path
    )
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    _ICON_UTILS = module
  return _ICON_UTILS


def CheckStyleOnUpload(input_api, output_api):
  """Returns result for all the presubmit upload checks for XML files."""
  dimen_resolver = _LazyDimenResolver()
  result = _CommonChecks(input_api, output_api, dimen_resolver=dimen_resolver)
  result.extend(_CheckNewTextAppearance(input_api, output_api))
  result.extend(
    _CheckDuplicateVectorPathData(
      input_api, output_api, dimen_resolver=dimen_resolver
    )
  )
  return result


def CheckStyleOnCommit(input_api, output_api):
  """Returns result for all the presubmit commit checks for XML files."""
  return _CommonChecks(input_api, output_api)


def IncludedFiles(input_api, allow_list=helpers.INCLUDED_PATHS):
  # Filter out XML files outside included paths and files that were deleted.
  files = lambda f: input_api.FilterSourceFile(f, allow_list)
  return input_api.AffectedFiles(include_deletes=False, file_filter=files)


class LazyColorStateListSet:
  """
  This class has two jobs. It allows us to delay searching directories for color
  state list files unless we actually find a color reference to check against.
  And additionally it's a convenient mock point for tests to specify files in a
  slightly more robust way than relying on real color state list file names.
  """

  _color_set_or_none = None

  def get(self):
    if self._color_set_or_none != None:
      return self._color_set_or_none

    self._color_set_or_none = set()
    for color_dir in helpers.COLOR_STATE_LIST_DIRS:
      if not os.path.isdir(color_dir):
        continue
      for color_file in os.listdir(color_dir):
        if '.' in color_file:
          self._color_set_or_none.add(color_file[: color_file.index('.')])
    return self._color_set_or_none


def _CommonChecks(input_api, output_api, dimen_resolver=None):
  """Checks common to both upload and commit."""
  result = []
  result.extend(_CheckColorFormat(input_api, output_api))
  result.extend(_CheckColorReferences(input_api, output_api))
  result.extend(_CheckDuplicateColors(input_api, output_api))
  result.extend(_CheckSemanticColorsReferences(input_api, output_api))
  result.extend(_CheckColorPaletteReferences(input_api, output_api))
  result.extend(_CheckNonDynamicColorReference(input_api, output_api))
  result.extend(_CheckXmlNamespacePrefixes(input_api, output_api))
  result.extend(_CheckTextAppearance(input_api, output_api))
  result.extend(_CheckLineSpacingAttribute(input_api, output_api))
  result.extend(_CheckLayoutTranslationAttributes(input_api, output_api))
  result.extend(_CheckButtonCompatWidgetUsage(input_api, output_api))
  result.extend(_CheckStringResourceQuotesPunctuations(input_api, output_api))
  result.extend(_CheckStringResourceEllipsisPunctuations(input_api, output_api))
  result.extend(_CheckImportantForAccessibility(input_api, output_api))
  result.extend(_CheckBadStyleReference(input_api, output_api))
  result.extend(_CheckThemeColorAttributes(input_api, output_api))
  result.extend(_CheckAttrFileChanges(input_api, output_api))
  result.extend(_CheckAttrReferenceInUi(input_api, output_api))
  result.extend(_CheckSettingsXml(input_api, output_api))
  result.extend(
    _CheckVectorDrawableTinting(
      input_api, output_api, dimen_resolver=dimen_resolver
    )
  )
  # Add more checks here
  return result


### color resources below ###
def _CheckColorFormat(input_api, output_api):
  """Checks color (A)RGB values are of format either RRGGBB or AARRGGBB."""
  errors = []
  for f in IncludedFiles(input_api):
    # Ignore vector drawable xmls
    contents = input_api.ReadFile(f)
    if '<vector' in contents:
      continue
    for line_number, line in f.ChangedContents():
      color = helpers.COLOR_PATTERN.search(line)
      if color and not helpers.VALID_COLOR_PATTERN.match(color.group(2)):
        errors.append(
          '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
        )
  if errors:
    return [
      output_api.PresubmitError(
        '''
  Android Color Reference Check failed:
    Your new code added (A)RGB values for colors that are not well
    formatted, listed below.

    This is banned, please define colors in format of #RRGGBB for opaque
    colors or #AARRGGBB for translucent colors. Note that they should be
    defined in chrome/android/java/res/values/color_palette.xml.

    If the new added color is a one-off color, please contact UX for approval
    and then add it to ui/android/java/res/values/one_off_colors.xml

    See https://crbug.com/775198 for more information.
  ''',
        errors,
      )
    ]
  return []


def _CheckColorReferences(input_api, output_api):
  """
  Checks no (A)RGB values are defined outside color_palette.xml
  or one_off_colors.xml.
  """
  errors = []
  warnings = []
  for f in IncludedFiles(input_api):
    if (
      f.LocalPath() == helpers.COLOR_PALETTE_RELATIVE_PATH
      or f.LocalPath() == helpers.ONE_OFF_COLORS_RELATIVE_PATH
    ):
      continue
    # Ignore new references in vector/shape drawable xmls
    contents = input_api.ReadFile(f)
    is_vector_drawable = '<vector' in contents or '<shape' in contents
    for line_number, line in f.ChangedContents():
      if helpers.COLOR_PATTERN.search(line):
        issue = '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
        if is_vector_drawable:
          warnings.append(issue)
        else:
          errors.append(issue)
  result = []
  if errors:
    result += [
      output_api.PresubmitError(
        '''
  Android Color Reference Check failed:
    Your new code contains hard coded hex color values in a resource file. You
    likely should be using a @macro or color state list to support dynamic
    colors, see
    https://chromium.googlesource.com/chromium/src/+/main/docs/ui/android/dynamic_colors.md

    In the cases where you purposefully want fixed colors (like incognito), at
    the very least @color references to color_palette.xml or one_off_colors.xml
    will be necessary.

    If the new added color is a one-off color, please contact UX for approval
    and then add it to ui/android/java/res/values/one_off_colors.xml

    See https://crbug.com/775198 for more information.
  ''',
        errors,
      )
    ]
  if warnings:
    result += [
      output_api.PresubmitPromptWarning(
        '''
  Android Color Reference Check warning:
    Your new code contains hard coded hex color values in a resource file. You
    likely should be using a @macro or color state list to support dynamic
    colors, see
    https://chromium.googlesource.com/chromium/src/+/main/docs/ui/android/dynamic_colors.md

    In the cases where you purposefully want fixed colors (like incognito), at
    the very least @color references to color_palette.xml or one_off_colors.xml
    will be necessary.

    Only bypass this check if you are confident that you should be using a HEX
    reference, e.g. you are adding an illustration or a shadow using XML rather
    than a PNG/9-patch.

    Please contact src/chrome/android/java/res/OWNERS for questions.
  ''',
        warnings,
      )
    ]
  return result


def _CheckDuplicateColors(input_api, output_api):
  """
  Checks colors defined by (A)RGB values in color_palette.xml and
  one_off_colors.xml are unique.
  """
  errors = []
  for f in IncludedFiles(input_api):
    if (
      f.LocalPath() != helpers.COLOR_PALETTE_RELATIVE_PATH
      and f.LocalPath() != helpers.ONE_OFF_COLORS_RELATIVE_PATH
    ):
      continue
    colors = defaultdict(int)
    contents = input_api.ReadFile(f)
    # Get count for each color defined.
    for line in contents.splitlines(False):
      color = helpers.COLOR_PATTERN.search(line)
      if color:
        colors[color.group(2)] += 1

    # Check duplicates in changed contents.
    for line_number, line in f.ChangedContents():
      color = helpers.COLOR_PATTERN.search(line)
      if color and colors[color.group(2)] > 1:
        errors.append(
          '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
        )
  if errors:
    return [
      output_api.PresubmitError(
        '''
  Android Duplicate Color Declaration Check failed:
    Your new code added new colors by (A)RGB values that are already defined in
    ui/android/java/res/values/color_palette.xml or
    ui/android/java/res/values/one_off_colors.xml, listed below.

    This is banned, please reference the existing color resource from
    color_palette.xml or one_off_colors.xml using @color/... and if needed,
    give the existing color resource a more general name (e.g. baseline_neutral_90).

    See https://crbug.com/775198 for more information.
  ''',
        errors,
      )
    ]
  return []


def _CheckColorPaletteReferences(input_api, output_api):
  """
  Checks colors defined in color_palette.xml are not references in colors.xml.
  """
  warnings = []
  color_palette = None

  for f in IncludedFiles(input_api):
    if not f.LocalPath().endswith('/colors.xml'):
      continue

    if color_palette is None:
      color_palette = _colorXml2Dict(
        input_api.ReadFile(helpers.COLOR_PALETTE_PATH)
      )
    for line_number, line in f.ChangedContents():
      r = helpers.COLOR_REFERENCE_PATTERN.search(line)
      if not r:
        continue
      color = r.group()
      if _removePrefix(color) in color_palette:
        warnings.append(
          '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
        )

  if warnings:
    return [
      output_api.PresubmitPromptWarning(
        '''
  Android Color Palette Reference Check warning:
    Your new color values added in colors.xml are defined in color_palette.xml.

    We can recommend using semantic colors already defined in
    ui/android/java/res/values/semantic_colors_non_adaptive.xml
    or ui/android/java/res/values/semantic_colors_adaptive.xml if possible.

    See https://crbug.com/775198 for more information.
  ''',
        warnings,
      )
    ]
  return []


def _CheckSemanticColorsReferences(input_api, output_api):
  """
  Checks colors defined in semantic_colors_non_adaptive.xml only referencing
  resources in self or color_palette.xml.
  """
  errors = []
  usable_colors = None

  for f in IncludedFiles(input_api):
    if not f.LocalPath().endswith('/semantic_colors_non_adaptive.xml'):
      continue

    if usable_colors is None:
      color_palette = _colorXml2Dict(
        input_api.ReadFile(helpers.COLOR_PALETTE_PATH)
      )
      self_palette = _colorXml2Dict(input_api.ReadFile(f.AbsoluteLocalPath()))
      usable_colors = {**color_palette, **self_palette}
    for line_number, line in f.ChangedContents():
      r = helpers.COLOR_REFERENCE_PATTERN.search(line)
      if not r:
        continue
      color_ref = r.group()
      if _removePrefix(color_ref) not in usable_colors:
        errors.append(
          '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
        )

  if errors:
    return [
      output_api.PresubmitError(
        '''
  Android Semantic Color Reference Check failed:
    Your new color values added in semantic_colors_non_adaptive.xml are not
    defined in ui/android/java/res/values/color_palette.xml, listed below.

    This is banned. Colors in semantic colors can only reference
    the existing color resource from color_palette.xml.

    See https://crbug.com/775198 for more information.
  ''',
        errors,
      )
    ]
  return []


def _CheckNonDynamicColorReference(
  input_api, output_api, lazy_color_state_list_set=LazyColorStateListSet()
):
  """
  Checks for @color references that will not work with dynamic colors.
  """

  warnings = []
  for f in IncludedFiles(
    input_api, allow_list=helpers.DYNAMIC_COLOR_INCLUDED_PATHS
  ):
    for line_number, line in f.ChangedContents():
      r = helpers.COLOR_REFERENCE_PATTERN.search(line)
      if not r:
        continue

      color_name = r.group(1)
      if color_name not in lazy_color_state_list_set.get():
        issue = '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
        warnings.append(issue)

  if warnings:
    return [
      output_api.PresubmitPromptWarning(
        '''
Dynamic Color Reference Check warning:
  Your new code is using @color references. These will not correctly support
  dynamic colors. Instead you should use a @macro that routes into an ?attr.
  Note using color references is currently okay for incognito code, as it should
  not be dynamically colored. See
  https://chromium.googlesource.com/chromium/src/+/main/docs/ui/android/dynamic_colors.md.
          ''',
        warnings,
      )
    ]

  return []


def _CheckXmlNamespacePrefixes(input_api, output_api):
  """Checks consistency of prefixes used for XML namespace names."""
  errors = []
  for f in IncludedFiles(input_api):
    for line_number, line in f.ChangedContents():
      xml_app_namespace = helpers.XML_APP_NAMESPACE_PATTERN.search(line)
      if xml_app_namespace and not xml_app_namespace.group(1) == 'app':
        errors.append(
          '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
        )
  if errors:
    return [
      output_api.PresubmitError(
        '''
  XML Namespace Prefixes Check failed:
    Your new code added new xml namespace declaration that is not consistent
    with other XML files. Namespace "http://schemas.android.com/apk/res-auto"
    should use 'app' prefix:

    xmlns:app="http://schemas.android.com/apk/res-auto"

    See https://crbug.com/850616 for more information.
  ''',
        errors,
      )
    ]
  return []


### text appearance below ###
def _CheckTextAppearance(input_api, output_api):
  """Checks text attributes are only used for text appearance styles in XMLs."""
  text_attributes = [
    'android:textColor',
    'android:textSize',
    'android:textStyle',
    'android:fontFamily',
    'android:textAllCaps',
  ]
  namespace = {'android': 'http://schemas.android.com/apk/res/android'}
  errors = []
  differences = False
  for f in IncludedFiles(input_api):
    try:
      root = ET.fromstring(input_api.ReadFile(f))
    except ET.ParseError:
      print('*' * 80)
      print('Parse error processing file:', f)
      print('*' * 80)
      raise
    # Check if there are text attributes defined outside text appearances.
    for attribute in text_attributes:
      # Get style name that contains text attributes but is not text appearance.
      invalid_styles = []
      for style in root.findall('style') + root.findall('.//style'):
        name = style.get('name')
        is_text_appearance = helpers.TEXT_APPEARANCE_STYLE_PATTERN.search(name)
        item = style.find(".//item[@name='" + attribute + "']")
        if is_text_appearance is None and item is not None:
          invalid_styles.append(name)
      # Append error messages.
      contents = input_api.ReadFile(f)
      style_count = 0
      widget_count = len(root.findall('[@' + attribute + ']', namespace)) + len(
        root.findall('.//*[@' + attribute + ']', namespace)
      )
      for line_number, line in enumerate(contents.splitlines(False)):
        # Error for text attributes in non-text-appearance style.
        if (
          style_count < len(invalid_styles)
          and invalid_styles[style_count] in line
        ):
          errors.append(
            '  %s:%d contains attribute %s\n    \t%s'
            % (f.LocalPath(), line_number + 1, attribute, line.strip())
          )
          style_count += 1
          if f.ChangedContents():
            differences = True
        # Error for text attributes in layout.
        if widget_count > 0 and attribute in line:
          errors.append(
            '  %s:%d contains attribute %s\n    \t%s'
            % (f.LocalPath(), line_number + 1, attribute, line.strip())
          )
          widget_count -= 1
          if f.ChangedContents():
            differences = True
  # TODO(huayinz): Change the path on the error message to the corresponding
  # styles.xml when this check applies to all resource directories.
  if errors:
    message = '''
  Android Text Appearance Check failed:
    Your modified files contain Android text attributes defined outside
    text appearance styles, listed below.

    It is recommended to use the pre-defined text appearance styles in
      src/ui/android/java/res/values/styles.xml

    And to use
      android:textAppearance="@style/SomeTextAppearance"
    in the XML layout whenever possible.

    If your text appearance absolutely has to deviate from the existing
    pre-defined text appearance style, you will need UX approval for adding a
    new text appearance style.

    If your approved text appearance style is a common text appreance style,
    please define it in src/ui/android/java/res/values/styles.xml.

    Otherwise, if your approved text appearance is feature-specific, in
    chrome/android/java/res/values*/styles.xml, please define
      <style name="TextAppearance.YourTextAppearanceName>
        <item name="android:textColor">...</item>
        <item name="android:textSize">...</item>
        ...
      </style>

    Please contact clank-ux@google.com for UX approval, and
    src/chrome/android/java/res/OWNERS for questions.
    See https://crbug.com/775198 for more information.
  '''
    if differences:
      return [output_api.PresubmitError(message, errors)]
    else:
      # Report a warning instead of an error when running "presubmit --all" or
      # "presubmit --files" so that these can run error free.
      return [output_api.PresubmitPromptWarning(message, errors)]
  return []


def _CheckNewTextAppearance(input_api, output_api):
  """Checks whether a new text appearance style is defined."""
  errors = []
  for f in IncludedFiles(input_api):
    for line_number, line in f.ChangedContents():
      if '<style name="TextAppearance.' in line:
        errors.append(
          '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
        )
  if errors:
    return [
      output_api.PresubmitPromptWarning(
        '''
  New Text Appearance in styles.xml Check failed:
    Your new code added, edited or removed a text appearance style.
    If you are removing or editing an existing text appearance style, or your
    new text appearance style is approved by UX, please bypass this check.

    Otherwise, please contact clank-ux@google.com for UX approval, and
    src/chrome/android/java/res/OWNERS for questions.
    See https://crbug.com/775198 for more information.
  ''',
        errors,
      )
    ]
  return []


### unfavored layout attributes below ###
def _CheckLineSpacingAttribute(input_api, output_api):
  """
  Encourage using TextViewWithLeading rather than android:lineSpacingExtra
  and android:lineSpacingMultiplier.
  """
  warnings = []
  attributes = ['android:lineSpacingExtra', 'android:lineSpacingMultiplier']
  for f in IncludedFiles(input_api):
    for line_number, line in f.ChangedContents():
      for attribute in attributes:
        if attribute in line:
          warnings.append(
            '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
          )

  if warnings:
    return [
      output_api.PresubmitPromptWarning(
        '''
  Android XML Widget Check warning:
    Your new code is using android:lineSpacingExtra
    or android:lineSpacingMultiplier, listed below.

    Use org.chromium.ui.widget.TextViewWithLeading instead of
    using android:lineSpacingExtra or android:lineSpacingMultiplier if possible;
    TextViewWithLeading is a TextView with the added leading property, which can
    perform the calculation to setup leading correctly.

    See https://crbug.com/1069805 for more information.
  ''',
        warnings,
      )
    ]

  return []


def _CheckLayoutTranslationAttributes(input_api, output_api):
  """Warns when android:translationX/Y is used in layout XML."""
  warnings = []
  translation_attr_pattern = re.compile(r'\bandroid:translation[XY]\s*=')

  for f in IncludedFiles(input_api):
    if not _is_layout_file(f):
      continue
    for line_number, line in f.ChangedContents():
      if line.lstrip().startswith('<!--'):
        continue
      if translation_attr_pattern.search(line):
        warnings.append(
          '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
        )

  if warnings:
    return [
      output_api.PresubmitPromptWarning(
        '''
  Android Layout Translation Attribute Warning:
    Your new code uses android:translationX or android:translationY in a
    layout XML file, listed below.

    Translation attributes shift pixels post-layout. While touch targets do move
    with the translation, the view's layout bounds remain at the original position,
    meaning sibling views won't adapt to the shift and touch events may get clipped
    by the parent. Use android:layout_margin* attributes for stationary view
    positioning so layout bounds are properly calculated.
  ''',
        warnings,
      )
    ]

  return []


### important for accessibility below ###
def _CheckImportantForAccessibility(input_api, output_api):
  """
  Encourage android:importantForAccessibility="no" rather than
  tools:ignore="ContentDescription" for images that don't need content
  descriptions.
  """
  warnings = []
  attributes = ['tools:ignore="ContentDescription"']
  for f in IncludedFiles(input_api):
    for line_number, line in f.ChangedContents():
      for attribute in attributes:
        if attribute in line:
          warnings.append(
            '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
          )

  if warnings:
    return [
      output_api.PresubmitPromptWarning(
        '''
  Android XML Widget Check warning:
    Your new code is using tools:ignore="ContentDescription", listed below.

    Use android:importantForAccessibility="no" instead of tools:ignore="ContentDescription"
    in your ImageView unless it is important for accessibility and a content description is set
    in Java.

    See https://crbug.com/1245341 for more information.
  ''',
        warnings,
      )
    ]

  return []


### bad style reference below ###
def _CheckBadStyleReference(input_api, output_api):
  """Checks whether style attribute reference could work."""
  errors = []
  for f in IncludedFiles(input_api):
    for line_number, line in f.ChangedContents():
      match = helpers.KNOWN_STYLE_ATTRIBUTE.search(line)
      if match and not helpers.STYLE_REF_PREFIX.search(match.group(2)):
        errors.append(
          '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
        )
  if errors:
    return [
      output_api.PresubmitPromptWarning(
        '''
  Style Reference Check failed:
    Your modified resource file has declared a style attribute, but does not
    prefix the style reference with a ? (for attributes) or @ (for styles). It's
    very likely this style is not being resolved correctly at runtime.
  ''',
        errors,
      )
    ]
  return []


### unfavored android widgets below ###
def _CheckButtonCompatWidgetUsage(input_api, output_api):
  """Encourage using ButtonCompat rather than Button, AppButtonCompat"""
  warnings = []

  for f in IncludedFiles(input_api):
    # layout resource files
    for line_number, line in f.ChangedContents():
      if re.search(r'<Button$', line) or re.search(
        r'<android.support.v7.widget.AppCompatButton$', line
      ):
        warnings.append(
          '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
        )

  if warnings:
    return [
      output_api.PresubmitPromptWarning(
        '''
  Android Widget Check warning:
    Your new code is using Button or AppCompatButton, listed below.

    Use org.chromium.ui.widget.ButtonCompat instead of Button and
    AppCompatButton if possible; ButtonCompat is a Material-styled button with a
    customizable background color. On L devices, this is a true Material button.
    On earlier devices, the button is similar but lacks ripples and a shadow.

    See https://crbug.com/775198 and https://crbug.com/908651 for
    more information.
  ''',
        warnings,
      )
    ]

  return []


### String resource check ###
def _CheckStringResourceQuotesPunctuations(input_api, output_api):
  """Check whether inappropriate quotes are used"""
  warning = '''
  Android String Resources Check failed:
    Your new string is using one or more of generic quotes (\u0022 \\u0022, \u0027 \\u0027,
    \u0060 \\u0060, \u00b4 \\u00B4), which is not encouraged. Instead, quotations marks
    (\u201c \\u201C, \u201d \\u201D, \u2018 \\u2018, \u2019 \\u2019) are usually preferred (see
    https://material.io/archive/guidelines/style/writing.html#writing-capitalization-punctuation).

    Use prime (\u2032 \\u2032) only in abbreviations for feet, arcminutes, and minutes.
    Use double-prime (\u2033 \\u2033) only in abbreviations for inches, arcseconds, and seconds.
    Use the right single quotation mark (\u2019 \\u2019) for apostrophes.

    Please reach out to the UX designer/writer in your team to double check
    which punctuation should be correctly used. Ignore this warning if UX has confirmed.

    Reach out to writing-strings@chromium.org if you have any question about writing strings.
  '''
  return _checkStringResourcePunctuations(
    re.compile('[\u0022\u0027\u0060\u00b4]'), warning, input_api, output_api
  )


def _CheckStringResourceEllipsisPunctuations(input_api, output_api):
  """Check whether inappropriate ellipsis are used"""
  warning = '''
  Android String Resources Check failed:
    Your new string appears to use three periods(\u002e \\u002E) to represent
    an ellipsis, which is not encouraged. Instead, an ellipsis mark
    (\u2026 \\u2026) is usually preferred.

    Please reach out to the UX designer/writer in your team to double check
    which punctuation should be correctly used. Ignore this warning if UX has confirmed.

    Reach out to writing-strings@chromium.org if you have any question about writing strings.
  '''
  return _checkStringResourcePunctuations(
    re.compile('[\u002e]{3}'), warning, input_api, output_api
  )


### helpers ###
def _is_layout_file(f):
  path_components = re.split(r'[\\/]', f.LocalPath())
  return any(
    component == 'layout' or component.startswith('layout-')
    for component in path_components
  )


def _colorXml2Dict(content):
  dct = dict()
  tree = ET.fromstring(content)
  for child in tree:
    dct[child.attrib['name']] = child.text
  return dct


def _removePrefix(color, prefix='@color/'):
  if color.startswith(prefix):
    return color[len(prefix) :]
  return color


def _checkStringResourcePunctuations(regex, warning, input_api, output_api):
  """Check whether inappropriate punctuations are used"""
  warnings = []
  result = []
  # Removing placeholders for parsing purpose:
  # placeholders will be parsed as children of the parent node.
  ph = re.compile(r'<ph>.*</ph>')
  for f in IncludedFiles(input_api, helpers.INCLUDED_GRD_PATHS):
    contents = input_api.ReadFile(f)

    contents = re.sub(ph, '', contents)
    tree = ET.fromstring(contents)

    # some grds don't contain release and messages tags
    if tree.find('release') is None:
      continue
    if tree.find('release').find('messages') is None:
      continue

    messages = tree.find('release').find('messages')

    quotes = set()
    for child in messages:
      if child.tag == 'message':
        lines = child.text.split('\n')
        quotes.update(l for l in lines if regex.search(l))

    # Only report the lines in the changed contents of the current workspace
    for line_number, line in f.ChangedContents():
      lineWithoutPh = re.sub(ph, '', line)
      if lineWithoutPh in quotes:
        warnings.append(
          '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line)
        )

  if warnings:
    result += [output_api.PresubmitPromptWarning(warning, warnings)]
  return result


def _CheckThemeColorAttributes(input_api, output_api):
  """
  Checks whether direct theme color attributes are used in xml files in layout.
  Encourages the usage of Chrome's semantically named colors.
  """
  warnings = []

  # Find the attributes whose value is a theme reference that contains the
  # word "color" or "Color".
  color_theme_attr_pattern = re.compile(
    r'\b(android|app):(\S*)\s*=\s*"\?attr\/.*([Cc]olor)'
  )

  for f in IncludedFiles(input_api):
    if not _is_layout_file(f):
      continue
    for line_number, line in f.ChangedContents():
      if color_theme_attr_pattern.search(line):
        warnings.append(
          '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
        )

  if warnings:
    return [
      output_api.PresubmitPromptWarning(
        '''
      Android Direct Theme Color Attribute Usage:
      Your new code is using a direct theme attribute (?attr/...) for a color
      in a layout file.

      Please use a semantic color macro (e.g., "@macro/default_bg_color")
      to ensure that colors are consistent and support all themes correctly.

      If a suitable semantic color does not exist, you may need to define one.
      ''',
        warnings,
      )
    ]
  return []


### attr resources below ###
def _CheckAttrFileChanges(input_api, output_api):
  """
  Checks if any attr.xml file is changed and fires a warning.
  """
  warnings = []

  for f in IncludedFiles(input_api, helpers.UI_PATHS):
    if f.LocalPath().endswith('attr.xml'):
      warnings.append('  %s\n' % (f.LocalPath()))
  if warnings:
    return [
      output_api.PresubmitPromptWarning(
        '''
  Attr File Change in //ui Warning:
    Changes to attr.xml files were detected. It is uncommon and risky
    to use "?attr/" in UI resource files as the code is shared with webview.
    Please refer to //docs/ui/android/overview.md for guidelines on using attributes.
  ''',
        warnings,
      )
    ]
  return []


def _CheckAttrReferenceInUi(input_api, output_api):
  """
  Checks for new usage of "?attr/" in any of the resource files under //ui.
  """
  warnings = []
  attr_pattern = re.compile(r'\?attr/')

  for f in IncludedFiles(input_api, helpers.UI_PATHS):
    for line_number, line in f.ChangedContents():
      if attr_pattern.search(line):
        warnings.append(
          '  %s:%d\n    \t%s' % (f.LocalPath(), line_number, line.strip())
        )
  if warnings:
    return [
      output_api.PresubmitPromptWarning(
        '''
  New ?attr/ Usage in UI Resources Warning:
    New usage of "?attr/" was detected in UI resource files. It is risky
    to use "?attr/" in UI resource files as the code is shared with webview.
    Please refer to //docs/ui/android/overview.md for guidelines on using attributes.
  ''',
        warnings,
      )
    ]
  return []


def _CheckSettingsXml(input_api, output_api):
  """Checks if Preference XML files are modified and warns about indexing."""
  cc_list = ['jinsukkim@chromium.org', 'adelm@google.com']
  relevant_files = []

  for f in IncludedFiles(input_api):
    if f.Action() != 'A':
      continue

    if not f.LocalPath().endswith('.xml') or '/java/' not in f.LocalPath():
      continue

    content = input_api.ReadFile(f)
    try:
      root = ET.fromstring(content)
      if root.tag == 'PreferenceScreen':
        relevant_files.append(f'  {f.LocalPath()}')
    except ET.ParseError:
      pass

  if not relevant_files:
    return []

  for cc in cc_list:
    output_api.AppendCC(cc)

  return [
    output_api.PresubmitPromptWarning(
      'New preference XML file(s) added. If this fragment wants to be , '
      'searchable and appears in Settings, the corresponding Fragment '
      'should be registered in SearchIndexProviderRegistry.java and '
      'implemented using BaseSearchIndexProvider. If this preference '
      'requires any bundle arguments, then they must be set using '
      '#getExtras. Otherwise, it will crash the browser when launched '
      'through search.',
      relevant_files,
    )
  ]


### VectorDrawable icon checks below ###
_PATH_DATA_ATTR_RE = re.compile(
  r'\bandroid:pathData\s*=\s*(?:"[^"]*"|\'[^\']*\')', re.DOTALL
)


class _LazyDimenResolver:
  """Shares one lazily-loaded DimenResolver across vector presubmit checks."""

  def __init__(self, root_path=None):
    self._root_path = (
      pathlib.Path(root_path)
      if root_path is not None
      else pathlib.Path(helpers.SRC_ROOT)
    )
    self._resolver = None

  def get(self, icon_utils):
    if self._resolver is None:
      self._resolver = icon_utils.DimenResolver.from_repo(self._root_path)
    return self._resolver


def _is_vector_exempt_path(unix_path):
  normalized = unix_path.replace('\\', '/')
  return bool(helpers.VECTOR_EXEMPT_PATH_PATTERN.search(normalized))


def _is_vector_large(vec_root, unix_path, icon_utils, dimen_resolver):
  """Returns True if a non-canonical <vector> exceeds icon size (> 48dp)."""
  # Canonical icons under //components/browser_ui/icons/android are always
  # subject to the icon contract regardless of size (matching
  # inspect_vector_xml).
  if icon_utils.classify_location(unix_path.replace('\\', '/')) == 'canonical':
    return False
  android_ns = 'http://schemas.android.com/apk/res/android'
  raw_w = (vec_root.get(f'{{{android_ns}}}width') or '').strip()
  raw_h = (vec_root.get(f'{{{android_ns}}}height') or '').strip()
  lit_w = icon_utils.parse_dp(raw_w)
  lit_h = icon_utils.parse_dp(raw_h)
  if max(lit_w or 0.0, lit_h or 0.0) > icon_utils.DEFAULT_ICON_MAX_DP:
    return True
  resolved = None
  if raw_w.startswith('@dimen/') or raw_h.startswith('@dimen/'):
    if isinstance(dimen_resolver, _LazyDimenResolver):
      resolved = dimen_resolver.get(icon_utils)
    else:
      resolved = dimen_resolver
  return icon_utils.is_large_vector(vec_root, dimen_resolver=resolved)


def _changed_lines_touch_path_data(contents, changed_line_nums):
  """Returns True if any changed line falls inside an android:pathData span."""
  for match in _PATH_DATA_ATTR_RE.finditer(contents):
    start_line = contents.count('\n', 0, match.start()) + 1
    end_line = contents.count('\n', 0, match.end()) + 1
    if any(ln in changed_line_nums for ln in range(start_line, end_line + 1)):
      return True
  return False


def _local_tag(tag):
  return tag.rsplit('}', 1)[-1]


def _mask_xml_comments(contents):
  """Replaces XML comment characters with spaces while preserving linebreaks."""
  return re.sub(
    r'<!--.*?-->',
    lambda m: re.sub(r'[^\n]', ' ', m.group(0)),
    contents,
    flags=re.DOTALL,
  )


def _CheckVectorDrawableTinting(input_api, output_api, dimen_resolver=None):
  """Enforces Chrome on Android VectorDrawable tinting rules.

  See //components/browser_ui/icons/android/README.md for the contract.
  """
  if getattr(input_api, 'no_diffs', False):
    return []

  errors = []
  android_ns = 'http://schemas.android.com/apk/res/android'
  tint_attr = f'{{{android_ns}}}tint'
  tint_mode_attr = f'{{{android_ns}}}tintMode'
  fill_attr = f'{{{android_ns}}}fillColor'
  stroke_attr = f'{{{android_ns}}}strokeColor'
  root_tint_line_re = re.compile(r'\bandroid:tint\s*=')

  icon_utils = None
  resolver = (
    dimen_resolver if dimen_resolver is not None else _LazyDimenResolver()
  )

  # Scope to Chrome-owned chrome/ and components/ drawable XMLs where
  # @macro/default_icon_color exists (excluding WebView-shared, standalone
  # sample/WebAPK, and test trees).
  for f in IncludedFiles(
    input_api, allow_list=helpers.VECTOR_ICON_INCLUDED_PATHS
  ):
    unix_path = f.UnixLocalPath()
    if _is_vector_exempt_path(unix_path):
      continue
    is_new = f.Action() == 'A'
    changed_contents = None
    if not is_new:
      changed_contents = list(f.ChangedContents())
      if not changed_contents:
        continue
    local_path = f.LocalPath()
    contents = input_api.ReadFile(f)
    if '<vector' not in contents:
      continue
    try:
      root = ET.fromstring(contents)
    except ET.ParseError:
      continue
    if _local_tag(root.tag) != 'vector':
      continue

    # Exclude non-icon tintMode="multiply" shadow drawables.
    if (root.get(tint_mode_attr) or '').strip().lower() == 'multiply':
      continue

    # 1. Disallow root android:tint and ?attr/colorControlNormal.
    if is_new:
      if root.get(tint_attr):
        errors.append(
          f'  {local_path}: root android:tint="{root.get(tint_attr)}" is '
          'disallowed (cleared by ImageViewCompat.setImageTintList(v, null)).'
        )
      for elem in root.iter():
        for val in elem.attrib.values():
          if val.strip() in helpers.DISALLOWED_VECTOR_TINT_ATTRS:
            errors.append(
              f'  {local_path}: disallowed theme attribute "{val.strip()}".'
            )
    else:
      uncommented_lines = _mask_xml_comments(contents).splitlines()
      old_uncommented = None
      had_root_tint_before = False
      for line_num, line in changed_contents:
        clean_line = (
          uncommented_lines[line_num - 1]
          if 1 <= line_num <= len(uncommented_lines)
          else line
        )
        stripped = clean_line.strip()
        if not stripped:
          continue
        has_root_tint = bool(root_tint_line_re.search(clean_line))
        matching_bad_attrs = [
          bad_attr
          for bad_attr in helpers.DISALLOWED_VECTOR_TINT_ATTRS
          if bad_attr in clean_line
        ]
        if not has_root_tint and not matching_bad_attrs:
          continue
        if old_uncommented is None:
          old_uncommented = _mask_xml_comments('\n'.join(f.OldContents()))
          had_root_tint_before = bool(root_tint_line_re.search(old_uncommented))
        if has_root_tint and not had_root_tint_before:
          errors.append(
            f'  {local_path}:{line_num}: do not add root android:tint '
            f'({line.strip()}).'
          )
        for bad_attr in matching_bad_attrs:
          if bad_attr not in old_uncommented:
            errors.append(
              f'  {local_path}:{line_num}: disallowed theme attribute '
              f'"{bad_attr}" ({line.strip()}).'
            )

    # 2. Enforce fill/stroke contract on newly added vectors.
    if is_new:
      if icon_utils is None:
        icon_utils = _get_icon_utils()
      basename = os.path.basename(unix_path)
      is_notification = basename.startswith('ic_sys_')
      if is_notification:
        for elem in root.iter():
          if _local_tag(elem.tag) == 'gradient':
            errors.append(
              f'  {local_path}: notification stencil ic_sys_* must not '
              'contain <gradient>.'
            )
          for val in elem.attrib.values():
            if '@macro/' in val or '?attr/' in val or '?android:attr/' in val:
              errors.append(
                f'  {local_path}: notification stencil ic_sys_* must not '
                f'reference "{val}".'
              )
          if _local_tag(elem.tag) == 'path':
            for attr_key, attr_label in (
              (fill_attr, 'android:fillColor'),
              (stroke_attr, 'android:strokeColor'),
            ):
              color_val = (elem.get(attr_key) or '').strip()
              if (
                not icon_utils.is_transparent_color(color_val)
                and color_val != icon_utils.NOTIFICATION_FILL_COLOR
              ):
                errors.append(
                  f'  {local_path}: notification stencil ic_sys_* path must '
                  f'use {attr_label}="@android:color/white" '
                  f'(found "{color_val}").'
                )
      else:
        meta = icon_utils.parse_icon_metadata(contents)
        is_explicit_color = bool(
          meta and (meta.multi_color or meta.fixed_color)
        )
        if not is_explicit_color and not _is_vector_large(
          root, unix_path, icon_utils, resolver
        ):
          has_gradient = any(
            _local_tag(elem.tag) == 'gradient' for elem in root.iter()
          )
          if has_gradient:
            errors.append(
              f'  {local_path}: gradient vector must be tagged with '
              '<!-- icon: multi-color --> or <!-- icon: fixed-color -->.'
            )
          for elem in root.iter():
            if _local_tag(elem.tag) != 'path':
              continue
            for attr_key in (fill_attr, stroke_attr):
              color_val = (elem.get(attr_key) or '').strip()
              if icon_utils.is_transparent_color(color_val):
                continue
              if color_val != icon_utils.MONOCHROME_FILL_COLOR:
                errors.append(
                  f'  {local_path}: monochrome vector path must use '
                  f'"{icon_utils.MONOCHROME_FILL_COLOR}" '
                  f'(found "{color_val}"). '
                  'If intentionally multi-color/fixed-color, add '
                  '<!-- icon: multi-color --> or <!-- icon: fixed-color -->.'
                )

  if errors:
    return [
      output_api.PresubmitError(
        '''
  Android VectorDrawable Icon Contract Check failed:
    Monochrome Chrome UI icons must set
      android:fillColor="@macro/default_icon_color"
    on <path> elements with zero root android:tint and zero
    ?attr/colorControlNormal.

    - Run tools/android/icons/normalize_icon.py to normalize icons.
    - For multi-color / fixed-color icons, add <!-- icon: multi-color --> or
      <!-- icon: fixed-color --> (root android:tint is still disallowed).
    - For notification small icons, name the file ic_sys_*.xml and use
      android:fillColor="@android:color/white" with no theme attributes/macros.

    See //components/browser_ui/icons/android/README.md for details.
  ''',
        errors,
      )
    ]
  return []


def _CheckDuplicateVectorPathData(
  input_api, output_api, repo_root=None, dimen_resolver=None
):
  """Warns on new or modified vectors with duplicate normalized pathData."""
  if getattr(input_api, 'no_diffs', False):
    return []

  android_ns = 'http://schemas.android.com/apk/res/android'
  tint_mode_attr = f'{{{android_ns}}}tintMode'
  icon_utils = None
  root_path = (
    pathlib.Path(repo_root)
    if repo_root is not None
    else pathlib.Path(helpers.SRC_ROOT)
  )
  resolver = (
    dimen_resolver
    if dimen_resolver is not None
    else _LazyDimenResolver(root_path=root_path)
  )

  def _is_large_or_multiply(vec_root, path_str):
    if (vec_root.get(tint_mode_attr) or '').strip().lower() == 'multiply':
      return True
    return _is_vector_large(vec_root, path_str, icon_utils, resolver)

  candidates = []
  for f in IncludedFiles(
    input_api, allow_list=helpers.VECTOR_ICON_INCLUDED_PATHS
  ):
    unix_path = f.UnixLocalPath()
    if _is_vector_exempt_path(unix_path):
      continue
    if os.path.basename(unix_path).startswith('ic_sys_'):
      continue
    is_new = f.Action() == 'A'
    changed_line_nums = None
    if not is_new:
      changed_line_nums = {line_num for line_num, _ in f.ChangedContents()}
      if not changed_line_nums:
        continue
    local_path = f.LocalPath()
    contents = input_api.ReadFile(f)
    if '<vector' not in contents:
      continue
    if not is_new and not _changed_lines_touch_path_data(
      contents, changed_line_nums
    ):
      continue
    try:
      root = ET.fromstring(contents)
    except ET.ParseError:
      continue
    if _local_tag(root.tag) != 'vector':
      continue
    if icon_utils is None:
      icon_utils = _get_icon_utils()
    if _is_large_or_multiply(root, unix_path):
      continue
    candidates.append((unix_path, local_path, contents, is_new))

  if not candidates:
    return []

  deleted_paths = {
    f.UnixLocalPath()
    for f in input_api.AffectedFiles(include_deletes=True)
    if f.Action() == 'D'
  }
  candidate_paths = {unix_path for unix_path, _, _, _ in candidates}

  existing_index = icon_utils.build_fingerprint_index(
    root_path, roots=('chrome', 'components')
  )
  filtered_index = defaultdict(list)
  for fp, paths in existing_index.items():
    for posix_p in paths:
      if (
        posix_p in deleted_paths
        or posix_p in candidate_paths
        or _is_vector_exempt_path(posix_p)
        or os.path.basename(posix_p).startswith('ic_sys_')
      ):
        continue
      filtered_index[fp].append(posix_p)

  indexed_eligible_cache = {}

  def _is_indexed_match_eligible(posix_p):
    if posix_p in indexed_eligible_cache:
      return indexed_eligible_cache[posix_p]
    eligible = True
    try:
      match_root = ET.parse(root_path / posix_p).getroot()
      if _local_tag(match_root.tag) == 'vector' and _is_large_or_multiply(
        match_root, posix_p
      ):
        eligible = False
    except (ET.ParseError, OSError):
      pass
    indexed_eligible_cache[posix_p] = eligible
    return eligible

  # Process modified files before newly added files (and sort by path) so
  # in-CL duplicate reporting is deterministic regardless of file iteration
  # order.
  ordered_candidates = sorted(candidates, key=lambda c: (c[3], c[0]))

  warnings = []
  seen_in_cl = defaultdict(list)
  for unix_path, local_path, contents, _ in ordered_candidates:
    fp = icon_utils.compute_vector_fingerprint(contents)
    if not fp:
      continue
    matches = [
      p for p in filtered_index.get(fp, []) if _is_indexed_match_eligible(p)
    ]
    matches.extend(seen_in_cl[fp])
    seen_in_cl[fp].append(unix_path)
    if matches:
      matches_str = ', '.join(sorted(set(matches)))
      warnings.append(
        f'  {local_path} duplicates existing pathData: {matches_str}'
      )

  if warnings:
    return [
      output_api.PresubmitPromptWarning(
        '''
  Android Duplicate VectorDrawable PathData Warning:
    One or more vector drawables have identical normalized pathData to another
    vector drawable in the repository.

    Please reuse the existing drawable (or consolidate it into
    //components/browser_ui/icons/android:java_resources) instead of keeping a
    duplicate copy. See //components/browser_ui/icons/android/README.md.
  ''',
        warnings,
      )
    ]
  return []
