#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests for generate_gallery.py.

Note: This is an AI-generated developer tool (not shipped production code);
always verify produced output.
"""

import json
import pathlib
import re
import struct
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import generate_gallery  # noqa: E402


class GenerateGalleryTest(unittest.TestCase):
  def _create_fake_repo(self, root: pathlib.Path) -> None:
    # Color palette and dimens for @color/ and @dimen/ resolution.
    values_dir = root / 'ui/android/java/res/values'
    values_dir.mkdir(parents=True)
    (values_dir / 'color_palette.xml').write_text(
      '<?xml version="1.0" encoding="utf-8"?>\n'
      '<resources>\n'
      '  <color name="baseline_primary_40">#0B57D0</color>\n'
      '</resources>\n',
      encoding='utf-8',
    )
    (values_dir / 'dimens.xml').write_text(
      '<?xml version="1.0" encoding="utf-8"?>\n'
      '<resources>\n'
      '  <dimen name="onboarding_w">200dp</dimen>\n'
      '</resources>\n',
      encoding='utf-8',
    )

    # 1. Canonical icon.
    canon_dir = root / 'components/browser_ui/icons/android/java/res/drawable'
    canon_dir.mkdir(parents=True)
    (canon_dir / 'ic_close_24dp.xml').write_text(
      '<?xml version="1.0" encoding="utf-8"?>\n'
      '<!-- icon: name=close style=gm3 wght=400 opsz=24 fill=0 -->\n'
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"\n'
      '    android:width="24dp" android:height="24dp"\n'
      '    android:viewportWidth="960" android:viewportHeight="960">\n'
      '  <path android:fillColor="@macro/default_icon_color"\n'
      '      android:pathData="M100,100h760v760h-760z"/>\n'
      '</vector>\n',
      encoding='utf-8',
    )

    # 2. Frozen WebView / UI icon.
    ui_dir = root / 'ui/android/java/res_icons/drawable'
    ui_dir.mkdir(parents=True)
    (ui_dir / 'ic_arrow_back_24dp.xml').write_text(
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:width="24dp" android:height="24dp"'
      ' android:viewportWidth="24" android:viewportHeight="24"'
      ' android:autoMirrored="true"'
      ' android:tint="?android:attr/colorControlNormal">'
      '<path android:fillColor="@android:color/white"'
      ' android:pathData="M20,11H7.83L12,4l-8,8 8,8z"/>'
      '</vector>\n',
      encoding='utf-8',
    )

    # 3. Outside-canonical duplicate + BUILD.gn with imported .gni source list
    # (including `sources = list_a + list_b` and comments) and multiple targets.
    legacy_dir = root / 'chrome/android/java/res/drawable'
    legacy_dir.mkdir(parents=True)
    (root / 'chrome/android/chrome_java_resources.gni').write_text(
      'chrome_java_resources = [\n'
      '  "java/res/drawable/legacy_close.xml",\n'
      '  # "java/res/drawable/commented_out.xml",\n'
      ']\n'
      'extra_resources = [\n'
      '  "java/res/drawable/onboarding_illustration.xml",\n'
      ']\n',
      encoding='utf-8',
    )
    (root / 'chrome/android/BUILD.gn').write_text(
      'import("//chrome/android/chrome_java_resources.gni")\n'
      'android_resources("chrome_base_module_resources") {\n'
      '  sources = [ "java/res_base/drawable/ic_launcher.xml" ]\n'
      '}\n'
      'android_resources("chrome_app_java_resources") {\n'
      '  sources = chrome_java_resources + extra_resources\n'
      '}\n',
      encoding='utf-8',
    )
    # Ancestor BUILD.gn with a single target must NOT claim unlisted files in
    # child directories.
    (root / 'components/BUILD.gn').write_text(
      'android_resources("unrelated_browsertests_resources") {\n'
      '  sources = [ "other/res/drawable/foo.xml" ]\n'
      '}\n',
      encoding='utf-8',
    )
    unlisted_dir = root / 'components/unlisted_feature/java/res/drawable'
    unlisted_dir.mkdir(parents=True)
    (unlisted_dir / 'ic_unlisted.xml').write_text(
      '<!-- icon: name=foo style=custom -->\n'
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:width="24dp" android:height="24dp"'
      ' android:viewportWidth="24" android:viewportHeight="24">'
      '<path android:fillColor="@macro/default_icon_color"'
      ' android:pathData="M2,2h20v20z"/>'
      '</vector>\n',
      encoding='utf-8',
    )
    # Skipped <animated-vector> file to ensure monotonic IDs without collision.
    (legacy_dir / 'anim_skip.xml').write_text(
      '<animated-vector xmlns:android='
      '"http://schemas.android.com/apk/res/android"/>\n',
      encoding='utf-8',
    )
    (legacy_dir / 'legacy_close.xml').write_text(
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:width="24dp" android:height="24dp"'
      ' android:viewportWidth="960" android:viewportHeight="960"'
      ' android:tint="?attr/colorControlNormal">'
      '<path android:fillColor="@android:color/white"'
      ' android:pathData="M100,100L860,100L860,860L100,860Z"/>'
      '</vector>\n',
      encoding='utf-8',
    )

    # 4. Large vector (> 48dp via @dimen/) that should be grouped separately.
    (legacy_dir / 'onboarding_illustration.xml').write_text(
      '<vector xmlns:android="http://schemas.android.com/apk/res/android"'
      ' android:width="@dimen/onboarding_w" android:height="120dp"'
      ' android:viewportWidth="200" android:viewportHeight="120">'
      '<path android:fillColor="@color/baseline_primary_40"'
      ' android:pathData="M0,0h200v120h-200z"/>'
      '</vector>\n',
      encoding='utf-8',
    )

    # 5. Non-vector shape drawable (must be ignored).
    (legacy_dir / 'rounded_bg.xml').write_text(
      '<shape xmlns:android="http://schemas.android.com/apk/res/android"/>\n',
      encoding='utf-8',
    )

    # 6. Multi-density raster PNG (grouped into 1 logical entry) + 9-patch
    # (must be ignored).
    def make_png(w: int, h: int) -> bytes:
      ihdr = struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)
      crc = zlib.crc32(b'IHDR' + ihdr) & 0xFFFFFFFF
      return (
        b'\x89PNG\r\n\x1a\n'
        + struct.pack('>I', len(ihdr))
        + b'IHDR'
        + ihdr
        + struct.pack('>I', crc)
      )

    hdpi_dir = root / 'chrome/android/java/res/drawable-hdpi'
    xxhdpi_dir = root / 'chrome/android/java/res/drawable-xxhdpi'
    night_xxxhdpi_dir = root / 'chrome/android/java/res/drawable-night-xxxhdpi'
    nodpi_dir = root / 'chrome/android/java/res/drawable-nodpi'
    hdpi_dir.mkdir(parents=True)
    xxhdpi_dir.mkdir(parents=True)
    night_xxxhdpi_dir.mkdir(parents=True)
    nodpi_dir.mkdir(parents=True)
    (hdpi_dir / 'ic_legacy_png_24dp.png').write_bytes(make_png(36, 36))
    (xxhdpi_dir / 'ic_legacy_png_24dp.png').write_bytes(make_png(72, 72))
    (night_xxxhdpi_dir / 'ic_legacy_png_24dp.png').write_bytes(make_png(96, 96))
    (nodpi_dir / 'widget_preview.png').write_bytes(make_png(200, 120))
    (hdpi_dir / 'ignored_shadow.9.png').write_bytes(make_png(16, 16))

  def test_collect_groups_duplicates_gn_targets_and_renders_html(self):
    with tempfile.TemporaryDirectory() as tmp:
      repo = pathlib.Path(tmp)
      self._create_fake_repo(repo)
      badges_file = repo / 'badges.json'
      badges_file.write_text(
        json.dumps(
          {
            'components/browser_ui/icons/android/java/res/drawable/'
            'ic_close_24dp.xml': ['overlay', '__GALLERY_JS__']
          }
        ),
        encoding='utf-8',
      )
      out_html = repo / 'gallery.html'

      rc = generate_gallery.main(
        [
          '--repo-root',
          str(repo),
          '--badges-json',
          str(badges_file),
          '--commit',
          'abc123456789deadbeef',
          '-o',
          str(out_html),
        ]
      )
      self.assertEqual(rc, 0)
      html = out_html.read_text(encoding='utf-8')

      # Dynamic palettes, two tabs, add dialog, slider, zero go/ links.
      self.assertIn('--md-sys-color-primary', html)
      self.assertIn('data-palette="green"', html)
      self.assertIn('data-palette="pink"', html)
      self.assertIn('data-palette="amber"', html)
      self.assertIn('id="size-slider"', html)
      self.assertIn('id="add-icon-dialog"', html)
      self.assertIn('data-tab="migration"', html)
      self.assertIn('scopeSvgIds', html)
      self.assertIn('https://fonts.google.com/icons?icon.query=close', html)
      self.assertIn(
        'https://source.chromium.org/chromium/chromium/src/+/main:', html
      )
      self.assertNotIn('__GALLERY_CSS__', html)
      self.assertNotIn('__GALLERY_DATA__', html)
      self.assertNotIn('<script>\n__GALLERY_JS__', html)
      self.assertNotIn('http://go/', html)
      self.assertNotIn('https://go/', html)

      match = re.search(
        r'<script id="gallery-data" type="application/json">(.*?)</script>',
        html,
        re.DOTALL,
      )
      self.assertIsNotNone(match)
      payload = json.loads(match.group(1))
      self.assertEqual(payload['stats']['total'], 5)
      self.assertEqual(payload['stats']['canonical'], 1)
      self.assertEqual(payload['stats']['uiIcons'], 1)
      self.assertEqual(payload['stats']['outside'], 2)
      self.assertEqual(payload['stats']['large'], 1)
      self.assertEqual(payload['stats']['rasterPngs'], 2)
      self.assertEqual(payload['stats']['rasterPngFiles'], 4)
      self.assertEqual(payload['stats']['duplicateClusters'], 1)
      self.assertEqual(payload['stats']['commit'], 'abc123456789')
      self.assertEqual(
        payload['stats']['commitUrl'],
        'https://crrev.com/abc123456789deadbeef',
      )
      self.assertEqual(
        payload['stats']['iconsCatalogUrl'], 'https://fonts.google.com/icons'
      )
      # SKILL.md does not exist in fake repo, so skillCodeSearchUrl stays empty.
      self.assertEqual(payload['stats']['skillCodeSearchUrl'], '')
      self.assertTrue(payload['stats']['generatedAtIso'].endswith('Z'))

      # All IDs across vectors and PNGs must be unique (even with skipped XMLs).
      ids = [ic['id'] for ic in payload['icons']]
      self.assertEqual(len(ids), len(set(ids)))

      by_name = {ic['name']: ic for ic in payload['icons']}
      self.assertEqual(by_name['ic_close_24dp']['section'], 'canonical')
      self.assertEqual(
        by_name['ic_close_24dp']['gnTarget'],
        '//components/browser_ui/icons/android:java_resources',
      )
      self.assertEqual(
        by_name['ic_close_24dp']['badges'], ['overlay', '__GALLERY_JS__']
      )
      self.assertEqual(
        by_name['ic_close_24dp']['duplicates'],
        ['chrome/android/java/res/drawable/legacy_close.xml'],
      )
      self.assertEqual(by_name['ic_arrow_back_24dp']['section'], 'ui_icons')
      self.assertIsNone(by_name['ic_arrow_back_24dp']['symbolName'])
      self.assertEqual(by_name['ic_arrow_back_24dp']['symbolUrl'], '')
      self.assertEqual(
        by_name['ic_arrow_back_24dp']['gnTarget'],
        '//ui/android:ui_icons_resources',
      )
      self.assertIsNone(by_name['legacy_close']['symbolName'])
      self.assertEqual(by_name['legacy_close']['symbolUrl'], '')
      self.assertEqual(
        by_name['legacy_close']['gnTarget'],
        '//chrome/android:chrome_app_java_resources',
      )
      self.assertEqual(
        by_name['onboarding_illustration']['gnTarget'],
        '//chrome/android:chrome_app_java_resources',
      )
      # Unlisted file under ancestor BUILD.gn must stay unresolved (''), and
      # style=custom must suppress Google Symbols links even when name= is set.
      self.assertEqual(by_name['ic_unlisted']['gnTarget'], '')
      self.assertIsNone(by_name['ic_unlisted']['symbolName'])
      self.assertEqual(by_name['ic_unlisted']['symbolUrl'], '')
      self.assertEqual(by_name['onboarding_illustration']['section'], 'large')
      self.assertEqual(by_name['onboarding_illustration']['symbolUrl'], '')
      self.assertIn('#0b57d0', by_name['onboarding_illustration']['svg'])
      # Day variant (xxhdpi) beats night-xxxhdpi as primary preview.
      self.assertEqual(by_name['ic_legacy_png_24dp']['assetType'], 'png')
      self.assertFalse(by_name['ic_legacy_png_24dp']['isNight'])
      self.assertIn('drawable-xxhdpi', by_name['ic_legacy_png_24dp']['path'])
      self.assertEqual(by_name['ic_legacy_png_24dp']['symbolUrl'], '')
      self.assertEqual(by_name['ic_legacy_png_24dp']['gnTarget'], '')
      self.assertEqual(by_name['ic_legacy_png_24dp']['section'], 'raster_png')
      self.assertEqual(by_name['ic_legacy_png_24dp']['widthDp'], 24.0)
      self.assertEqual(len(by_name['ic_legacy_png_24dp']['densityFiles']), 3)
      self.assertTrue(
        by_name['ic_legacy_png_24dp']['imgDataUri'].startswith(
          'data:image/png;base64,'
        )
      )
      # nodpi PNGs must not report raw pixels as dp.
      self.assertIsNone(by_name['widget_preview']['widthDp'])
      self.assertEqual(by_name['widget_preview']['pixelWidth'], 200)
      self.assertNotIn('ignored_shadow.9', by_name)

      # Non-http(s) CLI URLs must be rejected.
      with self.assertRaises(SystemExit):
        generate_gallery.main(
          [
            '--repo-root',
            str(repo),
            '--icons-catalog-url',
            'javascript:alert(1)',
            '-o',
            str(out_html),
          ]
        )

  def test_safe_json_escapes_script_close_and_local_commits(self):
    entries = [
      {
        'id': 0,
        'name': 'evil',
        'path': 'chrome/android/java/res/drawable/evil.xml',
        'gnTarget': '//chrome/android:chrome_app_java_resources',
        'section': 'outside_canonical',
        'locationGroup': 'outside_canonical',
        'area': 'chrome/android',
        'category': 'monochrome',
        'style': 'untagged',
        'widthDp': 24.0,
        'heightDp': 24.0,
        'viewportWidth': 24.0,
        'viewportHeight': 24.0,
        'autoMirrored': False,
        'rootTint': None,
        'isNight': False,
        'isLarge': False,
        'symbolName': 'evil',
        'symbolUrl': '',
        'codeSearchUrl': '',
        'fingerprint': 'abc',
        'duplicates': [],
        'metadata': None,
        'badges': [],
        'svg': '<svg/>',
        'xml': '<!-- </script> -->',
      }
    ]
    html = generate_gallery.render_gallery_html(
      entries,
      generated_at='2026-12-22 20:00 UTC',
      generated_at_iso='2026-12-22T20:00:00Z',
      commit_info=generate_gallery.GitCommitInfo(
        short_sha='84eb64535d20',
        full_sha='84eb64535d2028772162f3de70a21d7d5c628728',
        local_commits=3,
      ),
    )
    self.assertEqual(html.count('</script>'), 2)
    self.assertIn('"localCommits":3', html)
    self.assertIn(
      'https://crrev.com/84eb64535d2028772162f3de70a21d7d5c628728', html
    )


if __name__ == '__main__':
  unittest.main()
