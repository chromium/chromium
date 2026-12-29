#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

REPOSITORY_ROOT = os.path.abspath(
    os.path.join(os.path.dirname(__file__), '..', '..'))
sys.path.append(os.path.join(REPOSITORY_ROOT, 'tools', 'licenses'))

import licenses

class GetLicenseUrlsTest(unittest.TestCase):
    def setUp(self):
        super().setUp()
        self.temp_dir = tempfile.mkdtemp()
        # Clear caches before each test
        licenses._GIT_ORIGIN_CACHE.clear()
        licenses._GIT_ROOT_CACHE.clear()

    def tearDown(self):
        shutil.rmtree(self.temp_dir)
        super().tearDown()

    def _init_git_repo(self, repo_path):
        subprocess.check_call(['git', 'init'], cwd=repo_path)
        subprocess.check_call(['git', 'config', 'user.email', 'test@example.com'], cwd=repo_path)
        subprocess.check_call(['git', 'config', 'user.name', 'Test User'], cwd=repo_path)

    def _add_remote(self, repo_path, name, url):
        subprocess.check_call(['git', 'remote', 'add', name, url], cwd=repo_path)

    def test_standard_git_repo(self):
        repo_path = os.path.join(self.temp_dir, 'repo')
        os.makedirs(repo_path)
        self._init_git_repo(repo_path)
        self._add_remote(repo_path, 'origin', 'https://github.com/example/repo.git')

        # Create a dummy license file
        license_file = 'LICENSE'
        with open(os.path.join(repo_path, license_file), 'w') as f:
            f.write('Dummy license')

        # Run _GetLicenseUrls
        # scan_root is temp_dir
        # license_file is 'repo/LICENSE'
        urls = licenses._GetLicenseUrls(self.temp_dir, ['repo/LICENSE'])

        # git_root is temp_dir/repo
        # abs_f is temp_dir/repo/LICENSE
        # repo_rel is LICENSE
        expected_url = 'https://github.com/example/repo/+/main/LICENSE'
        self.assertEqual(urls, [expected_url])

    def test_multiple_remotes(self):
        repo_path = os.path.join(self.temp_dir, 'repo')
        os.makedirs(repo_path)
        self._init_git_repo(repo_path)
        self._add_remote(repo_path, 'upstream', 'https://github.com/upstream/repo.git')
        self._add_remote(repo_path, 'origin', 'https://github.com/example/repo.git')

        license_file = 'LICENSE'
        with open(os.path.join(repo_path, license_file), 'w') as f:
            f.write('Dummy license')

        urls = licenses._GetLicenseUrls(self.temp_dir, ['repo/LICENSE'])

        # Should prioritize origin
        expected_url = 'https://github.com/example/repo/+/main/LICENSE'
        self.assertEqual(urls, [expected_url])

    def test_non_git_directory(self):
        non_repo_path = os.path.join(self.temp_dir, 'non_repo')
        os.makedirs(non_repo_path)

        license_file = 'LICENSE'
        with open(os.path.join(non_repo_path, license_file), 'w') as f:
            f.write('Dummy license')

        urls = licenses._GetLicenseUrls(self.temp_dir, ['non_repo/LICENSE'])

        # Should fallback to Chromium URL
        expected_url = 'https://chromium.googlesource.com/chromium/src/+/main/non_repo/LICENSE'
        self.assertEqual(urls, [expected_url])

    def test_relative_scan_root(self):
        repo_path = os.path.join(self.temp_dir, 'repo')
        os.makedirs(repo_path)
        self._init_git_repo(repo_path)
        self._add_remote(repo_path, 'origin', 'https://github.com/example/repo.git')

        license_file = 'LICENSE'
        with open(os.path.join(repo_path, license_file), 'w') as f:
            f.write('Dummy license')

        # Use relative path if possible, but temp_dir is absolute.
        # Let's try to use os.path.relpath to test relative behavior.
        rel_scan_root = os.path.relpath(self.temp_dir, start=os.getcwd())

        urls = licenses._GetLicenseUrls(rel_scan_root, ['repo/LICENSE'])

        expected_url = 'https://github.com/example/repo/+/main/LICENSE'
        self.assertEqual(urls, [expected_url])

    def test_relative_local_remote(self):
        # Create an upstream repo
        upstream_path = os.path.join(self.temp_dir, 'upstream_repo')
        os.makedirs(upstream_path)
        self._init_git_repo(upstream_path)
        self._add_remote(upstream_path, 'origin', 'https://github.com/upstream/project.git')

        # Create a local clone directory that points to upstream via relative path
        repo_path = os.path.join(self.temp_dir, 'local_repo')
        os.makedirs(repo_path)
        self._init_git_repo(repo_path)
        # Add relative path remote '../upstream_repo'
        self._add_remote(repo_path, 'origin', '../upstream_repo')

        license_file = 'LICENSE'
        with open(os.path.join(repo_path, license_file), 'w') as f:
            f.write('Dummy license')

        urls = licenses._GetLicenseUrls(self.temp_dir, ['local_repo/LICENSE'])

        # Should recursively resolve through the relative local path to the upstream URL
        expected_url = 'https://github.com/upstream/project/+/main/LICENSE'
        self.assertEqual(urls, [expected_url])

    def test_absolute_scan_root(self):
        repo_path = os.path.join(self.temp_dir, 'repo')
        os.makedirs(repo_path)
        self._init_git_repo(repo_path)
        self._add_remote(repo_path, 'origin', 'https://github.com/example/repo.git')

        license_file = 'LICENSE'
        with open(os.path.join(repo_path, license_file), 'w') as f:
            f.write('Dummy license')

        urls = licenses._GetLicenseUrls(self.temp_dir, ['repo/LICENSE'])

        expected_url = 'https://github.com/example/repo/+/main/LICENSE'
        self.assertEqual(urls, [expected_url])
    def test_format_gitiles_url(self):
        base_url = 'https://chromium.googlesource.com/chromium/src'
        rel_path = 'third_party/foo/LICENSE'
        url = licenses._FormatGitilesUrl(base_url, rel_path)
        self.assertEqual(url, 'https://chromium.googlesource.com/chromium/src/+/main/third_party/foo/LICENSE')

        # Test path with Windows backslashes or Path object
        win_path = pathlib.PureWindowsPath('third_party\\foo\\LICENSE')
        url_from_win = licenses._FormatGitilesUrl(base_url, win_path)
        self.assertEqual(url_from_win, 'https://chromium.googlesource.com/chromium/src/+/main/third_party/foo/LICENSE')

    def test_resolve_remote_url(self):
        # Web URL ending in .git
        self.assertEqual(
            licenses._ResolveRemoteUrl('https://github.com/foo/bar.git', self.temp_dir),
            ['https://github.com/foo/bar']
        )
        # Web URL not ending in .git
        self.assertEqual(
            licenses._ResolveRemoteUrl('https://chromium.googlesource.com/foo/bar', self.temp_dir),
            ['https://chromium.googlesource.com/foo/bar']
        )

    def test_resolve_git_license_url_outside_repo(self):
        # Non-repo file should return None from _ResolveGitLicenseUrl
        non_repo_file = os.path.join(self.temp_dir, 'outside_LICENSE')
        with open(non_repo_file, 'w') as f:
            f.write('Dummy')
        self.assertIsNone(licenses._ResolveGitLicenseUrl(non_repo_file))


