#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import json
import os
import tempfile
import unittest
from unittest import mock

import vs_toolchain


class VsToolchainTest(unittest.TestCase):
    def test_rebase_toolchain_path_virtual_root(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            virtual_src = os.path.join(tmp_dir, 'virtual_src')
            virtual_tc = os.path.join(
                virtual_src,
                'third_party',
                'depot_tools',
                'win_toolchain',
                'vs_files',
                'abc123',
            )
            os.makedirs(virtual_tc)

            physical_tc = os.path.join(
                tmp_dir,
                'physical_ws',
                'src',
                'third_party',
                'depot_tools',
                'win_toolchain',
                'vs_files',
                'abc123',
            )
            self.assertEqual(
                vs_toolchain._RebaseToolchainPath(
                    physical_tc, src_dir=virtual_src
                ),
                virtual_tc,
            )

    def test_rebase_toolchain_path_already_in_src_dir(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            src_dir = os.path.join(tmp_dir, 'src')
            tc_path = os.path.join(
                src_dir,
                'third_party',
                'depot_tools',
                'win_toolchain',
                'vs_files',
                'abc123',
            )
            # Even without creating tc_path on disk, paths already rooted at
            # src_dir must be returned unchanged.
            self.assertEqual(
                vs_toolchain._RebaseToolchainPath(tc_path, src_dir=src_dir),
                tc_path,
            )

    def test_rebase_toolchain_path_missing_target_unchanged(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            virtual_src = os.path.join(tmp_dir, 'virtual_src')
            os.makedirs(
                os.path.join(
                    virtual_src,
                    'third_party',
                    'depot_tools',
                    'win_toolchain',
                    'vs_files',
                )
            )
            stale_tc = os.path.join(
                tmp_dir,
                'physical_ws',
                'src',
                'third_party',
                'depot_tools',
                'win_toolchain',
                'vs_files',
                'missing_hash',
            )
            self.assertEqual(
                vs_toolchain._RebaseToolchainPath(
                    stale_tc, src_dir=virtual_src
                ),
                stale_tc,
            )

    def test_rebase_toolchain_path_non_matching_inputs(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            virtual_src = os.path.join(tmp_dir, 'virtual_src')
            self.assertIsNone(
                vs_toolchain._RebaseToolchainPath(None, src_dir=virtual_src)
            )
            self.assertEqual(
                vs_toolchain._RebaseToolchainPath('', src_dir=virtual_src), ''
            )
            rel_path = os.path.join(
                'third_party', 'depot_tools', 'win_toolchain', 'vs_files', 'x'
            )
            self.assertEqual(
                vs_toolchain._RebaseToolchainPath(
                    rel_path, src_dir=virtual_src
                ),
                rel_path,
            )
            external_path = os.path.join(
                tmp_dir, 'external_depot_tools', 'win_toolchain', 'vs_files'
            )
            self.assertEqual(
                vs_toolchain._RebaseToolchainPath(
                    external_path, src_dir=virtual_src
                ),
                external_path,
            )

    def test_set_environment_rebases_toolchain_subpaths(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            virtual_src = os.path.join(tmp_dir, 'virtual_src')
            virtual_build = os.path.join(virtual_src, 'build')
            virtual_tc = os.path.join(
                virtual_src,
                'third_party',
                'depot_tools',
                'win_toolchain',
                'vs_files',
                'abc123',
            )
            os.makedirs(virtual_build)
            os.makedirs(os.path.join(virtual_tc, 'Windows Kits', '10'))
            os.makedirs(os.path.join(virtual_tc, 'sys64'))
            os.makedirs(os.path.join(virtual_tc, 'sys32'))
            os.makedirs(os.path.join(virtual_tc, 'sysarm64'))
            # Intentionally do not create virtual_tc/wdk to verify optional
            # subpaths under the toolchain root are still rebased.

            physical_tc = os.path.join(
                tmp_dir,
                'physical_ws',
                'src',
                'third_party',
                'depot_tools',
                'win_toolchain',
                'vs_files',
                'abc123',
            )
            json_path = os.path.join(virtual_build, 'win_toolchain.json')
            with open(json_path, 'w', encoding='utf-8') as f:
                json.dump(
                    {
                        'path': physical_tc,
                        'version': vs_toolchain.GetVisualStudioVersion(),
                        'win_sdk': os.path.join(
                            physical_tc, 'Windows Kits', '10'
                        ),
                        'wdk': os.path.join(physical_tc, 'wdk'),
                        'runtime_dirs': [
                            os.path.join(physical_tc, 'sys64'),
                            os.path.join(physical_tc, 'sys32'),
                            os.path.join(physical_tc, 'sysarm64'),
                        ],
                    },
                    f,
                )

            env = {'PATH': '/usr/bin', 'DEPOT_TOOLS_WIN_TOOLCHAIN': '1'}
            with (
                mock.patch.object(vs_toolchain, 'script_dir', virtual_build),
                mock.patch.object(vs_toolchain, 'json_data_file', json_path),
                mock.patch.dict(os.environ, env, clear=True),
            ):
                runtime_dirs = vs_toolchain.SetEnvironmentAndGetRuntimeDllDirs()
                self.assertEqual(
                    os.environ['GYP_MSVS_OVERRIDE_PATH'], virtual_tc
                )
                self.assertEqual(
                    os.environ['WINDOWSSDKDIR'],
                    os.path.join(virtual_tc, 'Windows Kits', '10'),
                )
                self.assertEqual(
                    os.environ['WDK_DIR'], os.path.join(virtual_tc, 'wdk')
                )
                expected_runtime_dirs = [
                    os.path.join(virtual_tc, 'sys64'),
                    os.path.join(virtual_tc, 'sys32'),
                    os.path.join(virtual_tc, 'sysarm64'),
                ]
                self.assertEqual(runtime_dirs, expected_runtime_dirs)
                self.assertTrue(
                    os.environ['PATH'].startswith(
                        os.path.pathsep.join(expected_runtime_dirs)
                    )
                )

    def test_set_environment_unchanged_without_virtual_path(self):
        with tempfile.TemporaryDirectory() as tmp_dir:
            src_dir = os.path.join(tmp_dir, 'src')
            build_dir = os.path.join(src_dir, 'build')
            tc_dir = os.path.join(
                src_dir,
                'third_party',
                'depot_tools',
                'win_toolchain',
                'vs_files',
                'abc123',
            )
            os.makedirs(build_dir)
            json_path = os.path.join(build_dir, 'win_toolchain.json')
            win_sdk = os.path.join(tc_dir, 'Windows Kits', '10')
            wdk = os.path.join(tc_dir, 'wdk')
            expected_runtime_dirs = [
                os.path.join(tc_dir, 'sys64'),
                os.path.join(tc_dir, 'sys32'),
                os.path.join(tc_dir, 'sysarm64'),
            ]
            with open(json_path, 'w', encoding='utf-8') as f:
                json.dump(
                    {
                        'path': tc_dir,
                        'version': vs_toolchain.GetVisualStudioVersion(),
                        'win_sdk': win_sdk,
                        'wdk': wdk,
                        'runtime_dirs': expected_runtime_dirs,
                    },
                    f,
                )

            env = {'PATH': '/usr/bin', 'DEPOT_TOOLS_WIN_TOOLCHAIN': '1'}
            with (
                mock.patch.object(vs_toolchain, 'script_dir', build_dir),
                mock.patch.object(vs_toolchain, 'json_data_file', json_path),
                mock.patch.dict(os.environ, env, clear=True),
            ):
                runtime_dirs = vs_toolchain.SetEnvironmentAndGetRuntimeDllDirs()
                self.assertEqual(os.environ['GYP_MSVS_OVERRIDE_PATH'], tc_dir)
                self.assertEqual(os.environ['WINDOWSSDKDIR'], win_sdk)
                self.assertEqual(os.environ['WDK_DIR'], wdk)
                self.assertEqual(runtime_dirs, expected_runtime_dirs)


if __name__ == '__main__':
    unittest.main()
