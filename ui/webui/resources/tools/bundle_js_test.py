#!/usr/bin/env python3
# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import json
import bundle_js
import os
import shutil
import tempfile
import unittest

_CWD = os.getcwd()
_HERE_DIR = os.path.dirname(__file__)


class BundleJsTest(unittest.TestCase):
  def setUp(self):
    self._out_folder = tempfile.mkdtemp(dir=_HERE_DIR)
    self.maxDiff = None

  def tearDown(self):
    shutil.rmtree(self._out_folder)

  def _read_file(self, file):
    with open(file, 'r') as f:
      return f.read()

  def _read_out_file(self, file_name):
    assert self._out_folder
    return self._read_file(os.path.join(self._out_folder, file_name))

  def _check_dep_file(self, paths_from_test_dir, depfile_content):
    for path in paths_from_test_dir:
      abs_path = os.path.join(_HERE_DIR, 'tests', 'bundle_js', path)
      rel_path = os.path.relpath(abs_path, _CWD)
      self.assertIn(os.path.normpath(rel_path), depfile_content)

  def _check_bundle_output(self, expected_bundle_name, actual_bundle_name):
    expected_js = self._read_file(
      os.path.join(
        _HERE_DIR, 'tests', 'bundle_js', 'expected', expected_bundle_name
      )
    )
    actual_js = self._read_file(
      os.path.join(self._out_folder, actual_bundle_name)
    )
    self.assertMultiLineEqual(expected_js, actual_js)

  def _check_dep_file(self, paths_from_test_dir, depfile_content):
    for path in paths_from_test_dir:
      abs_path = os.path.join(_HERE_DIR, 'tests', 'bundle_js', path)
      rel_path = os.path.relpath(abs_path, _CWD)
      self.assertIn(os.path.normpath(rel_path), depfile_content)

  def _get_external_paths_args(self):
    resources_path = os.path.join(_HERE_DIR, 'tests', 'bundle_js', 'resources')
    custom_dir_foo = os.path.join(
      _HERE_DIR, 'tests', 'bundle_js', 'external', 'foo'
    )
    custom_dir_baz = os.path.join(
      _HERE_DIR, 'tests', 'bundle_js', 'external', 'baz'
    )
    custom_dir_bar = os.path.join(
      _HERE_DIR, 'tests', 'bundle_js', 'external', 'bar'
    )
    return [
      '--external_paths',
      '//resources|%s' % resources_path,
      'chrome://resources|%s' % resources_path,
      'chrome-untrusted://resources|%s' % resources_path,
      'ui/webui/resources/|%s' % resources_path,
      # Test case where an exact URL is redirected, not just a prefix.
      'some-fake-scheme://foo/baz.js|%s'
      % os.path.abspath(os.path.join(custom_dir_baz, 'baz.js')),
      'some-fake-scheme://foo|%s' % os.path.abspath(custom_dir_foo),
      'some-fake-scheme://bar|%s' % os.path.abspath(custom_dir_bar),
    ]

  def _run_bundle(self, custom_args, input_path=None):
    if input_path is None:
      input_path = os.path.join(_HERE_DIR, 'tests', 'bundle_js', 'src')

    args = (
      [
        '--depfile',
        os.path.join(self._out_folder, 'depfile.d'),
        '--target_name',
        'dummy_target_name',
        '--input',
        input_path,
        '--out_folder',
        self._out_folder,
      ]
      + self._get_external_paths_args()
      + custom_args
    )
    bundle_js.main(args)

  def testSimpleBundle(self):
    args = [
      '--host',
      'fake-host',
      '--js_module_in_files',
      'foo_ui.js',
    ]
    self._run_bundle(args)

    self._check_bundle_output('foo_ui.rollup.js', 'foo_ui.rollup.js')
    depfile_d = self._read_out_file('depfile.d')
    self._check_dep_file(['src/foo.js', 'src/subdir/baz.js'], depfile_d)

  def testBundleWithRootRelativeFails(self):
    args = [
      '--host',
      'fake-host',
      '--js_module_in_files',
      'root_relative_test.js',
    ]
    with self.assertRaises(Exception) as context:
      self._run_bundle(args)
    self.assertIn(
      "Root-relative import '/strings.m.js' in external path",
      str(context.exception),
    )

  def testBundleWithRootRelativeExcludes(self):
    args = [
      '--host',
      'chrome-extension://myextensionid',
      '--js_module_in_files',
      'root_relative_excludes.js',
    ]
    self._run_bundle(args)

    output_js = self._read_out_file('root_relative_excludes.rollup.js')
    self.assertIn(
      "import 'chrome-extension://myextensionid/strings.m.js';",
      output_js,
    )
    depfile_d = self._read_out_file('depfile.d')
    self.assertNotIn('strings.m.js', depfile_d)

  def testBundleWithResources(self):
    resources_path = './tests/bundle_js/resources'  # noqa: F841
    args = [
      '--host',
      'fake-host',
      '--js_module_in_files',
      'foo_ui.js',
    ]
    self._run_bundle(args)

    self._check_bundle_output('foo_ui.rollup.js', 'foo_ui.rollup.js')
    depfile_d = self._read_out_file('depfile.d')
    self._check_dep_file(
      ['resources/foo_resource.js', 'resources/bar_resource.js'], depfile_d
    )

  def testMultiBundleBundle(self):
    args = [
      '--host',
      'fake-host',
      '--js_module_in_files',
      'foo_ui.js',
      'bar_ui.js',
      '--out-manifest',
      os.path.join(self._out_folder, 'out_manifest.json'),
    ]
    self._run_bundle(args)

    # Check that the shared element is in the shared bundle and the non-shared
    # elements are in the individual bundles.
    self._check_bundle_output(
      'foo_ui_multi_bundle.rollup.js', 'foo_ui.rollup.js'
    )
    self._check_bundle_output('bar_ui.rollup.js', 'bar_ui.rollup.js')
    self._check_bundle_output('shared.rollup.js', 'shared.rollup.js')

    # All 3 JS files should be in the depfile.
    depfile_d = self._read_out_file('depfile.d')
    self._check_dep_file(
      ['src/foo.js', 'src/bar.js', 'src/subdir/baz.js'], depfile_d
    )

    manifest = json.loads(self._read_out_file('out_manifest.json'))
    self.assertEqual(3, len(manifest['files']))
    self.assertTrue('foo_ui.rollup.js' in manifest['files'])
    self.assertTrue('bar_ui.rollup.js' in manifest['files'])
    self.assertTrue('shared.rollup.js' in manifest['files'])

    self.assertEqual(
      os.path.normpath(os.path.relpath(self._out_folder, _CWD)),
      os.path.relpath(manifest['base_dir'], _CWD),
    )

  def testSimpleBundleExcludes(self):
    args = [
      '--host',
      'chrome-extension://myextensionid/',
      '--js_module_in_files',
      'foo_ui.js',
      '--exclude',
      'foo.js',
    ]
    self._run_bundle(args)

    self._check_bundle_output('foo_ui_excludes.rollup.js', 'foo_ui.rollup.js')
    depfile_d = self._read_out_file('depfile.d')
    self._check_dep_file(['src/subdir/baz.js'], depfile_d)
    self.assertNotIn('src/foo.js', depfile_d)

  # Tests that bundling resources for an untrusted UI can successfully exclude
  # resources imported from both chrome-untrusted://resources and scheme
  # relative paths.
  def testSimpleBundleExcludesResources(self):
    args = [
      '--host',
      'chrome-untrusted://fake-host',
      '--js_module_in_files',
      'foo_ui.js',
      '--exclude',
      '//resources/bar_resource.js',
      'chrome-untrusted://resources/foo_untrusted.js',
    ]
    self._run_bundle(args)

    output_js = self._read_out_file('foo_ui.rollup.js')  # noqa: F841
    self._check_bundle_output(
      'foo_ui_excludes_resources.rollup.js', 'foo_ui.rollup.js'
    )
    depfile_d = self._read_out_file('depfile.d')
    self.assertNotIn('resources/foo_untrusted.js', depfile_d)
    self.assertNotIn('resources/bar_resource.js', depfile_d)

  # Tests that bundling resources for an untrusted UI successfully bundles
  # resources from both chrome-untrusted://resources and //resources.
  def testSimpleBundleUntrustedResources(self):
    args = [
      '--host',
      'chrome-untrusted://fake-host',
      '--js_module_in_files',
      'foo_ui.js',
    ]
    self._run_bundle(args)

    self._check_bundle_output('foo_ui.rollup.js', 'foo_ui.rollup.js')
    depfile_d = self._read_out_file('depfile.d')
    self._check_dep_file(
      ['resources/foo_untrusted.js', 'resources/bar_resource.js'], depfile_d
    )

  def testBundleWithCustomLayeredPaths(self):
    args = [
      '--host',
      'fake-host',
      '--js_module_in_files',
      'foo_ui.js',
    ]
    self._run_bundle(args)

    self._check_bundle_output('foo_ui.rollup.js', 'foo_ui.rollup.js')
    depfile_d = self._read_out_file('depfile.d')
    self._check_dep_file(
      ['src/foo.js', 'external/foo/foo.js', 'external/bar/bar.js'], depfile_d
    )

  def testBundleWithBundleSubpath(self):
    args = [
      '--host',
      'fake-host',
      '--js_module_in_files',
      'subdir/baz_ui.js',
    ]
    self._run_bundle(args)

    self._check_bundle_output('baz_ui.rollup.js', 'subdir/baz_ui.rollup.js')
    depfile_d = self._read_out_file('depfile.d')
    self._check_dep_file(['src/foo.js', 'src/subdir/baz.js'], depfile_d)

  def testSimpleBundleWithCustomConfig(self):
    args = [
      '--host',
      'fake-host',
      '--js_module_in_files',
      'bar_wrapper.js',
      '--rollup_config',
      os.path.join(_HERE_DIR, 'tests', 'bundle_js', 'dummy.config.mjs'),
    ]
    self._run_bundle(args)

    self._check_bundle_output('bar_wrapper.rollup.js', 'bar_wrapper.rollup.js')
    depfile_d = self._read_out_file('depfile.d')
    self._check_dep_file(['src/bar.js'], depfile_d)

  # Tests that the generated rollup.config.mjs is reproducible across build
  # roots: it must store the input root relative to the cwd, not bake in an
  # absolute path that varies per checkout/sandbox/output dir.
  def testRollupConfigIsBuildRootIndependent(self):
    args = [
      '--host',
      'fake-host',
      '--js_module_in_files',
      'foo_ui.js',
    ]
    self._run_bundle(args)

    config = self._read_out_file('rollup.config.mjs')

    input_path = os.path.join(_HERE_DIR, 'tests', 'bundle_js', 'src')
    abs_input_path = os.path.abspath(input_path).replace('\\', '/')
    rel_input_path = os.path.relpath(abs_input_path, _CWD).replace('\\', '/')

    # The absolute input root must not be baked into the generated config.
    self.assertNotIn(abs_input_path, config)
    # Instead it is stored relative to the cwd and resolved back at load time.
    self.assertIn("resolve('%s')" % rel_input_path, config)

  def testSimpleBundleExcludesCss(self):
    args = [
      '--host',
      'fake-host',
      '--js_module_in_files',
      'foo_with_css.js',
    ]
    self._run_bundle(args)

    self._check_bundle_output(
      'foo_with_css_excludes_css.rollup.js', 'foo_with_css.rollup.js'
    )
    depfile_d = self._read_out_file('depfile.d')
    self._check_dep_file(
      ['src/foo.js', 'resources/foo_style.css.js'], depfile_d
    )
    self.assertNotIn('src/foo.css', depfile_d)

  def testBundleUntrustedCssJsRewritesUrls(self):
    args = [
      '--host',
      'chrome-untrusted://fake-host',
      '--js_module_in_files',
      'foo_with_css.js',
    ]
    self._run_bundle(args)

    output_js = self._read_out_file('foo_with_css.rollup.js')
    self.assertIn(
      'url(//resources/foo.svg)',
      output_js,
    )
    self.assertNotIn('url(chrome://resources/foo.svg)', output_js)
    depfile_d = self._read_out_file('depfile.d')
    self._check_dep_file(
      ['src/foo.js', 'resources/foo_style.css.js'], depfile_d
    )

  def testBundleWithExternalPathsManifests(self):
    manifest_path = os.path.join(
      _HERE_DIR, 'tests', 'bundle_js', 'external_paths_manifest.json'
    )
    self._run_bundle(
      [
        '--host',
        'fake-host',
        '--js_module_in_files',
        'entry_with_manifest.js',
        '--external_paths_manifests',
        manifest_path,
        # Passing the same manifest twice should deduplicate cleanly.
        manifest_path,
      ]
    )

    self._check_bundle_output(
      'entry_with_manifest.rollup.js', 'entry_with_manifest.rollup.js'
    )
    depfile_d = self._read_out_file('depfile.d')
    self._check_dep_file(
      [
        'src/entry_with_manifest.js',
        'external/mojo/bindings.mojom-webui.js',
        'external/mojo/helper.js',
        'external/shared/other.mojom-webui.js',
      ],
      depfile_d,
    )

    # Combining --rollup_config and --external_paths_manifests should fail.
    with self.assertRaisesRegex(
      AssertionError,
      '--external_paths_manifests cannot be used with --rollup_config',
    ):
      self._run_bundle(
        [
          '--host',
          'fake-host',
          '--js_module_in_files',
          'entry_with_manifest.js',
          '--rollup_config',
          os.path.join(_HERE_DIR, 'tests', 'bundle_js', 'dummy.config.mjs'),
          '--external_paths_manifests',
          manifest_path,
        ]
      )

    # Conflicting bare module entry in --external_paths should fail.
    with self.assertRaises(RuntimeError) as context:
      self._run_bundle(
        [
          '--host',
          'fake-host',
          '--js_module_in_files',
          'entry_with_manifest.js',
          '--external_paths',
          'mojo/bindings.mojom-webui.js|other/path/bindings.mojom-webui.js',
          '--external_paths_manifests',
          manifest_path,
        ]
      )
    self.assertIn('Conflicting external_paths entries', str(context.exception))

  def _write_file(self, path, content):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8') as f:
      f.write(content)

  def _run_bundle_with_dir(
    self, input_dir, out_dir, in_file, extra_args=None, host='fake-host'
  ):
    bundle_js.main(
      [
        '--depfile',
        os.path.join(out_dir, 'depfile.d'),
        '--target_name',
        'dummy_target_name',
        '--input',
        input_dir,
        '--out_folder',
        out_dir,
        '--host',
        host,
        '--js_module_in_files',
        in_file,
      ]
      + (extra_args or [])
    )

  # Tests bundling a UI that uses repo-relative imports for both shared
  # resources (`ui/webui/resources/...`) and its own files
  # (`chrome/browser/resources/fake_ui/...`), including deduplication against
  # `./` imports and excluding by either repo-relative or root-relative path.
  def testBundleWithRepoPaths(self):
    input_path = os.path.relpath(
      os.path.join(_HERE_DIR, 'tests', 'bundle_js', 'src'), _CWD
    ).replace('\\', '/')
    extra_args = self._get_external_paths_args() + [
      f'chrome/browser/resources/fake_ui/|{input_path}/',
    ]

    self._run_bundle_with_dir(
      input_path,
      self._out_folder,
      'repo_paths_ui.js',
      extra_args + ['--exclude', 'ui/webui/resources/bar_resource.js'],
    )

    self._check_bundle_output(
      'repo_paths_ui.rollup.js', 'repo_paths_ui.rollup.js'
    )
    depfile_d = self._read_out_file('depfile.d')
    self._check_dep_file(
      ['src/repo_paths_dep.js', 'resources/foo_resource.js'],
      depfile_d,
    )
    self.assertNotIn('strings.m.js', depfile_d)
    self.assertNotIn('resources/bar_resource.js', depfile_d)

    # Verify excluding a self-repo file by either root-relative or
    # repo-relative path externalizes both its repo-relative and './' imports,
    # and excluding a shared resource by `//resources/` URL also externalizes
    # its `ui/webui/resources/` import.
    for dep_exclude in [
      'repo_paths_dep.js',
      'chrome/browser/resources/fake_ui/repo_paths_dep.js',
    ]:
      self._run_bundle_with_dir(
        input_path,
        self._out_folder,
        'repo_paths_ui.js',
        extra_args + ['--exclude', '//resources/bar_resource.js', dep_exclude],
      )
      output_js = self._read_out_file('repo_paths_ui.rollup.js')
      self.assertIn(
        "import 'chrome/browser/resources/fake_ui/repo_paths_dep.js';",
        output_js,
      )
      self.assertIn("import './repo_paths_dep.js';", output_js)
      self.assertIn("import 'ui/webui/resources/bar_resource.js';", output_js)
      self.assertNotIn('Hello from src/repo_paths_dep.js', output_js)
      self.assertNotIn('Hello from resources/bar_resource.js', output_js)
      depfile_d = self._read_out_file('depfile.d')
      self.assertNotIn('repo_paths_dep.js', depfile_d)
      self.assertNotIn('bar_resource.js', depfile_d)

  # Tests exact full-file external_paths (both from --external_paths_manifests
  # and --external_paths), cross-alias deduplication and exclusion, exact-over-
  # prefix precedence, and verbatim unmapped bare / leading-'/' excludes.
  def testBundleExactPathsAndExcludes(self):
    resources_path = os.path.relpath(
      os.path.join(_HERE_DIR, 'tests', 'bundle_js', 'resources'), _CWD
    ).replace('\\', '/')
    custom_dir_foo = os.path.abspath(
      os.path.join(_HERE_DIR, 'tests', 'bundle_js', 'external', 'foo')
    )
    custom_dir_baz = os.path.abspath(
      os.path.join(_HERE_DIR, 'tests', 'bundle_js', 'external', 'baz')
    )
    excluded_exact_path = os.path.join(self._out_folder, 'excluded_exact.js')
    self._write_file(
      excluded_exact_path, "console.log('should not be bundled');\n"
    )
    manifest_path = os.path.join(self._out_folder, 'external_manifest.json')
    self._write_file(
      manifest_path,
      json.dumps(
        {
          'entries': [
            {
              'base_dir': resources_path,
              'import_path_prefix': 'shared',
              'files': ['foo_resource.js', 'bar_resource.js'],
            }
          ]
        }
      ),
    )

    self._write_file(
      os.path.join(self._out_folder, 'exact_entry.js'),
      # Deduplicated across manifest bare specifier and //resources/ URL:
      "import 'shared/foo_resource.js';\n"
      "import '//resources/foo_resource.js';\n"
      # Cross-alias excluded via manifest bare specifier:
      "import 'shared/bar_resource.js';\n"
      "import '//resources/bar_resource.js';\n"
      # Exact URLs listed after their prefix (one bundled, one excluded):
      "import 'some-fake-scheme://foo/baz.js';\n"
      "import 'some-fake-scheme://foo/excluded_exact.js';\n"
      # Verbatim unmapped bare specifier and leading-'/' excludes:
      "import 'third_party/d3/d3.min.js';\n"
      "import '/unmapped/sre_browser.js';\n",
    )
    self._run_bundle_with_dir(
      self._out_folder,
      self._out_folder,
      'exact_entry.js',
      [
        '--external_paths_manifests',
        manifest_path,
        '--external_paths',
        '//resources|%s' % resources_path,
        # List prefix before exact file URLs to verify exact-path precedence.
        'some-fake-scheme://foo|%s' % custom_dir_foo,
        'some-fake-scheme://foo/baz.js|%s'
        % os.path.join(custom_dir_baz, 'baz.js'),
        'some-fake-scheme://foo/excluded_exact.js|%s' % excluded_exact_path,
        '--exclude',
        'shared/bar_resource.js',
        'some-fake-scheme://foo/excluded_exact.js',
        'third_party/d3/d3.min.js',
        '/unmapped/sre_browser.js',
      ],
    )
    output_js = self._read_out_file('exact_entry.rollup.js')
    self.assertEqual(1, output_js.count('Hello from resources/foo_resource.js'))
    self.assertIn('Hello from external/baz/baz.js', output_js)
    self.assertIn("import 'shared/bar_resource.js';", output_js)
    self.assertIn("import '//resources/bar_resource.js';", output_js)
    self.assertNotIn('Hello from resources/bar_resource.js', output_js)
    self.assertIn(
      "import 'some-fake-scheme://foo/excluded_exact.js';", output_js
    )
    self.assertNotIn('should not be bundled', output_js)
    self.assertIn("import 'third_party/d3/d3.min.js';", output_js)
    self.assertIn("import '/unmapped/sre_browser.js';", output_js)
    self.assertNotIn('chrome://fake-host/unmapped/sre_browser.js', output_js)

  # Tests that an unmapped bare module specifier fails bundling when not listed
  # in --exclude.
  def testBundleUnmappedBareSpecifierFails(self):
    self._write_file(
      os.path.join(self._out_folder, 'bare_entry.js'),
      "import 'third_party/d3/d3.min.js';\n",
    )
    with self.assertRaises(RuntimeError) as context:
      self._run_bundle_with_dir(
        self._out_folder, self._out_folder, 'bare_entry.js'
      )
    self.assertIn(
      'Invalid absolute path: third_party/d3/d3.min.js is not in |excludes|',
      str(context.exception),
    )

  # Tests prefix external_paths edge cases in a single bundle:
  # - Prefix pointing to |input| itself (with dots in hostname & dir name) does
  #   not misclassify |input| as an external origin or an exact file path, and
  #   matches root-relative --exclude entries.
  # - Slashless prefix pointing to an ancestor of |input| (with a later
  #   duplicate entry to verify first-wins ordering) allows root-relative
  #   imports inside |input|, bundles './' and bare imports from external
  #   siblings, and normalizes trailing '/' for excluded './' imports.
  def testBundleExternalPathPrefixesAndOrigins(self):
    resources_path = os.path.relpath(
      os.path.join(_HERE_DIR, 'tests', 'bundle_js', 'resources'), _CWD
    ).replace('\\', '/')
    ancestor = os.path.join(self._out_folder, 'ancestor')
    dotted_root = os.path.join(ancestor, 'dir.top-chrome')
    common_dir = os.path.join(ancestor, 'common')
    other_dir = os.path.join(self._out_folder, 'other')
    out_dir = os.path.join(self._out_folder, 'bundled')
    os.makedirs(out_dir)

    self._write_file(
      os.path.join(dotted_root, 'root_dep.js'), "console.log('root_dep');\n"
    )
    self._write_file(
      os.path.join(common_dir, 'helper_dep.js'),
      "export const HELPER_VAL = 'helper_dep';\n",
    )
    self._write_file(
      os.path.join(common_dir, 'excluded_dep.js'),
      "console.log('should not be bundled');\n",
    )
    # Also import a bare specifier from this external file to ensure
    # getPathForPrefix() only treats './' and '../' as relative to origin.
    self._write_file(
      os.path.join(common_dir, 'helper.js'),
      "import {HELPER_VAL} from './helper_dep.js';\n"
      "import './excluded_dep.js';\n"
      "import 'ui/webui/resources/foo_resource.js';\n"
      'console.log(HELPER_VAL);\n',
    )
    self._write_file(
      os.path.join(other_dir, 'common', 'helper.js'),
      "console.log('from other');\n",
    )
    self._write_file(
      os.path.join(dotted_root, 'main.js'),
      "import '/strings.m.js';\n"
      "import 'chrome://fake-host.top-chrome/root_dep.js';\n"
      "import 'chrome://fake-host.top-chrome/excluded_root_dep.js';\n"
      "import '/shared/bar_resource.js';\n"
      "import 'chrome://ancestor-host/common/helper.js';\n",
    )
    self._run_bundle_with_dir(
      dotted_root,
      out_dir,
      'main.js',
      [
        '--exclude',
        'excluded_root_dep.js',
        'chrome://ancestor-host/common/excluded_dep.js',
        '--external_paths',
        'chrome://fake-host.top-chrome|%s' % dotted_root,
        'chrome://ancestor-host|%s' % ancestor,
        # Duplicate trailing-'/' entry listed later must not override the first.
        'chrome://ancestor-host/|%s/' % other_dir,
        '/shared|%s' % resources_path,
        'ui/webui/resources/|%s/' % resources_path,
      ],
      host='fake-host.top-chrome',
    )
    output_js = self._read_out_file(os.path.join('bundled', 'main.rollup.js'))
    self.assertIn(
      "import 'chrome://fake-host.top-chrome/strings.m.js';", output_js
    )
    self.assertIn(
      "import 'chrome://fake-host.top-chrome/excluded_root_dep.js';", output_js
    )
    self.assertIn(
      "import 'chrome://ancestor-host/common/excluded_dep.js';", output_js
    )
    self.assertIn("console.log('root_dep');", output_js)
    self.assertIn("const HELPER_VAL = 'helper_dep';", output_js)
    self.assertIn('Hello from resources/foo_resource.js', output_js)
    self.assertIn('Hello from resources/bar_resource.js', output_js)
    self.assertNotIn('should not be bundled', output_js)
    self.assertNotIn('from other', output_js)

  # Tests that a root-relative import inside an external sibling under an
  # ancestor external_path (outside |input|) is still rejected.
  def testBundleRootRelativeInAncestorExternalPathFails(self):
    ancestor = os.path.join(self._out_folder, 'ancestor')
    sub_root = os.path.join(ancestor, 'foreground', 'js')
    out_dir = os.path.join(self._out_folder, 'bundled')
    os.makedirs(out_dir)
    self._write_file(
      os.path.join(ancestor, 'common', 'bad.js'), "import '/strings.m.js';\n"
    )
    self._write_file(
      os.path.join(sub_root, 'main_bad.js'),
      "import 'chrome://fake-host/common/bad.js';\n",
    )
    with self.assertRaises(RuntimeError) as context:
      self._run_bundle_with_dir(
        sub_root,
        out_dir,
        'main_bad.js',
        ['--external_paths', 'chrome://fake-host/|%s/' % ancestor],
      )
    self.assertIn(
      "Root-relative import '/strings.m.js'", str(context.exception)
    )

  def testBundleWithEntryPointImportFails(self):
    src_dir = os.path.join(self._out_folder, 'entry_import_src')
    os.makedirs(src_dir)

    # 1. Single-entry self-import (entry.js -> dep.js -> ./entry.js).
    self._write_file(
      os.path.join(src_dir, 'self_entry.js'),
      "import './self_dep.js';\nexport const A = 1;\n",
    )
    self._write_file(
      os.path.join(src_dir, 'self_dep.js'),
      "import {A} from './self_entry.js';\nconsole.log(A);\n",
    )
    with self.assertRaises(RuntimeError) as context:
      self._run_bundle(
        ['--host', 'fake-host', '--js_module_in_files', 'self_entry.js'],
        input_path=src_dir,
      )
    self.assertIn(
      "Invalid import of bundle entry point 'self_entry.js' from 'self_dep.js'",
      str(context.exception),
    )

    # 2. Multi-entry cross-import (lazy.js -> sub/dep.js -> ../main.js).
    self._write_file(
      os.path.join(src_dir, 'main.js'), "export {X} from './leaf.js';\n"
    )
    self._write_file(os.path.join(src_dir, 'leaf.js'), 'export const X = 42;\n')
    self._write_file(
      os.path.join(src_dir, 'lazy.js'), "import './sub/dep.js';\n"
    )
    self._write_file(
      os.path.join(src_dir, 'sub', 'dep.js'),
      "import {X} from '../main.js';\nconsole.log(X);\n",
    )
    with self.assertRaises(RuntimeError) as context:
      self._run_bundle(
        [
          '--host',
          'fake-host',
          '--js_module_in_files',
          'main.js',
          'lazy.js',
        ],
        input_path=src_dir,
      )
    self.assertIn(
      "Invalid import of bundle entry point 'main.js' from 'sub/dep.js'",
      str(context.exception),
    )

    # 3. Root-relative cross-import (lazy_abs.js -> /main.js).
    self._write_file(
      os.path.join(src_dir, 'lazy_abs.js'),
      "import {X} from '/main.js';\nconsole.log(X);\n",
    )
    with self.assertRaises(RuntimeError) as context:
      self._run_bundle(
        [
          '--host',
          'fake-host',
          '--js_module_in_files',
          'main.js',
          'lazy_abs.js',
        ],
        input_path=src_dir,
      )
    self.assertIn(
      "Invalid import of bundle entry point 'main.js' from 'lazy_abs.js'",
      str(context.exception),
    )

    # 4. External-path URL cross-import
    # (lazy_ext.js -> chrome://fake-host/main.js mapped via --external_paths).
    self._write_file(
      os.path.join(src_dir, 'lazy_ext.js'),
      "import {X} from 'chrome://fake-host/main.js';\nconsole.log(X);\n",
    )
    with self.assertRaises(RuntimeError) as context:
      self._run_bundle(
        [
          '--host',
          'fake-host',
          '--js_module_in_files',
          'main.js',
          'lazy_ext.js',
          '--external_paths',
          'chrome://fake-host|%s' % os.path.relpath(src_dir, _CWD),
        ],
        input_path=src_dir,
      )
    self.assertIn(
      "Invalid import of bundle entry point 'main.js' from 'lazy_ext.js'",
      str(context.exception),
    )


if __name__ == '__main__':
  unittest.main()