class FindThirdPartyDirsTest(unittest.TestCase):
  def test_skips_only_the_chromeos_sdk_cache(self):
    with tempfile.TemporaryDirectory() as root:
      build = pathlib.Path(root) / 'build'
      cached = build / 'cros_cache' / 'sysroot' / 'third_party' / 'lib'
      sibling = build / 'cros_cache_extra' / 'third_party' / 'lib'
      for dependency in (cached, sibling):
        dependency.mkdir(parents=True)
        (dependency / 'LICENSE').write_text('Test license')

      self.assertEqual(
        licenses.FindThirdPartyDirs(root), [str(sibling.relative_to(root))]
      )


class CollectTargetBuildFilesFromGnGraphTest(unittest.TestCase):
    def test_skips_build_tool_deps_in_native_and_cross_builds(self):
        # Cross-build graph where host_toolchain != default_toolchain, plus a
        # build tool in default_toolchain tagged with label_with_toolchain.
        deps_by_target = {
            '//app:app': {
                'deps': [
                    '//:root_target',
                    '//base:base',
                    '//net/domains:gen_gperf',
                    '//third_party/rust/crate:lib',
                    '//chrome/updater:extract_syms',
                ],
            },
            '//:root_target': {'deps': []},
            '//base:base': {'deps': ['//third_party/boringssl:boringssl']},
            '//third_party/boringssl:boringssl': {'deps': []},
            '//net/domains:gen_gperf': {
                'deps': [
                    '//net/tools/tld_cleanup:tld_cleanup',
                    '//third_party/icu:copy_icudata('
                    '//build/toolchain/linux:clang_x64)',
                ],
            },
            '//net/tools/tld_cleanup:tld_cleanup': {
                'deps': ['//third_party/icu:icuuc'],
            },
            '//third_party/icu:icuuc': {'deps': []},
            (
                '//third_party/icu:copy_icudata('
                '//build/toolchain/linux:clang_x64)'
            ): {'deps': []},
            '//third_party/rust/crate:lib': {
                'deps': [
                    '//third_party/rust/syn/v2:lib('
                    '//build/toolchain/linux:'
                    'clang_x64_for_rust_host_build_tools)',
                ],
            },
            '//chrome/updater:extract_syms': {
                'deps': [
                    '//third_party/breakpad:dump_syms('
                    '//build/toolchain/linux:'
                    'clang_x64_host_with_system_allocator)',
                ],
            },
        }
        metadata_by_target = {
            '//net/domains:gen_gperf': {
                'metadata': {
                    'build_tool_deps': [
                        # Tagged with label_with_toolchain for default_toolchain
                        # (omitted by gn desc in deps_by_target).
                        '//net/tools/tld_cleanup:tld_cleanup('
                        '//build/toolchain/android:android_clang_arm64)',
                        '//third_party/icu:copy_icudata('
                        '//build/toolchain/linux:clang_x64)',
                    ],
                },
            },
        }
        result = licenses._CollectTargetBuildFilesFromGnGraph(
            '/repo', '//app', deps_by_target, metadata_by_target
        )
        self.assertEqual(
            result,
            [
                os.path.join('/repo', 'BUILD.gn'),
                os.path.join('/repo', 'base', 'BUILD.gn'),
                os.path.join('/repo', 'chrome', 'updater', 'BUILD.gn'),
                os.path.join('/repo', 'net', 'domains', 'BUILD.gn'),
                os.path.join('/repo', 'third_party', 'boringssl', 'BUILD.gn'),
                os.path.join(
                    '/repo', 'third_party', 'rust', 'crate', 'BUILD.gn'
                ),
            ],
        )

    def test_cross_build_host_tool_tag_does_not_skip_same_target_in_default_tc(
        self,
    ):
        deps_by_target = {
            '//app:app': {
                'deps': [
                    '//shared/tool:tool',
                    '//shared/tool:tool(//build/toolchain/linux:clang_x64)',
                ],
            },
            '//shared/tool:tool': {'deps': ['//third_party/shipped:lib']},
            '//third_party/shipped:lib': {'deps': []},
            '//shared/tool:tool(//build/toolchain/linux:clang_x64)': {
                'deps': [
                    '//third_party/host_only:lib('
                    '//build/toolchain/linux:clang_x64)',
                ],
            },
            '//third_party/host_only:lib(//build/toolchain/linux:clang_x64)': {
                'deps': [],
            },
        }
        metadata_by_target = {
            '//app:app': {
                'metadata': {
                    'build_tool_deps': [
                        '//shared/tool:tool(//build/toolchain/linux:clang_x64)',
                    ],
                },
            },
        }
        result = licenses._CollectTargetBuildFilesFromGnGraph(
            '/repo', '//app:app', deps_by_target, metadata_by_target
        )
        self.assertEqual(
            result,
            [
                os.path.join('/repo', 'shared', 'tool', 'BUILD.gn'),
                os.path.join('/repo', 'third_party', 'shipped', 'BUILD.gn'),
            ],
        )

    def test_retains_dep_reachable_via_both_build_tool_and_target_edge(self):
        deps_by_target = {
            '//app:app': {'deps': ['//net:gen', '//third_party/icu:icuuc']},
            '//net:gen': {'deps': ['//net:tool']},
            '//net:tool': {'deps': ['//third_party/icu:icuuc']},
            '//third_party/icu:icuuc': {'deps': []},
        }
        metadata_by_target = {
            '//net:gen': {
                'metadata': {
                    'build_tool_deps': [
                        '//net:tool(//build/toolchain/linux:clang_x64)',
                    ],
                },
            },
        }
        result = licenses._CollectTargetBuildFilesFromGnGraph(
            '/repo', '//app:app', deps_by_target, metadata_by_target
        )
        self.assertEqual(
            result,
            [
                os.path.join('/repo', 'net', 'BUILD.gn'),
                os.path.join('/repo', 'third_party', 'icu', 'BUILD.gn'),
            ],
        )

    def test_retains_secondary_target_toolchain_when_untagged(self):
        deps_by_target = {
            '//app:app': {
                'deps': [
                    '//third_party/icu:icuuc('
                    '//build/toolchain/android:android_clang_arm)',
                ],
            },
            '//third_party/icu:icuuc('
            '//build/toolchain/android:android_clang_arm)': {'deps': []},
        }
        result = licenses._CollectTargetBuildFilesFromGnGraph(
            '/repo', '//app:app', deps_by_target, {}
        )
        self.assertEqual(
            result,
            [os.path.join('/repo', 'third_party', 'icu', 'BUILD.gn')],
        )

    def test_parse_gn_desc_json_skips_leading_warnings(self):
        stdout = (
            'WARNING at build arg file:1:1: Build argument has no effect.\n'
            'foo = { bar = 1 }\n'
            '{\n'
            '  "//a:b": {"deps": []}\n'
            '}\n'
        )
        self.assertEqual(
            licenses._ParseGnDescJson(stdout), {'//a:b': {'deps': []}}
        )

    def test_canonicalize_gn_label(self):
        self.assertEqual(
            licenses._CanonicalizeGnLabel('//tools/android/devil_util'),
            '//tools/android/devil_util:devil_util',
        )
        self.assertEqual(
            licenses._CanonicalizeGnLabel('//tools/android/devil_util/'),
            '//tools/android/devil_util:devil_util',
        )
        self.assertEqual(
            licenses._CanonicalizeGnLabel(
                '//tools/android/devil_util/(//build/toolchain/linux:clang_x64)'
            ),
            '//tools/android/devil_util:devil_util('
            '//build/toolchain/linux:clang_x64)',
        )

    def test_raises_when_root_target_missing(self):
        with self.assertRaisesRegex(RuntimeError, 'not found in gn desc'):
            licenses._CollectTargetBuildFilesFromGnGraph(
                '/repo', '//missing:target', {}, {}
            )

    def test_cli_requires_gn_target(self):
        argv = ['licenses.py', 'list', '--exclude-build-tool-deps']
        with (
            mock.patch.object(sys, 'argv', argv),
            mock.patch.object(sys, 'stderr'),
            self.assertRaises(SystemExit) as ctx,
        ):
            licenses.main()
        self.assertEqual(ctx.exception.code, 2)


if __name__ == '__main__':
    unittest.main()
