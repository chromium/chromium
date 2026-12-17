#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import json
import os
import shutil
import tempfile
import unittest

import generate_import_map

_HERE_DIR = os.path.dirname(__file__)
_DEFAULT_IMPORTS = {
  'chrome/browser/resources/foo/': '/',
  'chrome/test/data/webui/': '//webui-test/',
}


class GenerateImportMapTest(unittest.TestCase):
  def setUp(self):
    self._temp_dir = tempfile.mkdtemp(dir=_HERE_DIR)

  def tearDown(self):
    shutil.rmtree(self._temp_dir)

  def testGenerateImportMap(self):
    in_dir = os.path.join(self._temp_dir, 'in')
    out_dir = os.path.join(self._temp_dir, 'out')
    os.makedirs(os.path.join(in_dir, 'sub'))

    with open(os.path.join(in_dir, 'index.html'), 'w', encoding='utf-8') as f:
      f.write('<!DOCTYPE html><html><head><title>Test</title></head></html>')
    with open(
      os.path.join(in_dir, 'sub', 'dialog.html'), 'w', encoding='utf-8'
    ) as f:
      f.write('<!DOCTYPE html><html><head><title>Dialog</title></head></html>')

    shared_manifest = os.path.join(self._temp_dir, 'shared_mojo.json')
    with open(shared_manifest, 'w', encoding='utf-8') as f:
      json.dump(
        {
          'entries': [
            {
              'base_dir': 'gen/ui/webui/resources/tsc/mojo',
              'dts_dir': 'gen/ui/webui/resources/tsc/mojo',
              'serve_path_prefix': '//resources/mojo',
              'files': ['url/mojom/url.mojom-webui.js'],
            },
            {
              'base_dir': 'gen/ui/webui/resources/tsc/js',
              'dts_dir': 'gen/ui/webui/resources/tsc/js',
              'import_path_prefix': 'ui/webui/resources/js',
              'serve_path_prefix': '//resources/js',
              'files': ['assert.js'],
            },
          ]
        },
        f,
      )

    page_manifest = os.path.join(self._temp_dir, 'page_mojo.json')
    with open(page_manifest, 'w', encoding='utf-8') as f:
      json.dump(
        {
          'entries': [
            {
              'base_dir': (
                'gen/chrome/browser/ui/webui/foo/mojo_bindings_webui_tsc'
              ),
              'import_path_prefix': 'chrome/browser/ui/webui/foo',
              'files': ['foo.mojom-webui.js'],
            }
          ]
        },
        f,
      )

    metadata_file = os.path.join(self._temp_dir, 'import_map_metadata.json')
    with open(metadata_file, 'w', encoding='utf-8') as f:
      json.dump(
        [
          'ui/webui/resources/js/|//resources/js/',
          # Duplicate entries collected from transitive GN metadata should
          # deduplicate cleanly.
          'ui/webui/resources/js/|//resources/js/',
          'third_party/lit/v3_0/lit.rollup.js|'
          '//resources/lit/v3_0/lit.rollup.js',
          'third_party/d3/d3.min.js|//resources/d3/d3.min.js',
        ],
        f,
      )

    out_manifest = os.path.join(self._temp_dir, 'out_manifest.json')
    generate_import_map.main(
      [
        '--in_folder',
        in_dir,
        '--out_folder',
        out_dir,
        '--self_repo_dir',
        'chrome/browser/resources/foo',
        '--in_files',
        'index.html',
        'sub/dialog.html',
        '--out_manifest',
        out_manifest,
        '--metadata_file',
        metadata_file,
        '--manifest_files',
        shared_manifest,
        page_manifest,
        # Passing the same manifest twice should deduplicate cleanly.
        page_manifest,
      ]
    )

    expected_map = json.dumps(
      {
        'imports': {
          **_DEFAULT_IMPORTS,
          'ui/webui/resources/js/': '//resources/js/',
          'third_party/lit/v3_0/lit.rollup.js': (
            '//resources/lit/v3_0/lit.rollup.js'
          ),
          'third_party/d3/d3.min.js': '//resources/d3/d3.min.js',
          'url/mojom/url.mojom-webui.js': (
            '//resources/mojo/url/mojom/url.mojom-webui.js'
          ),
          'ui/webui/resources/js/assert.js': '//resources/js/assert.js',
          'chrome/browser/ui/webui/foo/foo.mojom-webui.js': (
            '/chrome/browser/ui/webui/foo/foo.mojom-webui.js'
          ),
        }
      }
    )

    expected_script_tag = f'<script type="importmap">{expected_map}</script>'
    with open(os.path.join(out_dir, 'index.html'), 'r', encoding='utf-8') as f:
      out_html = f.read()
    self.assertEqual(
      '<!DOCTYPE html><html><head><title>Test</title>'
      f'{expected_script_tag}\n</head></html>',
      out_html,
    )

    with open(
      os.path.join(out_dir, 'sub', 'dialog.html'), 'r', encoding='utf-8'
    ) as f:
      dialog_html = f.read()
    self.assertEqual(
      '<!DOCTYPE html><html><head><title>Dialog</title>'
      f'{expected_script_tag}\n</head></html>',
      dialog_html,
    )

    with open(
      os.path.join(out_dir, 'test_loader.html'), 'r', encoding='utf-8'
    ) as f:
      test_loader_html = f.read()
    self.assertEqual(
      '<!DOCTYPE html>\n'
      '<html>\n'
      '<head>\n'
      f'  {expected_script_tag}\n'
      '</head>\n'
      '<body>\n'
      '  <script src="//webui-test/mocha.js"></script>\n'
      '  <script type="module" src="test_loader.js"></script>\n'
      '</body>\n'
      '</html>',
      test_loader_html,
    )

    with open(out_manifest, 'r', encoding='utf-8') as f:
      manifest_data = json.load(f)
    self.assertEqual(
      {
        'base_dir': out_dir.replace('\\', '/'),
        'files': ['index.html', 'sub/dialog.html', 'test_loader.html'],
      },
      manifest_data,
    )

  def testServePathPrefixRootAndValidation(self):
    in_dir = os.path.join(self._temp_dir, 'in')
    out_dir = os.path.join(self._temp_dir, 'out')
    os.makedirs(in_dir)

    with open(os.path.join(in_dir, 'index.html'), 'w', encoding='utf-8') as f:
      f.write('<!DOCTYPE html><html><head></head></html>')

    root_manifest = os.path.join(self._temp_dir, 'root_serve.json')
    with open(root_manifest, 'w', encoding='utf-8') as f:
      json.dump(
        {
          'entries': [
            {
              'base_dir': 'gen/foo',
              'import_path_prefix': 'chrome/browser/foo',
              'serve_path_prefix': '/',
              'files': ['bar.js'],
            }
          ]
        },
        f,
      )

    generate_import_map.main(
      [
        '--in_folder',
        in_dir,
        '--out_folder',
        out_dir,
        '--self_repo_dir',
        'chrome/browser/resources/foo',
        '--in_files',
        'index.html',
        '--manifest_files',
        root_manifest,
      ]
    )

    expected_map = json.dumps(
      {
        'imports': {
          **_DEFAULT_IMPORTS,
          'chrome/browser/foo/bar.js': '/bar.js',
        }
      }
    )
    with open(os.path.join(out_dir, 'index.html'), 'r', encoding='utf-8') as f:
      out_html = f.read()
    self.assertEqual(
      f'<!DOCTYPE html><html><head><script type="importmap">{expected_map}'
      '</script>\n</head></html>',
      out_html,
    )

    invalid_manifest = os.path.join(self._temp_dir, 'invalid_serve.json')
    with open(invalid_manifest, 'w', encoding='utf-8') as f:
      json.dump(
        {
          'entries': [
            {
              'base_dir': 'gen/foo',
              'serve_path_prefix': 'resources/mojo',
              'files': ['bar.js'],
            }
          ]
        },
        f,
      )

    with self.assertRaisesRegex(AssertionError, 'Invalid serve_path_prefix'):
      generate_import_map.main(
        [
          '--in_folder',
          in_dir,
          '--out_folder',
          out_dir,
          '--self_repo_dir',
          'chrome/browser/resources/foo',
          '--in_files',
          'index.html',
          '--manifest_files',
          invalid_manifest,
        ]
      )

  def testMissingHeadTagFails(self):
    in_dir = os.path.join(self._temp_dir, 'in')
    out_dir = os.path.join(self._temp_dir, 'out')
    os.makedirs(in_dir)

    html_path = os.path.join(in_dir, 'index.html')
    with open(html_path, 'w', encoding='utf-8') as f:
      f.write(
        '<!DOCTYPE html><html><!-- <head></head> --><body>No head</body></html>'
      )

    with self.assertRaises(AssertionError):
      generate_import_map.main(
        [
          '--in_folder',
          in_dir,
          '--out_folder',
          out_dir,
          '--self_repo_dir',
          'chrome/browser/resources/foo',
          '--in_files',
          'index.html',
        ]
      )

  def testConflictingImportMapEntriesFails(self):
    in_dir = os.path.join(self._temp_dir, 'in')
    out_dir = os.path.join(self._temp_dir, 'out')
    os.makedirs(in_dir)

    html_path = os.path.join(in_dir, 'index.html')
    with open(html_path, 'w', encoding='utf-8') as f:
      f.write('<!DOCTYPE html><html><head></head></html>')

    shared_manifest = os.path.join(self._temp_dir, 'shared_mojo.json')
    with open(shared_manifest, 'w', encoding='utf-8') as f:
      json.dump(
        {
          'entries': [
            {
              'base_dir': 'gen/ui/webui/resources/tsc/mojo',
              'serve_path_prefix': '//resources/mojo',
              'files': ['url/mojom/url.mojom-webui.js'],
            }
          ]
        },
        f,
      )

    conflicting_manifest = os.path.join(self._temp_dir, 'conflicting.json')
    with open(conflicting_manifest, 'w', encoding='utf-8') as f:
      json.dump(
        {
          'entries': [
            {
              'base_dir': 'gen/url/mojom/tsc',
              'import_path_prefix': 'url/mojom',
              'files': ['url.mojom-webui.js'],
            }
          ]
        },
        f,
      )

    with self.assertRaisesRegex(AssertionError, 'Conflicting import map'):
      generate_import_map.main(
        [
          '--in_folder',
          in_dir,
          '--out_folder',
          out_dir,
          '--self_repo_dir',
          'chrome/browser/resources/foo',
          '--in_files',
          'index.html',
          '--manifest_files',
          shared_manifest,
          conflicting_manifest,
        ]
      )

  def testScriptInHeadInjectsBeforeFirstScript(self):
    in_dir = os.path.join(self._temp_dir, 'in')
    out_dir = os.path.join(self._temp_dir, 'out')
    os.makedirs(in_dir)

    html_path = os.path.join(in_dir, 'index.html')
    with open(html_path, 'w', encoding='utf-8') as f:
      f.write(
        '<!doctype html><html><head>\n'
        '  <!-- <script src="ignored_comment.js"></script> -->\n'
        '  <meta charset="utf-8">\n'
        '  <base href="chrome://foo">\n'
        '  <script type="module" src="app.js"></script>\n'
        '</head><body></body></html>'
      )

    generate_import_map.main(
      [
        '--in_folder',
        in_dir,
        '--out_folder',
        out_dir,
        '--self_repo_dir',
        'chrome/browser/resources/foo',
        '--in_files',
        'index.html',
      ]
    )

    with open(os.path.join(out_dir, 'index.html'), 'r', encoding='utf-8') as f:
      out_html = f.read()

    default_map = json.dumps({'imports': _DEFAULT_IMPORTS})
    importmap_tag = f'<script type="importmap">{default_map}</script>'
    self.assertIn(importmap_tag, out_html)
    self.assertLess(
      out_html.index('<base href="chrome://foo">'),
      out_html.index(importmap_tag),
    )
    self.assertLess(
      out_html.index(importmap_tag),
      out_html.index('<script type="module" src="app.js"></script>'),
    )

  def testModulepreloadInHeadInjectsBeforeLink(self):
    in_dir = os.path.join(self._temp_dir, 'in')
    out_dir = os.path.join(self._temp_dir, 'out')
    os.makedirs(in_dir)

    html_path = os.path.join(in_dir, 'index.html')
    with open(html_path, 'w', encoding='utf-8') as f:
      f.write(
        '<!doctype html><html><head>\n'
        '  <meta charset="utf-8">\n'
        '  <link rel="stylesheet" href="app.css">\n'
        '  <link rel="modulepreload" href="screens.js">\n'
        '</head><body><script type="module" src="app.js"></script></body>'
        '</html>'
      )

    generate_import_map.main(
      [
        '--in_folder',
        in_dir,
        '--out_folder',
        out_dir,
        '--self_repo_dir',
        'chrome/browser/resources/foo',
        '--in_files',
        'index.html',
      ]
    )

    with open(os.path.join(out_dir, 'index.html'), 'r', encoding='utf-8') as f:
      out_html = f.read()

    default_map = json.dumps({'imports': _DEFAULT_IMPORTS})
    importmap_tag = f'<script type="importmap">{default_map}</script>'
    self.assertIn(importmap_tag, out_html)
    self.assertLess(
      out_html.index('<link rel="stylesheet" href="app.css">'),
      out_html.index(importmap_tag),
    )
    self.assertLess(
      out_html.index(importmap_tag),
      out_html.index('<link rel="modulepreload" href="screens.js">'),
    )

  def testInvalidSelfRepoDirFails(self):
    in_dir = os.path.join(self._temp_dir, 'in')
    out_dir = os.path.join(self._temp_dir, 'out')
    os.makedirs(in_dir)

    with open(os.path.join(in_dir, 'index.html'), 'w', encoding='utf-8') as f:
      f.write('<!DOCTYPE html><html><head></head></html>')

    for invalid_dir in ['', '/', '.']:
      with self.assertRaisesRegex(AssertionError, 'Invalid self_repo_dir'):
        generate_import_map.main(
          [
            '--in_folder',
            in_dir,
            '--out_folder',
            out_dir,
            '--self_repo_dir',
            invalid_dir,
            '--in_files',
            'index.html',
          ]
        )

    conflict_metadata = os.path.join(self._temp_dir, 'conflict_metadata.json')
    with open(conflict_metadata, 'w', encoding='utf-8') as f:
      json.dump(['ui/webui/resources/js/|//resources/js/'], f)
    with self.assertRaisesRegex(AssertionError, 'Conflicting import map'):
      generate_import_map.main(
        [
          '--in_folder',
          in_dir,
          '--out_folder',
          out_dir,
          '--self_repo_dir',
          'ui/webui/resources/js',
          '--metadata_file',
          conflict_metadata,
          '--in_files',
          'index.html',
        ]
      )

    invalid_metadata = os.path.join(self._temp_dir, 'invalid_metadata.json')
    invalid_cases = [
      ('missing_separator', 'Invalid metadata entry'),
      ('|//resources/a.js', 'Invalid metadata entry'),
      ('a.js|', 'Invalid metadata entry'),
      (
        'chrome/browser/resources/settings_shared/|shared/settings/',
        'Invalid metadata target_url',
      ),
      ('a.js|//', 'Invalid metadata target_url'),
      (
        'ui/webui/resources/js/|//resources/js',
        'prefix target must end with "/"',
      ),
    ]
    for invalid_entry, expected_error in invalid_cases:
      with open(invalid_metadata, 'w', encoding='utf-8') as f:
        json.dump([invalid_entry], f)
      with self.assertRaisesRegex(AssertionError, expected_error):
        generate_import_map.main(
          [
            '--in_folder',
            in_dir,
            '--out_folder',
            out_dir,
            '--self_repo_dir',
            'chrome/browser/resources/foo',
            '--metadata_file',
            invalid_metadata,
            '--in_files',
            'index.html',
          ]
        )

  def testSchemeRewritesSchemeRelativeUrls(self):
    in_dir = os.path.join(self._temp_dir, 'in')
    out_dir = os.path.join(self._temp_dir, 'out')
    os.makedirs(in_dir)

    with open(os.path.join(in_dir, 'index.html'), 'w', encoding='utf-8') as f:
      f.write('<!DOCTYPE html><html><head></head></html>')

    manifest_file = os.path.join(self._temp_dir, 'mojo.json')
    with open(manifest_file, 'w', encoding='utf-8') as f:
      json.dump(
        {
          'entries': [
            {
              'base_dir': 'gen/ui/webui/resources/tsc/mojo',
              'serve_path_prefix': '//resources/mojo',
              'files': ['url/mojom/url.mojom-webui.js'],
            }
          ]
        },
        f,
      )

    for scheme in ['chrome', 'chrome-untrusted']:
      scheme_metadata_file = os.path.join(
        self._temp_dir, f'metadata_{scheme}.json'
      )
      with open(scheme_metadata_file, 'w', encoding='utf-8') as f:
        json.dump(
          [
            'ui/webui/resources/js/|//resources/js/',
            f'ui/webui/resources/js/|{scheme}://resources/js/',
            (
              'third_party/lit/v3_0/lit.rollup.js|'
              '//resources/lit/v3_0/lit.rollup.js'
            ),
            f'chrome/browser/resources/explicit/|{scheme}://explicit/',
            'chrome/browser/resources/shared/|/shared/',
          ],
          f,
        )

      scheme_out_dir = os.path.join(out_dir, scheme)
      generate_import_map.main(
        [
          '--in_folder',
          in_dir,
          '--out_folder',
          scheme_out_dir,
          '--self_repo_dir',
          'chrome/browser/resources/pdf',
          '--metadata_file',
          scheme_metadata_file,
          '--manifest_files',
          manifest_file,
          '--scheme',
          scheme,
          '--in_files',
          'index.html',
        ]
      )

      with open(
        os.path.join(scheme_out_dir, 'index.html'), 'r', encoding='utf-8'
      ) as f:
        html_out = f.read()
      with open(
        os.path.join(scheme_out_dir, 'test_loader.html'), 'r', encoding='utf-8'
      ) as f:
        test_loader_out = f.read()

      expected_map = {
        'imports': {
          'chrome/browser/resources/pdf/': '/',
          'chrome/test/data/webui/': f'{scheme}://webui-test/',
          'ui/webui/resources/js/': f'{scheme}://resources/js/',
          'third_party/lit/v3_0/lit.rollup.js': (
            f'{scheme}://resources/lit/v3_0/lit.rollup.js'
          ),
          'chrome/browser/resources/explicit/': f'{scheme}://explicit/',
          'chrome/browser/resources/shared/': '/shared/',
          'url/mojom/url.mojom-webui.js': (
            f'{scheme}://resources/mojo/url/mojom/url.mojom-webui.js'
          ),
        }
      }
      expected_tag = (
        f'<script type="importmap">{json.dumps(expected_map)}</script>'
      )
      self.assertIn(expected_tag, html_out)
      self.assertIn(expected_tag, test_loader_out)
      self.assertIn(
        f'<script src="{scheme}://webui-test/mocha.js"></script>',
        test_loader_out,
      )

  def testSchemeRejectsIncompatibleExplicitScheme(self):
    in_dir = os.path.join(self._temp_dir, 'in')
    out_dir = os.path.join(self._temp_dir, 'out')
    os.makedirs(in_dir)

    with open(os.path.join(in_dir, 'index.html'), 'w', encoding='utf-8') as f:
      f.write('<!DOCTYPE html><html><head></head></html>')

    metadata_file = os.path.join(self._temp_dir, 'mismatch.json')
    cases = [
      ('chrome', 'foo/bar.js|chrome-untrusted://foo/bar.js'),
      ('chrome-untrusted', 'foo/bar.js|chrome://foo/bar.js'),
    ]
    for scheme, entry in cases:
      with open(metadata_file, 'w', encoding='utf-8') as f:
        json.dump([entry], f)
      with self.assertRaisesRegex(AssertionError, 'incompatible with scheme'):
        generate_import_map.main(
          [
            '--in_folder',
            in_dir,
            '--out_folder',
            out_dir,
            '--self_repo_dir',
            'chrome/browser/resources/foo',
            '--metadata_file',
            metadata_file,
            '--scheme',
            scheme,
            '--in_files',
            'index.html',
          ]
        )


if __name__ == '__main__':
  unittest.main()
