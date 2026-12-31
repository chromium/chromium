#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests for normalize_icon.py.

Note: This is an AI-generated developer tool (not shipped production code);
always verify produced output.
"""

import gzip
import io
import pathlib
import sys
import tempfile
import unittest
from unittest import mock
import xml.etree.ElementTree as ET

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import icon_utils  # noqa: E402
import normalize_icon  # noqa: E402

SAMPLE_GOOGLE_SYMBOLS_SVG = (
  '<svg xmlns="http://www.w3.org/2000/svg" height="24px"'
  ' viewBox="0 -960 960 960" width="24px" fill="#1f1f1f">'
  '<path d="m256-200-56-56 224-224-224-224 56-56 224 224 224-224 56 56'
  '-224 224 224 224-56 56-224-224-224 224Z"/></svg>'
)


class BuildSymbolUrlTest(unittest.TestCase):
  def test_gm3_default_rond_zero(self):
    url = normalize_icon.build_symbol_url('close')
    self.assertEqual(
      url,
      'https://fonts.gstatic.com/render/v1/Google+Symbols/960px/'
      'close.svg?var=opsz,wght,FILL,GRAD,ROND@24,400,0,0,0',
    )

  def test_gm3_filled_and_custom_rond(self):
    url = normalize_icon.build_symbol_url(
      'account_circle', opsz=20, wght=500, fill=True, rond=100
    )
    self.assertEqual(
      url,
      'https://fonts.gstatic.com/render/v1/Google+Symbols/960px/'
      'account_circle.svg?var=opsz,wght,FILL,GRAD,ROND@20,500,1,0,100',
    )

  def test_gs2_omits_grad_and_rond(self):
    url = normalize_icon.build_symbol_url('close', style='gs2', opsz=24)
    self.assertEqual(
      url,
      'https://fonts.gstatic.com/render/v1/Google+Symbols+2/960px/'
      'close.svg?var=opsz,wght,FILL@24,400,0',
    )

  def test_invalid_inputs(self):
    with self.assertRaises(ValueError):
      normalize_icon.build_symbol_url('close', style='custom')
    with self.assertRaises(ValueError):
      normalize_icon.build_symbol_url('close', opsz=18)
    with self.assertRaises(ValueError):
      normalize_icon.build_symbol_url('   ')
    with self.assertRaises(ValueError):
      normalize_icon.build_symbol_url('close', style='gs2', rond=100)


class SvgConversionTest(unittest.TestCase):
  def test_svg_shifts_negative_viewbox_y(self):
    vec = normalize_icon.svg_to_vector_element(SAMPLE_GOOGLE_SYMBOLS_SVG)
    xml = normalize_icon.normalize_vector_element(
      vec,
      mode='monochrome',
      copyright_year=2026,
      metadata=icon_utils.IconMetadata(
        name='close', style='gm3', wght=400, opsz=24, fill=0
      ),
    )
    self.assertIn(
      '<!-- icon: name=close style=gm3 wght=400 opsz=24 fill=0 -->', xml
    )
    self.assertIn('android:viewportWidth="960"', xml)
    self.assertIn('android:viewportHeight="960"', xml)
    self.assertIn('android:fillColor="@macro/default_icon_color"', xml)
    self.assertNotIn('android:tint=', xml)
    # Initial `m256-200` becomes `m256,760` after +960 Y shift.
    self.assertIn('android:pathData="m256,760', xml)

  def test_svg_skips_defs_and_inherits_stroke(self):
    svg_with_defs = (
      '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">'
      '<defs><clipPath id="c"><path d="M0,0h24v24z"/></clipPath></defs>'
      '<g fill="#1A73E8"><path d="M2,2h10v10z"/></g>'
      '</svg>'
    )
    vec = normalize_icon.svg_to_vector_element(
      svg_with_defs, allow_multi_color=True
    )
    paths = list(vec)
    self.assertEqual(len(paths), 1)
    self.assertEqual(
      paths[0].get(f'{{{icon_utils.ANDROID_NS}}}fillColor'), '#1A73E8'
    )

    inherited_stroke_svg = (
      '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24"'
      ' fill="none" stroke="currentColor" stroke-width="2">'
      '<path d="M2,2h20v20z"/>'
      '</svg>'
    )
    with self.assertRaises(ValueError):
      normalize_icon.svg_to_vector_element(inherited_stroke_svg)

  def test_svg_evenodd_and_rejections(self):
    evenodd_svg = (
      '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">'
      '<path fill-rule="evenodd" d="M0,0h24v24z"/>'
      '</svg>'
    )
    vec = normalize_icon.svg_to_vector_element(evenodd_svg)
    xml = normalize_icon.normalize_vector_element(vec, copyright_year=2026)
    self.assertIn('android:fillType="evenOdd"', xml)

    with self.assertRaises(ValueError):
      normalize_icon.svg_to_vector_element(
        '<svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="10"/></svg>'
      )
    with self.assertRaises(ValueError):
      normalize_icon.svg_to_vector_element(
        '<svg viewBox="0 0 24 24">'
        '<path transform="scale(2)" d="M0,0h10v10z"/></svg>'
      )
    with self.assertRaises(ValueError):
      normalize_icon.svg_to_vector_element(
        '<svg viewBox="0 0 24 24"><style>.a{fill:#fff}</style>'
        '<path class="a" d="M0,0h10v10z"/></svg>'
      )
    with self.assertRaises(ValueError):
      normalize_icon.svg_to_vector_element(
        '<svg viewBox="0 0 24 24">'
        '<path clip-path="url(#c)" d="M0,0h10v10z"/></svg>'
      )

  def test_svg_style_precedence_css_colors_opacity_and_aspect_ratio(self):
    # Last CSS declaration wins, case-insensitive, !important stripped,
    # CSS #RRGGBBAA -> Android #AARRGGBB, 50% opacity -> 0.5, implicit
    # stroke-width="1", non-square viewBox preserves aspect ratio.
    svg = (
      '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 48 24">'
      '<path style="FILL:#FF0000; fill:#11223380 !important; '
      'fill-opacity:50%; stroke:black; stroke-opacity:50%" '
      'd="M0,0h48v24z"/>'
      '</svg>'
    )
    vec = normalize_icon.svg_to_vector_element(
      svg, size_dp=24, allow_multi_color=True
    )
    self.assertEqual(vec.get(f'{{{icon_utils.ANDROID_NS}}}width'), '24dp')
    self.assertEqual(vec.get(f'{{{icon_utils.ANDROID_NS}}}height'), '12dp')
    p = list(vec)[0]
    self.assertEqual(
      p.get(f'{{{icon_utils.ANDROID_NS}}}fillColor'), '#80112233'
    )
    self.assertEqual(p.get(f'{{{icon_utils.ANDROID_NS}}}fillAlpha'), '0.5')
    self.assertEqual(
      p.get(f'{{{icon_utils.ANDROID_NS}}}strokeColor'), '#000000'
    )
    self.assertEqual(p.get(f'{{{icon_utils.ANDROID_NS}}}strokeWidth'), '1')
    self.assertEqual(p.get(f'{{{icon_utils.ANDROID_NS}}}strokeAlpha'), '0.5')

    # AAPT2-invalid paint values must be rejected.
    with self.assertRaises(ValueError):
      normalize_icon.svg_to_vector_element(
        '<svg viewBox="0 0 24 24"><path fill="url(#g)" d="M0,0h24v24z"/></svg>',
        allow_multi_color=True,
      )


class NormalizeXmlTest(unittest.TestCase):
  def test_strips_root_tint_preserves_year_and_tools_namespace(self):
    legacy_xml = (
      '<?xml version="1.0" encoding="utf-8"?>\n'
      '<!--\n'
      'Copyright 2021 The Chromium Authors\n'
      'Use of this source code is governed by a BSD-style license that can be\n'
      'found in the LICENSE file.\n'
      '-->\n'
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"\n'
      '    xmlns:tools="http://schemas.android.com/tools"\n'
      '    tools:ignore="VectorRaster"\n'
      '    android:width="24dp"\n'
      '    android:height="24dp"\n'
      '    android:viewportWidth="960"\n'
      '    android:viewportHeight="960"\n'
      '    android:tint="?attr/colorControlNormal">\n'
      '  <path\n'
      '      android:fillColor="@android:color/white"\n'
      '      android:pathData="M0,0h960v960z"/>\n'
      '</vector>\n'
    )
    out = normalize_icon.normalize_xml_text(
      legacy_xml,
      name='close',
      style='gm3',
      wght=400,
      opsz=24,
      fill=0,
      auto_mirrored=True,
    )
    self.assertIn('Copyright 2021 The Chromium Authors', out)
    self.assertIn('xmlns:tools="http://schemas.android.com/tools"', out)
    self.assertIn('tools:ignore="VectorRaster"', out)
    self.assertIn(
      '<!-- icon: name=close style=gm3 wght=400 opsz=24 fill=0 -->', out
    )
    self.assertIn('android:autoMirrored="true"', out)
    self.assertIn('android:fillColor="@macro/default_icon_color"', out)
    self.assertNotIn('android:tint', out)
    self.assertNotIn('colorControlNormal', out)
    # Output must remain valid XML.
    ET.fromstring(out)

  def test_escapes_double_quotes_in_serialized_attributes(self):
    xml = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:name="a&quot;b" android:width="24dp" android:height="24dp"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<path android:fillColor="#000" android:pathData="M0,0h24v24z"/>'
      '</vector>'
    )
    out = normalize_icon.normalize_xml_text(xml)
    self.assertIn('android:name="a&quot;b"', out)
    ET.fromstring(out)

  def test_refuses_silent_flatten_of_multi_color_and_flattens_gradients(self):
    multi_xml = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:width="24dp" android:height="24dp"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<path android:fillColor="#4285F4" android:pathData="M0,0h12v12z"/>'
      '<path android:fillColor="#EA4335" android:pathData="M12,12h12v12z"/>'
      '</vector>'
    )
    with self.assertRaises(ValueError):
      normalize_icon.normalize_xml_text(multi_xml, mode='monochrome')

    out = normalize_icon.normalize_xml_text(multi_xml, mode='multi-color')
    self.assertIn('<!-- icon: multi-color -->', out)
    self.assertIn('#4285F4', out)
    self.assertIn('#EA4335', out)

    grad_xml = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' xmlns:aapt="http://schemas.android.com/aapt"'
      ' android:width="24dp" android:height="24dp"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<path android:pathData="M0,0h24v24z">'
      '<aapt:attr name="android:fillColor">'
      '<gradient android:type="linear" android:startColor="#FF0000"'
      ' android:endColor="#0000FF"/>'
      '</aapt:attr>'
      '</path>'
      '</vector>'
    )
    with self.assertRaises(ValueError):
      normalize_icon.normalize_xml_text(grad_xml, mode='monochrome')
    flat = normalize_icon.normalize_xml_text(
      grad_xml, mode='monochrome', force_monochrome=True
    )
    self.assertNotIn('<gradient', flat)
    self.assertNotIn('xmlns:aapt', flat)
    self.assertIn('android:fillColor="@macro/default_icon_color"', flat)

  def test_refuses_tint_mode_multiply_without_force(self):
    shadow_xml = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:width="24dp" android:height="24dp"'
      ' android:viewportWidth="24" android:viewportHeight="24"'
      ' android:tint="#33000000" android:tintMode="multiply">'
      '<path android:fillColor="#FFFFFF" android:pathData="M0,0h24v24z"/>'
      '</vector>'
    )
    with self.assertRaises(ValueError):
      normalize_icon.normalize_xml_text(shadow_xml)
    forced = normalize_icon.normalize_xml_text(
      shadow_xml, force_monochrome=True
    )
    self.assertNotIn('tintMode', forced)

  def test_notification_and_custom_modes(self):
    xml = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:width="24dp" android:height="24dp"'
      ' android:viewportWidth="960" android:viewportHeight="960"'
      ' android:tint="@macro/default_icon_color">'
      '<path android:fillColor="@macro/default_icon_color"'
      ' android:pathData="M0,0h960v960z"/>'
      '</vector>'
    )
    notif = normalize_icon.normalize_xml_text(xml, mode='notification')
    self.assertIn('android:fillColor="@android:color/white"', notif)
    self.assertNotIn('@macro/', notif)
    self.assertNotIn('android:tint', notif)

    # Notification mode rejects theme attrs/macros on non-path elements too.
    bad_notif = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:width="?attr/actionBarSize" android:height="24dp"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<path android:fillColor="@android:color/white"'
      ' android:pathData="M0,0h24v24z"/>'
      '</vector>'
    )
    with self.assertRaises(ValueError):
      normalize_icon.normalize_xml_text(bad_notif, mode='notification')

    custom = normalize_icon.normalize_xml_text(xml, mode='custom')
    self.assertIn('<!-- icon: style=custom -->', custom)
    self.assertIn('android:fillColor="@macro/default_icon_color"', custom)

  def test_fixed_and_multi_color_handle_root_tint_explicitly(self):
    tinted_fixed = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:width="24dp" android:height="24dp"'
      ' android:viewportWidth="24" android:viewportHeight="24"'
      ' android:tint="@color/my_brand_blue">'
      '<path android:fillColor="@android:color/white"'
      ' android:pathData="M0,0h24v24z"/>'
      '</vector>'
    )
    out = normalize_icon.normalize_xml_text(tinted_fixed, mode='fixed-color')
    self.assertIn('<!-- icon: fixed-color -->', out)
    self.assertIn('android:fillColor="@color/my_brand_blue"', out)
    self.assertNotIn('android:tint', out)

    # Disallowed root tint must still be rejected in fixed-color mode.
    bad_fixed = tinted_fixed.replace(
      '@color/my_brand_blue', '?attr/colorControlNormal'
    )
    with self.assertRaises(ValueError):
      normalize_icon.normalize_xml_text(bad_fixed, mode='fixed-color')

    # Multi-color mode refuses root SRC_IN tint instead of discarding it.
    with self.assertRaises(ValueError):
      normalize_icon.normalize_xml_text(tinted_fixed, mode='multi-color')

    # Non-src_in tintMode (e.g. src_atop) is guarded in all modes.
    src_atop = tinted_fixed.replace(
      'android:tint="@color/my_brand_blue"',
      'android:tint="@color/my_brand_blue" android:tintMode="src_atop"',
    )
    with self.assertRaises(ValueError):
      normalize_icon.normalize_xml_text(src_atop, mode='fixed-color')
    with self.assertRaises(ValueError):
      normalize_icon.normalize_xml_text(src_atop, mode='monochrome')

  def test_monochrome_guards_semantic_colors_preserves_alpha_and_comments(self):
    # Single non-neutral semantic color is refused without --fixed-color or
    # --force-monochrome.
    brand_xml = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:width="24dp" android:height="24dp"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<path android:fillColor="@color/default_red"'
      ' android:pathData="M0,0h24v24z"/>'
      '</vector>'
    )
    with self.assertRaises(ValueError):
      normalize_icon.normalize_xml_text(brand_xml)

    # Idempotency: re-normalizing a tagged fixed-color file without repeating
    # --fixed-color preserves the tag and color.
    tagged_fixed = (
      '<!-- icon: fixed-color -->\n'
      '<!-- TODO(crbug.com/123): keep comment -->\n' + brand_xml
    )
    idem = normalize_icon.normalize_xml_text(tagged_fixed)
    self.assertIn('<!-- icon: fixed-color -->', idem)
    self.assertIn('<!-- TODO(crbug.com/123): keep comment -->', idem)
    self.assertIn('android:fillColor="@color/default_red"', idem)

    # Translucent neutral hex (#80000000) folds alpha into android:fillAlpha.
    alpha_xml = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:width="24dp" android:height="24dp"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '  <!-- inner note -->'
      '  <path android:fillColor="#80000000" android:pathData="M0,0h24v24z"/>'
      '</vector>'
    )
    out = normalize_icon.normalize_xml_text(alpha_xml)
    self.assertIn('android:fillColor="@macro/default_icon_color"', out)
    self.assertIn('android:fillAlpha="0.502"', out)
    self.assertIn('<!-- inner note -->', out)

  def test_svg_case_insensitive_none_and_transparent(self):
    svg = (
      '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24">'
      '<path fill="NONE" stroke="transparent" d="M0,0h24v24z"/>'
      '<path fill="transparent" stroke="NONE" d="M1,1h2v2z"/>'
      '<path fill="#000" stroke="NONE" d="M2,2h20v20z"/>'
      '</svg>'
    )
    vec = normalize_icon.svg_to_vector_element(svg, size_dp=24)
    out = normalize_icon.normalize_vector_element(vec, mode='monochrome')
    self.assertNotIn('NONE', out)
    self.assertNotIn('transparent', out)
    self.assertIn('android:fillColor="@macro/default_icon_color"', out)


class NormalizeCliTest(unittest.TestCase):
  def test_cli_icon_fetch_and_duplicate_warning(self):
    with tempfile.TemporaryDirectory() as tmp:
      repo = pathlib.Path(tmp)
      existing_dir = repo / 'chrome/android/java/res/drawable'
      existing_dir.mkdir(parents=True)
      # Pre-existing icon with same pathData as SAMPLE_GOOGLE_SYMBOLS_SVG
      # (after +960 Y shift).
      shifted_d = icon_utils.translate_path_data(
        'm256-200-56-56 224-224-224-224 56-56 224 224 224-224 56 56'
        '-224 224 224 224-56 56-224-224-224 224Z',
        0,
        960,
      )
      (existing_dir / 'ic_existing_close.xml').write_text(
        '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
        ' android:width="24dp" android:height="24dp"'
        ' android:viewportWidth="960" android:viewportHeight="960">'
        '<path android:fillColor="@macro/default_icon_color"'
        f' android:pathData="{shifted_d}"/>'
        '</vector>',
        encoding='utf-8',
      )

      gz_bytes = gzip.compress(SAMPLE_GOOGLE_SYMBOLS_SVG.encode('utf-8'))
      mock_resp = mock.MagicMock()
      mock_resp.read.return_value = gz_bytes
      mock_resp.headers = {'Content-Encoding': 'gzip'}
      mock_resp.__enter__.return_value = mock_resp

      out_file = (
        repo / 'components/browser_ui/icons/android/java/res/drawable/'
        'ic_close_24dp.xml'
      )
      stderr = io.StringIO()
      with mock.patch('urllib.request.urlopen', return_value=mock_resp):
        with mock.patch('sys.stderr', stderr):
          rc = normalize_icon.main(
            [
              '--icon',
              'close',
              '--repo-root',
              str(repo),
              '-o',
              str(out_file),
            ]
          )

      self.assertEqual(rc, 0)
      self.assertTrue(out_file.is_file())
      content = out_file.read_text(encoding='utf-8')
      self.assertIn(
        '<!-- icon: name=close style=gm3 wght=400 opsz=24 fill=0 -->',
        content,
      )
      self.assertIn('ic_existing_close.xml', stderr.getvalue())

  def test_cli_protects_frozen_ui_icons_dir(self):
    with tempfile.TemporaryDirectory() as tmp:
      repo = pathlib.Path(tmp)
      ui_icon = repo / 'ui/android/java/res_icons/drawable/ic_globe_24dp.xml'
      ui_icon.parent.mkdir(parents=True)
      ui_icon.write_text(
        '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
        ' android:width="24dp" android:height="24dp"'
        ' android:viewportWidth="24" android:viewportHeight="24"'
        ' android:tint="?android:attr/colorControlNormal">'
        '<path android:fillColor="@android:color/white"'
        ' android:pathData="M0,0h24v24z"/>'
        '</vector>',
        encoding='utf-8',
      )
      stderr = io.StringIO()
      with mock.patch('sys.stderr', stderr):
        rc = normalize_icon.main(
          ['--in-place', '--repo-root', str(repo), str(ui_icon)]
        )
      self.assertEqual(rc, 1)
      self.assertIn('frozen WebView icon', stderr.getvalue())

  def test_cli_output_conflict_requires_overwrite_and_prints_header(self):
    with tempfile.TemporaryDirectory() as tmp:
      repo = pathlib.Path(tmp)
      svg_file = repo / 'input.svg'
      svg_file.write_text(SAMPLE_GOOGLE_SYMBOLS_SVG, encoding='utf-8')
      out_file = (
        repo / 'components/browser_ui/icons/android/java/res/drawable/'
        'ic_close_24dp.xml'
      )
      out_file.parent.mkdir(parents=True)
      original_content = (
        '<!-- icon: name=close style=gm3 wght=400 opsz=24 fill=0 -->\n'
        '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
        ' android:width="24dp" android:height="24dp"'
        ' android:viewportWidth="24" android:viewportHeight="24">'
        '<path android:fillColor="@macro/default_icon_color"'
        ' android:pathData="M0,0h24v24z"/>'
        '</vector>\n'
      )
      out_file.write_text(original_content, encoding='utf-8')

      # Without --overwrite: exits non-zero, prints existing header, preserves
      # file.
      stderr = io.StringIO()
      with mock.patch('sys.stderr', stderr):
        rc = normalize_icon.main(
          [
            '--svg',
            str(svg_file),
            '--name',
            'close',
            '--style',
            'gs2',
            '--no-check-duplicates',
            '--repo-root',
            str(repo),
            '-o',
            str(out_file),
          ]
        )
      self.assertEqual(rc, 1)
      self.assertIn(
        '<!-- icon: name=close style=gm3 wght=400 opsz=24 fill=0 -->',
        stderr.getvalue(),
      )
      self.assertIn('--overwrite', stderr.getvalue())
      self.assertEqual(out_file.read_text(encoding='utf-8'), original_content)

      # With --overwrite: succeeds and replaces the existing file.
      stderr_ok = io.StringIO()
      with mock.patch('sys.stderr', stderr_ok):
        rc = normalize_icon.main(
          [
            '--svg',
            str(svg_file),
            '--name',
            'close',
            '--style',
            'gs2',
            '--no-check-duplicates',
            '--repo-root',
            str(repo),
            '--overwrite',
            '-o',
            str(out_file),
          ]
        )
      self.assertEqual(rc, 0)
      self.assertIn('style=gs2', out_file.read_text(encoding='utf-8'))

  def test_cli_output_conflict_untagged_file_prints_none(self):
    with tempfile.TemporaryDirectory() as tmp:
      repo = pathlib.Path(tmp)
      svg_file = repo / 'input.svg'
      svg_file.write_text(SAMPLE_GOOGLE_SYMBOLS_SVG, encoding='utf-8')
      out_file = repo / 'existing.xml'
      out_file.write_text('<vector/>\n', encoding='utf-8')

      stderr = io.StringIO()
      with mock.patch('sys.stderr', stderr):
        rc = normalize_icon.main(
          [
            '--svg',
            str(svg_file),
            '--no-check-duplicates',
            '--repo-root',
            str(repo),
            '-o',
            str(out_file),
          ]
        )
      self.assertEqual(rc, 1)
      self.assertIn('(none)', stderr.getvalue())
      self.assertIn('--overwrite', stderr.getvalue())


if __name__ == '__main__':
  unittest.main()
