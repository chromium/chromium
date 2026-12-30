#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for view_searchbox_config_icons.py."""

import base64
import contextlib
import io
import json
import os
import pathlib
import re
import tempfile
import unittest
import unittest.mock
import urllib.parse
import urllib.request

import view_searchbox_config_icons as viewer


SAMPLE_PROTO = """
syntax = 'proto3';
package omnibox;

enum IconResourceIds {
  reserved 80;

  //////////////////////////////////////////////////////////////////
  // Section divider
  //////////////////////////////////////////////////////////////////

  // Place icon
  PLACE = 0;

  // Search icon
  SEARCH = 13;

  // Banana emoji icon
  // LINT: LEGACY_NAMES
  BANANA = 100;

  // Icon: Google Symbols 2:pro_model
  // For AIM.
  PTM_TOOL = 109;
}

enum IconPositions {
  UNKNOWN = 0;
  LEFT = 1;
}
"""

SAMPLE_ICONSET = """
import '//resources/cr_elements/cr_icon/cr_iconset.js';
import {getTrustedHTML} from '//resources/js/static_types.js';

// Registering icons with `<cr-iconset name="wrong_comment_name">`
const div = document.createElement('div');
if (document.documentElement.hasAttribute('webui-rounded-icons')) {
  div.innerHTML = getTrustedHTML`
<cr-iconset name="searchbox_config">
  <svg>
    <defs>
      <!-- IconResourceIds::SEARCH (proto ID: 13) -->
      <g id="13" viewBox="0 0 16 16">
        <path d="M1 1h14v14H1z"/>
      </g>
      <!-- IconResourceIds::BANANA (proto ID: 100) -->
      <g id="100" viewBox="0 0 24 24">
        <path d="M2 2h20v20H2z" fill="url(#p)"/>
        <defs>
          <pattern id="p" patternContentUnits="objectBoundingBox"/>
        </defs>
      </g>
    </defs>
  </svg>
</cr-iconset>`;
} else {
  div.innerHTML = getTrustedHTML`
<cr-iconset name="searchbox_config">
  <svg>
    <defs>
      <!-- IconResourceIds::SEARCH (proto ID: 13) -->
      <g id="13" viewBox="0 0 16 16">
        <path d="M0 0h16v16H0z"/>
      </g>
      <!-- IconResourceIds::BANANA (proto ID: 100) -->
      <g id="100" viewBox="0 0 24 24">
        <path d="M0 0h24v24H0z"/>
      </g>
    </defs>
  </svg>
</cr-iconset>`;
}

const ptmToolDiv = document.createElement('div');
ptmToolDiv.innerHTML = getTrustedHTML`
<svg>
  <!-- IconResourceIds::PTM_TOOL (proto ID: 109) -->
  <!-- Full-color SVGs can't be tinted, so CSS picks one per theme. -->
  <g id="109" viewBox="0 0 140 140">
    <style>
      .ptm-tool-light {
        display: var(--cr-composebox-ptm-tool-light-display, inline);
      }
      .ptm-tool-dark {
        display: var(--cr-composebox-ptm-tool-dark-display, none);
      }
    </style>
    <image class="ptm-tool-light" width="140" height="140"
        href="//resources/cr_components/searchbox/icons/ptm_tool_light.svg">
    </image>
    <image class="ptm-tool-dark" width="140" height="140"
        href="//resources/cr_components/searchbox/icons/ptm_tool_dark.svg">
    </image>
  </g>
</svg>`;
div.querySelector('cr-iconset > svg > defs')!.appendChild(
    ptmToolDiv.querySelector('g')!);
"""


def _write_temp_file(directory, filename, content):
    path = os.path.join(directory, filename)
    with open(path, 'w', encoding='utf-8', newline='') as f:
        f.write(content)
    return path


def _extract_html_payload(html_out):
    match = re.search(r'const data = (\[.*?\]);', html_out, re.DOTALL)
    assert match is not None
    return json.loads(match.group(1))


