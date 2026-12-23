#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests for icon_utils.py.

Note: This is an AI-generated developer tool (not shipped production code);
always verify produced output.
"""

import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import icon_utils  # noqa: E402


class IconMetadataTest(unittest.TestCase):
  def test_parse_and_format_google_symbol_metadata(self):
    xml = (
      '<?xml version="1.0" encoding="utf-8"?>\n'
      '<!-- icon: name=close style=gm3 wght=400 opsz=24 fill=0 -->\n'
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"/>\n'
    )
    meta = icon_utils.parse_icon_metadata(xml)
    self.assertIsNotNone(meta)
    self.assertEqual(meta.name, 'close')
    self.assertEqual(meta.style, 'gm3')
    self.assertEqual(meta.wght, 400)
    self.assertEqual(meta.opsz, 24)
    self.assertEqual(meta.fill, 0)
    self.assertFalse(meta.multi_color)
    self.assertFalse(meta.fixed_color)
    self.assertEqual(
      icon_utils.format_icon_metadata(meta),
      '<!-- icon: name=close style=gm3 wght=400 opsz=24 fill=0 -->',
    )

  def test_parse_custom_and_exception_tags(self):
    custom = icon_utils.parse_icon_metadata('<!-- icon: style=custom -->')
    self.assertEqual(custom.style, 'custom')
    self.assertEqual(
      icon_utils.format_icon_metadata(custom),
      '<!-- icon: style=custom -->',
    )

    multi = icon_utils.parse_icon_metadata('<!-- icon: multi-color -->')
    self.assertTrue(multi.multi_color)
    self.assertEqual(
      icon_utils.format_icon_metadata(multi),
      '<!-- icon: multi-color -->',
    )

    fixed = icon_utils.parse_icon_metadata('<!-- icon: fixed-color -->')
    self.assertTrue(fixed.fixed_color)
    self.assertEqual(
      icon_utils.format_icon_metadata(fixed),
      '<!-- icon: fixed-color -->',
    )

    self.assertIsNone(icon_utils.parse_icon_metadata('<vector/>'))


class PathDataTest(unittest.TestCase):
  def test_tokenize_edge_cases(self):
    # Concatenated decimals, negative separators, implicit M->L, compact arcs.
    cmds = icon_utils.tokenize_path_data('M1.5-2.5.5 3a5,5 0 0110,0L1e1,2e-1z')
    self.assertEqual(cmds[0], ('M', [1.5, -2.5]))
    self.assertEqual(cmds[1], ('L', [0.5, 3.0]))
    self.assertEqual(cmds[2], ('a', [5.0, 5.0, 0.0, 0.0, 1.0, 10.0, 0.0]))
    self.assertEqual(cmds[3], ('L', [10.0, 0.2]))
    self.assertEqual(cmds[4], ('z', []))

  def test_tokenize_rejects_stray_tokens_after_close(self):
    with self.assertRaises(ValueError):
      icon_utils.tokenize_path_data('M0,0L10,10Z 5,5')
    with self.assertRaises(ValueError):
      icon_utils.tokenize_path_data('M0,0z;')

  def test_translate_google_symbols_viewbox(self):
    # viewBox="0 -960 960 960" -> shift by dy=+960.
    shifted = icon_utils.translate_path_data(
      'M160-480L480-160h80v-80H240V-800Z', 0, 960
    )
    self.assertEqual(shifted, 'M160,480L480,800h80v-80H240V160Z')

  def test_translate_initial_lowercase_m_is_absolute(self):
    # First `m` is absolute per SVG spec; subsequent `m` is relative.
    shifted = icon_utils.translate_path_data('m10-950l5,5m10,10z', 0, 960)
    self.assertEqual(shifted, 'm10,10l5,5m10,10z')

  def test_canonicalize_matches_relative_and_absolute_exports(self):
    # Relative fonts.google.com style (h, v, q, t, z).
    rel_path = 'M100,200h200v100q0,50 -50,50t-50,50z'
    # Equivalent Android Studio absolute export (L, Q, Z).
    abs_path = 'M100,200L300,200L300,300Q300,350 250,350Q200,350 200,400Z'
    self.assertEqual(
      icon_utils.canonicalize_path_data(rel_path),
      icon_utils.canonicalize_path_data(abs_path),
    )

  def test_fingerprint_distinguishes_viewports_and_transforms(self):
    xml_960 = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="960" android:viewportHeight="960">'
      '<path android:fillColor="#000" android:pathData="M0,100h10v10z"/>'
      '</vector>'
    )
    xml_24 = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<path android:fillColor="#000" android:pathData="M0,100L10,100L10,110Z"/>'
      '</vector>'
    )
    xml_group_translate = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="960.0" android:viewportHeight="960.0">'
      '<group android:translateY="960">'
      '<path android:fillColor="@macro/default_icon_color"'
      ' android:pathData="M0,-860L10,-860L10,-850Z"/>'
      '</group>'
      '</vector>'
    )
    xml_rotated = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="960" android:viewportHeight="960">'
      '<group android:rotation="180" android:pivotX="480" android:pivotY="480">'
      '<path android:fillColor="#000" android:pathData="M0,100h10v10z"/>'
      '</group>'
      '</vector>'
    )
    xml_stroked = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="960" android:viewportHeight="960">'
      '<path android:strokeColor="#000" android:pathData="M0,100h10v10z"/>'
      '</vector>'
    )
    # Pure <group translateY="960"> matches pre-translated pathData.
    self.assertEqual(
      icon_utils.compute_vector_fingerprint(xml_960),
      icon_utils.compute_vector_fingerprint(xml_group_translate),
    )
    self.assertNotEqual(
      icon_utils.compute_vector_fingerprint(xml_960),
      icon_utils.compute_vector_fingerprint(xml_24),
    )
    self.assertNotEqual(
      icon_utils.compute_vector_fingerprint(xml_960),
      icon_utils.compute_vector_fingerprint(xml_rotated),
    )
    self.assertNotEqual(
      icon_utils.compute_vector_fingerprint(xml_960),
      icon_utils.compute_vector_fingerprint(xml_stroked),
    )

  def test_fingerprint_distinguishes_colored_palettes_but_matches_monochrome(
    self,
  ):
    viridian = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="48" android:viewportHeight="48">'
      '<path android:fillColor="@color/ntp_color_viridian_primary"'
      ' android:pathData="M0,0h48v48h-48z"/>'
      '</vector>'
    )
    blue = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="48" android:viewportHeight="48">'
      '<path android:fillColor="@color/ntp_color_blue_primary"'
      ' android:pathData="M0,0h48v48h-48z"/>'
      '</vector>'
    )
    viridian_dup = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="48" android:viewportHeight="48">'
      '<path android:fillColor="@color/ntp_color_viridian_primary"'
      ' android:pathData="M0,0L48,0L48,48L0,48Z"/>'
      '</vector>'
    )
    self.assertNotEqual(
      icon_utils.compute_vector_fingerprint(viridian),
      icon_utils.compute_vector_fingerprint(blue),
    )
    self.assertEqual(
      icon_utils.compute_vector_fingerprint(viridian),
      icon_utils.compute_vector_fingerprint(viridian_dup),
    )

    # Monochrome canonical vs legacy root-tinted white still match.
    mono = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<path android:fillColor="@macro/default_icon_color"'
      ' android:pathData="M0,0h24v24h-24z"/>'
      '</vector>'
    )
    legacy = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="24" android:viewportHeight="24"'
      ' android:tint="?attr/colorControlNormal">'
      '<path android:fillColor="@android:color/white"'
      ' android:pathData="M0,0h24v24h-24z"/>'
      '</vector>'
    )
    self.assertEqual(
      icon_utils.compute_vector_fingerprint(mono),
      icon_utils.compute_vector_fingerprint(legacy),
    )

  def test_fingerprint_skips_paintless_bounding_box_paths(self):
    clean = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<path android:fillColor="@macro/default_icon_color"'
      ' android:pathData="M2,2h20v20z"/>'
      '</vector>'
    )
    with_bbox = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<path android:pathData="M0,0h24v24H0z"/>'
      '<path android:fillColor="#00000000" android:pathData="M0,0h24v24H0z"/>'
      '<path android:fillColor="@macro/default_icon_color"'
      ' android:pathData="M2,2h20v20z"/>'
      '</vector>'
    )
    self.assertEqual(
      icon_utils.compute_vector_fingerprint(clean),
      icon_utils.compute_vector_fingerprint(with_bbox),
    )

  def test_find_android_vector_files_includes_res_variants(self):
    with tempfile.TemporaryDirectory() as tmp:
      repo = pathlib.Path(tmp)
      for rel in (
        'components/payments/minimal_java_res/drawable/pay.xml',
        'chrome/browser/ar/res-arcore/drawable/ar.xml',
        'chrome/android/java/res/drawable/base.xml',
      ):
        fpath = repo / rel
        fpath.parent.mkdir(parents=True, exist_ok=True)
        fpath.write_text(
          '<vector xmlns:android="http://schemas.android.com/apk/res/android"/>',
          encoding='utf-8',
        )
      found = [
        p.relative_to(repo).as_posix()
        for p in icon_utils.find_android_vector_files(repo)
      ]
      self.assertEqual(len(found), 3)
      self.assertIn(
        'components/payments/minimal_java_res/drawable/pay.xml', found
      )
      self.assertIn('chrome/browser/ar/res-arcore/drawable/ar.xml', found)


class ColorAndSvgConversionTest(unittest.TestCase):
  def test_android_hex_to_css_alpha_first(self):
    self.assertEqual(icon_utils.android_hex_to_css('#FFF'), '#ffffff')
    self.assertEqual(icon_utils.android_hex_to_css('#FF1A73E8'), '#1a73e8')
    self.assertEqual(
      icon_utils.android_hex_to_css('#80FF0000'), 'rgba(255,0,0,0.502)'
    )
    self.assertEqual(
      icon_utils.android_hex_to_css('#00000000'), 'rgba(0,0,0,0.000)'
    )

  def test_vector_to_svg_monochrome_and_root_tint(self):
    xml = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:width="24dp" android:height="24dp"'
      ' android:viewportWidth="960" android:viewportHeight="960">'
      '<path android:fillColor="@macro/default_icon_color"'
      ' android:fillType="evenOdd" android:pathData="M0,0h960v960z"/>'
      '</vector>'
    )
    svg = icon_utils.vector_xml_to_svg(xml, svg_id_prefix='t1')
    self.assertIn('viewBox="0 0 960 960"', svg)
    self.assertIn('fill="currentColor"', svg)
    self.assertIn('fill-rule="evenodd"', svg)

    # Root android:tint (SRC_IN) recolors dark non-transparent fills too,
    # while keeping #00000000 transparent fills as fill="none".
    dark_tinted = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="24" android:viewportHeight="24"'
      ' android:tint="?attr/colorControlNormal">'
      '<path android:fillColor="#000000" android:pathData="M0,0h24v24z"/>'
      '<path android:fillColor="#00000000" android:pathData="M1,1h2v2z"/>'
      '</vector>'
    )
    tinted_svg = icon_utils.vector_xml_to_svg(dark_tinted, svg_id_prefix='t2')
    self.assertIn('fill="currentColor"', tinted_svg)
    self.assertIn('fill="none"', tinted_svg)

    # tintMode="multiply" does not replace underlying fills with currentColor.
    multiply_xml = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="24" android:viewportHeight="24"'
      ' android:tint="#33000000" android:tintMode="multiply">'
      '<path android:fillColor="#1A73E8" android:pathData="M0,0h24v24z"/>'
      '</vector>'
    )
    multiply_svg = icon_utils.vector_xml_to_svg(
      multiply_xml, svg_id_prefix='t3'
    )
    self.assertIn('fill="#1a73e8"', multiply_svg)

  def test_vector_to_svg_escapes_double_quotes(self):
    xml = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<path android:fillColor="#000000"'
      ' android:pathData="M0,0&quot; onload=&quot;alert(1)"/>'
      '</vector>'
    )
    svg = icon_utils.vector_xml_to_svg(xml, svg_id_prefix='q1')
    self.assertNotIn('onload="alert', svg)
    self.assertIn('&quot;', svg)

  def test_vector_to_svg_clip_group_and_gradient(self):
    xml = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' xmlns:aapt="http://schemas.android.com/aapt"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<group android:translateX="2" android:rotation="90"'
      ' android:pivotX="12" android:pivotY="12">'
      '<clip-path android:pathData="M0,0h24v24h-24z"/>'
      '<path android:pathData="M2,2h20v20h-20z">'
      '<aapt:attr name="android:fillColor">'
      '<gradient android:type="linear" android:startX="0" android:startY="0"'
      ' android:endX="24" android:endY="24">'
      '<item android:offset="0" android:color="#FF0000"/>'
      '<item android:offset="1" android:color="#800000FF"/>'
      '</gradient>'
      '</aapt:attr>'
      '</path>'
      '</group>'
      '</vector>'
    )
    svg = icon_utils.vector_xml_to_svg(xml, svg_id_prefix='g1')
    self.assertIn('<clipPath id="g1_c1">', svg)
    self.assertIn('clip-path="url(#g1_c1)"', svg)
    self.assertIn('<linearGradient id="g1_g1"', svg)
    self.assertIn('fill="url(#g1_g1)"', svg)
    self.assertIn('rgba(0,0,255,0.502)', svg)
    self.assertIn('translate(14,12) rotate(90) translate(-12,-12)', svg)

  def test_color_resolver_light_dark_macros_and_unresolved(self):
    with tempfile.TemporaryDirectory() as tmp:
      repo = pathlib.Path(tmp)
      ui_vals = repo / 'ui/android/java/res/values'
      ui_vals.mkdir(parents=True)
      (ui_vals / 'one_off_colors.xml').write_text(
        '<resources>'
        '<color name="viridian_light">#566253</color>'
        '<color name="viridian_dark">#A8B5A4</color>'
        '</resources>',
        encoding='utf-8',
      )
      feat_day = repo / 'chrome/browser/ntp/java/res/values'
      feat_night = repo / 'chrome/browser/ntp/java/res/values-night'
      feat_day.mkdir(parents=True)
      feat_night.mkdir(parents=True)
      (feat_day / 'colors.xml').write_text(
        '<resources>'
        '<color name="ntp_viridian">@color/viridian_light</color>'
        '</resources>',
        encoding='utf-8',
      )
      (feat_night / 'colors.xml').write_text(
        '<resources>'
        '<color name="ntp_viridian">@color/viridian_dark</color>'
        '</resources>',
        encoding='utf-8',
      )
      macro_dir = (
        repo
        / 'components/browser_ui/styles/android/java/res_color_macros/values'
      )
      macro_dir.mkdir(parents=True)
      (macro_dir / 'semantic_colors_dynamic.xml').write_text(
        '<resources>'
        '<macro name="default_bg_color">?attr/colorSurface</macro>'
        '</resources>',
        encoding='utf-8',
      )

      resolver = icon_utils.ColorResolver.from_repo(repo)
      xml = (
        '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
        ' android:viewportWidth="48" android:viewportHeight="48">'
        '<path android:fillColor="@color/ntp_viridian" android:pathData="M0,0h48v48z"/>'
        '<path android:fillColor="@macro/default_bg_color" android:pathData="M0,0h24v24z"/>'
        '<path android:fillColor="?attr/colorPrimaryContainer" android:pathData="M0,0h12v12z"/>'
        '<path android:fillColor="@color/missing_token" android:pathData="M0,0h6v6z"/>'
        '</vector>'
      )
      unresolved: set[str] = set()
      svg = icon_utils.vector_xml_to_svg(
        xml,
        svg_id_prefix='c1',
        color_resolver=resolver,
        unresolved_colors=unresolved,
      )
      self.assertIn('fill="light-dark(#566253, #a8b5a4)"', svg)
      self.assertIn('var(--md-sys-color-surface', svg)
      self.assertIn('var(--md-sys-color-primary-container', svg)
      self.assertEqual(unresolved, {'@color/missing_token'})

  def test_transparent_stop_color_and_light_dark_use_transparent_keyword(self):
    self.assertTrue(icon_utils.is_transparent_color('transparent'))
    self.assertTrue(icon_utils.is_transparent_color('NONE'))
    resolver = icon_utils.ColorResolver(
      {'adaptive_fade': '@android:color/transparent'},
      dark_color_map={'adaptive_fade': '#1A73E8'},
    )
    xml = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' xmlns:aapt="http://schemas.android.com/aapt"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<path android:fillColor="@color/adaptive_fade"'
      ' android:pathData="M0,0h24v24z"/>'
      '<path android:pathData="M0,0h24v24z">'
      '<aapt:attr name="android:fillColor">'
      '<gradient android:type="linear" android:startColor="#00000000"'
      ' android:endColor="#FF0000"/>'
      '</aapt:attr>'
      '</path>'
      '</vector>'
    )
    svg = icon_utils.vector_xml_to_svg(
      xml, svg_id_prefix='tr', color_resolver=resolver
    )
    self.assertIn('fill="light-dark(transparent, #1a73e8)"', svg)
    self.assertIn('stop-color="transparent"', svg)
    self.assertNotIn('stop-color="none"', svg)
    self.assertNotIn('light-dark(none', svg)

  def test_infer_symbol_name_gates_on_known_symbols(self):
    known = {'close', 'arrow_back'}
    self.assertEqual(
      icon_utils.infer_symbol_name('ic_close_24dp', known_symbols=known),
      'close',
    )
    self.assertIsNone(
      icon_utils.infer_symbol_name(
        'viridian_color_palette', known_symbols=known
      )
    )
    explicit = icon_utils.IconMetadata(name='custom_gs2_sym', style='gs2')
    self.assertEqual(
      icon_utils.infer_symbol_name(
        'ic_custom_gs2_sym_24dp', explicit, known_symbols=known
      ),
      'custom_gs2_sym',
    )


class LocationAndInspectionTest(unittest.TestCase):
  def test_classify_location(self):
    self.assertEqual(
      icon_utils.classify_location(
        'components/browser_ui/icons/android/java/res/drawable/'
        'ic_close_24dp.xml'
      ),
      'canonical',
    )
    self.assertEqual(
      icon_utils.classify_location(
        'ui/android/java/res_icons/drawable/ic_globe_24dp.xml'
      ),
      'ui_icons',
    )
    self.assertEqual(
      icon_utils.classify_location(
        'chrome/android/java/res/drawable/ic_foo_24dp.xml'
      ),
      'outside_canonical',
    )

  def test_inspect_vector_large_dimen_and_stroke_only(self):
    with tempfile.TemporaryDirectory() as tmp:
      repo = pathlib.Path(tmp)
      vdir = repo / 'chrome/android/java/res/values'
      vdir.mkdir(parents=True)
      (vdir / 'dimens.xml').write_text(
        '<resources><dimen name="hero_w">348dp</dimen></resources>',
        encoding='utf-8',
      )
      dimens = icon_utils.DimenResolver.from_repo(repo)
      xml = (
        '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
        ' android:width="@dimen/hero_w" android:height="150dp"'
        ' android:viewportWidth="348" android:viewportHeight="150">'
        '<path android:fillColor="#1A73E8" android:pathData="M0,0h348v150z"/>'
        '</vector>'
      )
      info = icon_utils.inspect_vector_xml(
        'chrome/android/java/res/drawable/hero_banner.xml',
        xml,
        dimen_resolver=dimens,
      )
      self.assertTrue(info.is_large)
      self.assertEqual(info.width_dp, 348.0)

    stroke_only = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:width="24dp" android:height="24dp"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<path android:strokeColor="@macro/default_icon_color"'
      ' android:strokeWidth="2" android:pathData="M2,2h20v20z"/>'
      '</vector>'
    )
    stroke_info = icon_utils.inspect_vector_xml(
      'chrome/android/java/res/drawable/ic_stroke.xml', stroke_only
    )
    self.assertEqual(stroke_info.category, 'monochrome')

    white_and_stroke = (
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:width="24dp" android:height="24dp"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<path android:fillColor="#FFFFFF" android:strokeColor="#1A73E8"'
      ' android:pathData="M2,2h20v20z"/>'
      '</vector>'
    )
    ws_info = icon_utils.inspect_vector_xml(
      'chrome/android/java/res/drawable/ic_badge.xml', white_and_stroke
    )
    self.assertEqual(ws_info.category, 'multi-color')


if __name__ == '__main__':
  unittest.main()