class ViewSearchboxConfigIconsTest(unittest.TestCase):
    def test_parse_proto_enums(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            proto_path = _write_temp_file(temp_dir, 'icons.proto', SAMPLE_PROTO)
            proto_map = viewer.parse_proto_enums(proto_path)

            self.assertIn(0, proto_map)
            self.assertEqual(proto_map[0]['name'], 'PLACE')
            self.assertEqual(proto_map[0]['comment'], 'Place icon')

            self.assertIn(13, proto_map)
            self.assertEqual(proto_map[13]['name'], 'SEARCH')
            self.assertEqual(proto_map[13]['comment'], 'Search icon')

            # LINT directives must be excluded from parsed comments.
            self.assertIn(100, proto_map)
            self.assertEqual(proto_map[100]['name'], 'BANANA')
            self.assertEqual(proto_map[100]['comment'], 'Banana emoji icon')

            self.assertIn(109, proto_map)
            self.assertEqual(proto_map[109]['name'], 'PTM_TOOL')
            self.assertEqual(
                proto_map[109]['comment'],
                'Icon: Google Symbols 2:pro_model For AIM.',
            )
            self.assertNotIn(1, proto_map)

            # Fallback when a custom proto does not declare IconResourceIds.
            custom_proto = _write_temp_file(
                temp_dir,
                'custom.proto',
                'enum CustomIcons {\n  // Custom icon\n  FOO = 7;\n}\n',
            )
            custom_map = viewer.parse_proto_enums(custom_proto)
            self.assertEqual(
                custom_map, {7: {'name': 'FOO', 'comment': 'Custom icon'}}
            )
            self.assertEqual(viewer.parse_proto_enums('/nonexistent.proto'), {})

    def test_parse_iconset_file(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            iconset_path = _write_temp_file(
                temp_dir, 'icons.html.ts', SAMPLE_ICONSET
            )
            name, icons = viewer.parse_iconset_file(iconset_path)

            # Commented <cr-iconset name="wrong_comment_name"> must be ignored.
            self.assertEqual(name, 'searchbox_config')
            self.assertEqual(len(icons), 3)
            self.assertIn('13', icons)
            self.assertIn('100', icons)
            self.assertIn('109', icons)

            self.assertEqual(icons['13']['int_id'], 13)
            self.assertIn('rounded', icons['13']['variants'])
            self.assertIn('default', icons['13']['variants'])
            self.assertEqual(
                icons['13']['variants']['rounded']['viewBox'], '0 0 16 16'
            )
            # Case-sensitive SVG attributes must remain untouched.
            self.assertIn(
                'patternContentUnits="objectBoundingBox"',
                icons['100']['variants']['rounded']['svg'],
            )

            # Icons appended outside the rounded/default if/else apply to both.
            self.assertEqual(icons['109']['int_id'], 109)
            self.assertIn('rounded', icons['109']['variants'])
            self.assertIn('default', icons['109']['variants'])
            self.assertEqual(
                icons['109']['variants']['rounded']['viewBox'], '0 0 140 140'
            )
            self.assertIn('IconResourceIds::PTM_TOOL', icons['109']['comment'])

    def test_parse_iconset_nested_g_size_and_rounded_icons_attr(self):
        sample = """
if (document.documentElement.hasAttribute('rounded-icons')) {
  div.innerHTML = getTrustedHTML`
<cr-iconset name="custom_set" size="20">
  <!-- Non-adjacent section comment -->
  <svg>
    <defs>
      <g id="1">
        <g transform="translate(2, 2)">
          <path d="M1 1h10v10H1z"/>
        </g>
      </g>
      <!-- Comment for icon 2 -->
      <g id="2" viewBox='0 0 24 24" onload="alert(1)'><path d="M0 0"/></g>
      <g id="3"/>
    </defs>
  </svg>
</cr-iconset>`;
} else {
  div.innerHTML = getTrustedHTML`
<cr-iconset name="custom_set" size="20">
  <svg>
    <defs>
      <g id="1"><path d="M0 0"/></g>
      <g id="2"><path d="M2 2"/></g>
      <g id="3"/>
    </defs>
  </svg>
</cr-iconset>`;
}
"""
        with tempfile.TemporaryDirectory() as temp_dir:
            iconset_path = _write_temp_file(temp_dir, 'icons.html.ts', sample)
            name, icons = viewer.parse_iconset_file(iconset_path)

            self.assertEqual(name, 'custom_set')
            self.assertEqual(set(icons.keys()), {'1', '2', '3'})
            self.assertEqual(icons['1']['comment'], '')
            self.assertEqual(icons['2']['comment'], 'Comment for icon 2')
            self.assertEqual(
                icons['1']['variants']['rounded']['viewBox'], '0 0 20 20'
            )
            # Malformed viewBox falls back to the iconset's default viewBox.
            self.assertEqual(
                icons['2']['variants']['rounded']['viewBox'], '0 0 20 20'
            )
            self.assertIn(
                '<g transform="translate(2, 2)">',
                icons['1']['variants']['rounded']['svg'],
            )
            self.assertIn('</g>', icons['1']['variants']['rounded']['svg'])
            self.assertEqual(icons['3']['variants']['rounded']['svg'], '')
            self.assertIn('default', icons['1']['variants'])

    def test_parse_multi_iconset_literals_and_cr_reset(self):
        sample = (
            "if (document.documentElement.hasAttribute('rounded-icons')) {\n"
            '  div.innerHTML = getTrustedHTML`\n'
            '<cr-iconset name="set_a" size="20">\r'
            '<svg><defs><g id="1"><path d="M1 1"/></g></defs></svg>'
            '</cr-iconset>\n'
            '<cr-iconset name="set_b">'
            '<svg><defs><g id="2"><path d="M2 2"/></g></defs></svg>'
            '</cr-iconset>`;\n'
            '} else {\n'
            '  div.innerHTML = getTrustedHTML`\n'
            '<cr-iconset name="set_a" size="20">'
            '<svg><defs><g id="3"><path d="M3 3"/></g></defs></svg>'
            '</cr-iconset>`;\n'
            '}\n'
        )
        with tempfile.TemporaryDirectory() as temp_dir:
            iconset_path = _write_temp_file(temp_dir, 'multi.html.ts', sample)
            name, icons = viewer.parse_iconset_file(iconset_path)

            self.assertEqual(name, 'set_a')
            # Both iconsets in the rounded literal belong to 'rounded'.
            self.assertEqual(list(icons['1']['variants']), ['rounded'])
            self.assertEqual(list(icons['2']['variants']), ['rounded'])
            # Second <cr-iconset> omits size, so default viewBox resets to 24.
            self.assertEqual(
                icons['1']['variants']['rounded']['viewBox'], '0 0 20 20'
            )
            self.assertEqual(
                icons['2']['variants']['rounded']['viewBox'], '0 0 24 24'
            )
            self.assertEqual(
                icons['1']['variants']['rounded']['svg'], '<path d="M1 1"/>'
            )
            # Else literal belongs to 'default'.
            self.assertEqual(list(icons['3']['variants']), ['default'])

    def test_non_numeric_ids_and_sort_order(self):
        sample = (
            '<cr-iconset name="mixed"><svg><defs>'
            '<g id="100"><path d="M0 0"/></g>'
            '<g id="beta"><path d="M1 1"/></g>'
            '<g id="2"><path d="M2 2"/></g>'
            '<g id="alpha"><path d="M3 3"/></g>'
            '</defs></svg></cr-iconset>'
        )
        with tempfile.TemporaryDirectory() as temp_dir:
            iconset_path = _write_temp_file(temp_dir, 'mixed.html', sample)
            _, icons = viewer.parse_iconset_file(iconset_path)
            icons_data = viewer._build_icons_data(icons, {}, camel_case=False)

            self.assertEqual(
                [d['id'] for d in icons_data], ['2', '100', 'alpha', 'beta']
            )
            self.assertEqual(icons_data[0]['int_id'], 2)
            self.assertEqual(icons_data[1]['int_id'], 100)
            self.assertIsNone(icons_data[2]['int_id'])
            self.assertEqual(icons_data[2]['name'], 'alpha')
            self.assertIsNone(icons_data[3]['int_id'])
            self.assertEqual(icons_data[3]['name'], 'beta')

    def test_filename_fallback_and_missing_file(self):
        with self.assertRaises(FileNotFoundError):
            viewer.parse_iconset_file('/nonexistent/path/icons.html.ts')

        plain_svg = '<svg><g id="1"><path d="M0 0"/></g></svg>'
        with tempfile.TemporaryDirectory() as temp_dir:
            iconset_path = _write_temp_file(
                temp_dir, 'my_icons.html', plain_svg
            )
            name, icons = viewer.parse_iconset_file(iconset_path)
            self.assertEqual(name, 'my_icons')
            self.assertEqual(list(icons['1']['variants']), ['default'])

    def test_main_json_output(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            iconset_path = _write_temp_file(
                temp_dir, 'icons.html.ts', SAMPLE_ICONSET
            )
            proto_path = _write_temp_file(temp_dir, 'icons.proto', SAMPLE_PROTO)
            stdout = io.StringIO()
            with contextlib.redirect_stdout(stdout):
                rc = viewer.main(
                    [
                        '--file',
                        iconset_path,
                        '--proto',
                        proto_path,
                        '--json',
                    ]
                )

            self.assertEqual(rc, 0)
            parsed = json.loads(stdout.getvalue())
            self.assertEqual(parsed['iconset'], 'searchbox_config')
            self.assertEqual(
                [ic['id'] for ic in parsed['icons']], ['13', '100', '109']
            )
            self.assertEqual(
                [ic['name'] for ic in parsed['icons']],
                ['SEARCH', 'BANANA', 'PTM_TOOL'],
            )
            self.assertEqual(parsed['icons'][0]['int_id'], 13)
            self.assertNotIn('intId', parsed['icons'][0])
            self.assertEqual(
                parsed['icons'][2]['comment'],
                'Icon: Google Symbols 2:pro_model For AIM.',
            )
            self.assertIn(
                '//resources/cr_components/searchbox/icons/ptm_tool_light.svg',
                parsed['icons'][2]['variants']['rounded']['svg'],
            )

    def test_generate_html(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            iconset_path = _write_temp_file(
                temp_dir, 'icons.html.ts', SAMPLE_ICONSET
            )
            name, icons = viewer.parse_iconset_file(iconset_path)
            proto_map = {
                13: {'name': 'SEARCH', 'comment': 'Search icon'},
                100: {'name': 'BANANA', 'comment': 'Banana emoji icon'},
                109: {'name': 'PTM_TOOL', 'comment': 'PTM tool icon'},
            }
            html_out = viewer.generate_html(name, icons, proto_map, src_root='')

            self.assertIn('searchbox_config Icons Viewer', html_out)
            self.assertIn('id="icons-grid"', html_out)
            self.assertIn("id='variant-select'", html_out)
            self.assertIn("let currentVariant = 'rounded';", html_out)
            self.assertIn('--cr-composebox-ptm-tool-light-display', html_out)
            self.assertIn('--cr-composebox-ptm-tool-dark-display', html_out)

            payload = _extract_html_payload(html_out)
            self.assertEqual([d['id'] for d in payload], ['13', '100', '109'])
            self.assertEqual(
                [d['name'] for d in payload], ['SEARCH', 'BANANA', 'PTM_TOOL']
            )
            # Proto comments take precedence over HTML comments.
            self.assertEqual(payload[2]['comment'], 'PTM tool icon')

    def test_single_variant_and_disjoint_variants_html(self):
        single_icons = {
            '1': {
                'id': '1',
                'int_id': 1,
                'comment': '',
                'variants': {'default': {'viewBox': '0 0 24 24', 'svg': ''}},
            }
        }
        single_html = viewer.generate_html('my_icons', single_icons, {})
        self.assertNotIn("<select id='variant-select'", single_html)
        self.assertIn("let currentVariant = 'default';", single_html)

        disjoint_icons = {
            '1': {
                'id': '1',
                'int_id': 1,
                'comment': '',
                'variants': {'rounded': {'viewBox': '0 0 24 24', 'svg': ''}},
            },
            '2': {
                'id': '2',
                'int_id': 2,
                'comment': '',
                'variants': {'default': {'viewBox': '0 0 24 24', 'svg': ''}},
            },
        }
        disjoint_html = viewer.generate_html('disjoint', disjoint_icons, {})
        self.assertIn("id='variant-select'", disjoint_html)
        self.assertIn("let currentVariant = 'rounded';", disjoint_html)

    def test_generate_html_escapes_iconset_name_and_payload_for_js(self):
        tricky_name = 'a&b\'c"d`e\\${x}{{JSON_PAYLOAD}}<!--</script>'
        icons = {
            '1': {
                'id': '1',
                'int_id': 1,
                'comment': 'comment with </script> and <!--',
                'variants': {
                    'default': {
                        'viewBox': '0 0 24 24',
                        'svg': '<path d="M0 0"/><!--</script>-->',
                    }
                },
            }
        }
        html_out = viewer.generate_html(tricky_name, icons, {}, src_root='')

        self.assertIn(
            '<title>a&amp;b&#x27;c&quot;d`e\\${x}{{JSON_PAYLOAD}}'
            '&lt;!--&lt;/script&gt; Icons Viewer</title>',
            html_out,
        )
        self.assertIn('in iconset "${iconsetName}"', html_out)
        self.assertNotIn('{{ICONSET_NAME}}', html_out)
        self.assertNotIn('{{ICONSET_NAME_JSON}}', html_out)

        js_match = re.search(r'const iconsetName = (".*?");', html_out)
        self.assertIsNotNone(js_match)
        self.assertNotIn('</script>', js_match.group(1))
        self.assertNotIn('<!--', js_match.group(1))
        self.assertEqual(json.loads(js_match.group(1)), tricky_name)

        data_match = re.search(r'const data = (\[.*?\]);', html_out, re.DOTALL)
        self.assertIsNotNone(data_match)
        self.assertNotIn('</script>', data_match.group(1))
        self.assertNotIn('<!--', data_match.group(1))
        payload = json.loads(data_match.group(1))
        self.assertEqual(payload[0]['comment'], icons['1']['comment'])

    def test_main_generates_encoded_file_uri(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            iconset_path = _write_temp_file(
                temp_dir, 'icons.html.ts', SAMPLE_ICONSET
            )
            output_path = os.path.join(temp_dir, 'my icons #1 %20.html')
            stdout = io.StringIO()
            stderr = io.StringIO()
            with (
                contextlib.redirect_stdout(stdout),
                contextlib.redirect_stderr(stderr),
            ):
                rc = viewer.main(
                    [
                        '--file',
                        iconset_path,
                        '--proto',
                        '',
                        '--output',
                        output_path,
                    ]
                )

            self.assertEqual(rc, 0)
            self.assertTrue(os.path.isfile(output_path))
            with open(output_path, encoding='utf-8') as f:
                self.assertIn('searchbox_config Icons Viewer', f.read())
            expected_uri = pathlib.Path(os.path.abspath(output_path)).as_uri()
            self.assertIn(expected_uri, stdout.getvalue())
            self.assertIn('my%20icons%20%231%20%2520.html', stdout.getvalue())

    def test_main_sanitizes_temp_filename_prefix(self):
        self.assertEqual(viewer._sanitize_temp_prefix('///'), 'iconset')
        iconset_html = (
            '<cr-iconset name="../evil/set"><svg><defs>'
            '<g id="1"><path d="M0 0"/></g></defs></svg></cr-iconset>'
        )
        with tempfile.TemporaryDirectory() as temp_dir:
            iconset_path = _write_temp_file(
                temp_dir, 'custom.html', iconset_html
            )
            stdout = io.StringIO()
            with contextlib.redirect_stdout(stdout):
                rc = viewer.main(['--file', iconset_path, '--proto', ''])

            self.assertEqual(rc, 0)
            match = re.search(r'file://\S+', stdout.getvalue())
            self.assertIsNotNone(match)
            created_path = urllib.request.url2pathname(
                urllib.parse.urlparse(match.group(0)).path
            )
            try:
                self.assertTrue(os.path.isfile(created_path))
                self.assertTrue(
                    os.path.basename(created_path).startswith('evil_set_icons_')
                )
                self.assertEqual(
                    os.path.realpath(os.path.dirname(created_path)),
                    os.path.realpath(tempfile.gettempdir()),
                )
            finally:
                if os.path.exists(created_path):
                    os.remove(created_path)

    def test_html_error_paths_and_open_flag(self):
        with self.assertRaises(FileNotFoundError):
            viewer.generate_html(
                'set', {}, template_path='/nonexistent/template.html'
            )

        with tempfile.TemporaryDirectory() as temp_dir:
            iconset_path = _write_temp_file(
                temp_dir,
                'icons.html',
                '<svg><g id="1"><path d="M0 0"/></g></svg>',
            )
            output_path = os.path.join(temp_dir, 'out.html')
            stdout = io.StringIO()
            with (
                unittest.mock.patch('webbrowser.open') as open_mock,
                contextlib.redirect_stdout(stdout),
            ):
                rc = viewer.main(
                    [
                        '--file',
                        iconset_path,
                        '--proto',
                        '',
                        '--output',
                        output_path,
                        '--open',
                    ]
                )

            self.assertEqual(rc, 0)
            expected_uri = pathlib.Path(os.path.abspath(output_path)).as_uri()
            open_mock.assert_called_once_with(expected_uri)

    def test_generate_html_inlines_appended_resource_images(self):
        light_svg = (
            '<svg xmlns="http://www.w3.org/2000/svg"><circle r="10"/></svg>'
        )
        dark_svg = (
            '<svg xmlns="http://www.w3.org/2000/svg"><rect width="10"/></svg>'
        )

        with tempfile.TemporaryDirectory() as src_root:
            realbox_dir = os.path.join(
                src_root, 'chrome', 'app', 'theme', 'google_chrome', 'realbox'
            )
            os.makedirs(realbox_dir)
            _write_temp_file(realbox_dir, 'ptm_tool_light.svg', light_svg)
            _write_temp_file(realbox_dir, 'ptm_tool_dark.svg', dark_svg)

            iconset_path = _write_temp_file(
                src_root, 'searchbox_config_icons.html.ts', SAMPLE_ICONSET
            )

            name, icons = viewer.parse_iconset_file(iconset_path)
            original_svg = icons['109']['variants']['rounded']['svg']
            html_out = viewer.generate_html(name, icons, {}, src_root=src_root)

            # Input icons dictionary should not be mutated in place.
            self.assertEqual(
                icons['109']['variants']['rounded']['svg'], original_svg
            )

            payload = _extract_html_payload(html_out)
            ptm_entry = next(item for item in payload if item['id'] == '109')
            self.assertEqual(ptm_entry['name'], 'PTM_TOOL')

            expected_light = 'data:image/svg+xml;base64,' + base64.b64encode(
                light_svg.encode('utf-8')
            ).decode('ascii')
            expected_dark = 'data:image/svg+xml;base64,' + base64.b64encode(
                dark_svg.encode('utf-8')
            ).decode('ascii')
            for variant_name in ('rounded', 'default'):
                svg = ptm_entry['variants'][variant_name]['svg']
                self.assertNotIn('//resources/', svg)
                self.assertIn(expected_light, svg)
                self.assertIn(expected_dark, svg)

    def test_inline_resource_hrefs_handles_webui_and_missing_assets(self):
        standard_svg = (
            '<svg xmlns="http://www.w3.org/2000/svg"><path d="M0 0"/></svg>'
        )
        logo_svg = (
            '<svg xmlns="http://www.w3.org/2000/svg"><circle r="5"/></svg>'
        )
        with tempfile.TemporaryDirectory() as src_root:
            webui_dir = os.path.join(
                src_root, 'ui', 'webui', 'resources', 'images'
            )
            os.makedirs(webui_dir)
            _write_temp_file(webui_dir, 'sample.svg', standard_svg)

            realbox_dir = os.path.join(
                src_root, 'chrome', 'app', 'theme', 'google_chrome', 'realbox'
            )
            os.makedirs(realbox_dir)
            _write_temp_file(realbox_dir, 'logo.svg', logo_svg)

            svg_in = (
                '<image href="//resources/images/sample.svg"/>'
                "<image xlink:href='chrome://resources/"
                "cr_components/searchbox/icons/logo.svg?v=1#icon'/>"
                '<image href="//resources/images/missing.svg"/>'
                '<image href="//resources/../../etc/passwd"/>'
            )
            stderr = io.StringIO()
            warned_urls = set()
            with contextlib.redirect_stderr(stderr):
                svg_out = viewer.inline_resource_hrefs(
                    svg_in, src_root, warned_urls=warned_urls
                )
                # Second call with same warned_urls deduplicates stderr output.
                viewer.inline_resource_hrefs(
                    '<image href="//resources/images/missing.svg"/>',
                    src_root,
                    warned_urls=warned_urls,
                )

            expected_std = 'data:image/svg+xml;base64,' + base64.b64encode(
                standard_svg.encode('utf-8')
            ).decode('ascii')
            expected_logo = 'data:image/svg+xml;base64,' + base64.b64encode(
                logo_svg.encode('utf-8')
            ).decode('ascii')
            self.assertIn(f'href="{expected_std}"', svg_out)
            self.assertIn(f"xlink:href='{expected_logo}'", svg_out)
            self.assertIn('href="//resources/images/missing.svg"', svg_out)
            self.assertIn('href="//resources/../../etc/passwd"', svg_out)
            self.assertEqual(
                stderr.getvalue().count('//resources/images/missing.svg'), 1
            )
            self.assertIn('//resources/../../etc/passwd', stderr.getvalue())

    def test_resolve_resource_path_rejects_escapes(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            src_root = os.path.join(temp_dir, 'src')
            ui_dir = os.path.join(src_root, 'ui')
            images_dir = os.path.join(ui_dir, 'webui', 'resources', 'images')
            os.makedirs(images_dir)
            # Real files outside the replacement directories, so that only the
            # checks in resolve_resource_path() keep them from resolving.
            _write_temp_file(ui_dir, 'secret.svg', '<svg/>')
            outside = _write_temp_file(temp_dir, 'outside.svg', '<svg/>')

            for url in (
                '//resources/../../secret.svg',
                '//resources/images/../../../secret.svg',
            ):
                with self.subTest(url=url):
                    self.assertIsNone(
                        viewer.resolve_resource_path(url, src_root)
                    )

            try:
                os.symlink(outside, os.path.join(images_dir, 'link.svg'))
            except (OSError, NotImplementedError) as e:
                self.skipTest(f'Cannot create symlinks: {e}')
            self.assertIsNone(
                viewer.resolve_resource_path(
                    '//resources/images/link.svg', src_root
                )
            )

    def test_generate_html_warns_once_per_unresolved_resource(self):
        with tempfile.TemporaryDirectory() as src_root:
            iconset_path = _write_temp_file(
                src_root, 'searchbox_config_icons.html.ts', SAMPLE_ICONSET
            )
            name, icons = viewer.parse_iconset_file(iconset_path)
            stderr = io.StringIO()
            with contextlib.redirect_stderr(stderr):
                html_out = viewer.generate_html(
                    name, icons, {}, src_root=src_root
                )

        payload = _extract_html_payload(html_out)
        ptm_entry = next(item for item in payload if item['id'] == '109')
        # The icon is rendered into both variants, but each unresolved URL is
        # reported once and stays in the output as-is.
        for file_name in ('ptm_tool_light.svg', 'ptm_tool_dark.svg'):
            url = f'//resources/cr_components/searchbox/icons/{file_name}'
            self.assertEqual(stderr.getvalue().count(url), 1)
            for variant_name in ('rounded', 'default'):
                self.assertIn(url, ptm_entry['variants'][variant_name]['svg'])

    def test_resolve_resource_path_falls_back_to_webui_resources(self):
        with tempfile.TemporaryDirectory() as src_root:
            icons_subpath = ('cr_components', 'searchbox', 'icons')
            realbox_dir = os.path.join(
                src_root, 'chrome', 'app', 'theme', 'google_chrome', 'realbox'
            )
            webui_icons_dir = os.path.join(
                src_root, 'ui', 'webui', 'resources', *icons_subpath
            )
            os.makedirs(realbox_dir)
            os.makedirs(webui_icons_dir)
            branded = _write_temp_file(realbox_dir, 'branded.svg', '<svg/>')
            public = _write_temp_file(webui_icons_dir, 'public.svg', '<svg/>')
            # Present in both directories; the Chrome-branded copy wins.
            both = _write_temp_file(realbox_dir, 'both.svg', '<svg/>')
            _write_temp_file(webui_icons_dir, 'both.svg', '<svg/>')

            url_dir = '//resources/' + '/'.join(icons_subpath)
            for file_name, expected in (
                ('branded.svg', branded),
                ('public.svg', public),
                ('both.svg', both),
                ('missing.svg', None),
            ):
                resolved = viewer.resolve_resource_path(
                    f'{url_dir}/{file_name}', src_root
                )
                self.assertEqual(
                    resolved, expected and os.path.realpath(expected)
                )


if __name__ == '__main__':
    unittest.main()
