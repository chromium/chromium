#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Unit tests for linker_driver.py."""

import os
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

_THIS_DIR = os.path.dirname(os.path.abspath(__file__))
if _THIS_DIR not in sys.path:
    sys.path.insert(0, _THIS_DIR)

import linker_driver  # noqa: E402

_SAMPLE_OTOOL_WITH_ID = b"""\
libfoo.dylib:
Load command 0
      cmd LC_SEGMENT_64
  cmdsize 72
  segname __TEXT
Load command 1
          cmd LC_ID_DYLIB
      cmdsize 56
         name @rpath/libfoo.dylib (offset 24)
   time stamp 2 Thu Jan  1 00:00:02 1970
      current version 0.0.0
compatibility version 0.0.0
Load command 2
     cmd LC_SYMTAB
 cmdsize 24
"""

_SAMPLE_OTOOL_NO_ID = b"""\
foo.so:
Load command 0
      cmd LC_SEGMENT_64
  cmdsize 72
  segname __TEXT
"""


class LinkerDriverTocTest(unittest.TestCase):
    def _make_driver(self, output='libfoo.dylib'):
        driver = linker_driver.LinkerDriver(
            [
                'linker_driver.py',
                '-Wcrl,driver,clang++',
                '-Wcrl,otoolpath,llvm-otool',
                '-Wcrl,nmpath,llvm-nm',
                '-o',
                output,
            ]
        )
        driver.set_otool_path('llvm-otool')
        driver.set_nm_path('llvm-nm')
        return driver

    def test_extract_toc_with_lc_id_dylib(self):
        driver = self._make_driver()
        nm_out = (
            b'\n'
            b'libfoo.dylib:\n'
            b'0000000000001000 T _foo\n'
            b'0000000000002000 D _bar\n'
            b'0000000000000000 I _alias (indirect for _foo)\n'
        )
        with mock.patch(
            'subprocess.check_output',
            side_effect=[_SAMPLE_OTOOL_WITH_ID, nm_out],
        ) as mock_check_output:
            toc = driver._extract_toc()

        self.assertEqual(
            mock_check_output.call_args_list,
            [
                mock.call(['llvm-otool', '-l', 'libfoo.dylib']),
                mock.call(['llvm-nm', '-Ugp', 'libfoo.dylib']),
            ],
        )
        self.assertEqual(
            toc,
            b'          cmd LC_ID_DYLIB\n'
            b'      cmdsize 56\n'
            b'         name @rpath/libfoo.dylib (offset 24)\n'
            b'   time stamp 2 Thu Jan  1 00:00:02 1970\n'
            b'      current version 0.0.0\n'
            b'compatibility version 0.0.0\n'
            b'T _foo\n'
            b'D _bar\n'
            b'I _alias (indirect for _foo)\n',
        )

    def test_extract_toc_without_lc_id_dylib(self):
        driver = self._make_driver('foo.so')
        with mock.patch(
            'subprocess.check_output',
            side_effect=[_SAMPLE_OTOOL_NO_ID, b''],
        ):
            self.assertEqual(driver._extract_toc(), b'')

        with mock.patch(
            'subprocess.check_output',
            side_effect=[_SAMPLE_OTOOL_NO_ID, b'0000000000001000 T _entry\n'],
        ):
            self.assertEqual(driver._extract_toc(), b'T _entry\n')

    def test_extract_toc_too_many_lc_id_dylibs(self):
        driver = self._make_driver()
        dup_otool = _SAMPLE_OTOOL_WITH_ID + _SAMPLE_OTOOL_WITH_ID
        with mock.patch(
            'subprocess.check_output',
            side_effect=[dup_otool, b''],
        ):
            with self.assertRaises(ValueError):
                driver._extract_toc()

    def test_extract_toc_large_symbol_table(self):
        driver = self._make_driver()
        num_symbols = 200_000
        nm_out = (
            b'\n'.join(
                f'{i:016x} T __ZN8chromium4test6symbol{i}Ev'.encode()
                for i in range(num_symbols)
            )
            + b'\n'
        )
        with mock.patch(
            'subprocess.check_output',
            side_effect=[_SAMPLE_OTOOL_WITH_ID, nm_out],
        ):
            toc = driver._extract_toc()

        toc_lines = toc.splitlines()
        self.assertEqual(len(toc_lines), 6 + num_symbols)
        self.assertEqual(toc_lines[0], b'          cmd LC_ID_DYLIB')
        self.assertEqual(toc_lines[6], b'T __ZN8chromium4test6symbol0Ev')
        self.assertEqual(
            toc_lines[-1],
            f'T __ZN8chromium4test6symbol{num_symbols - 1}Ev'.encode(),
        )

    def test_output_toc_updates_only_when_changed(self):
        driver = self._make_driver()
        with tempfile.TemporaryDirectory() as tmpdir:
            orig_cwd = os.getcwd()
            os.chdir(tmpdir)
            try:
                toc_name = 'libfoo.dylib.TOC'
                with mock.patch(
                    'subprocess.check_output',
                    side_effect=[
                        _SAMPLE_OTOOL_WITH_ID,
                        b'0000000000001000 T _foo\n',
                    ],
                ):
                    self.assertEqual(driver.output_toc(toc_name), [toc_name])

                os.utime(toc_name, (1000, 1000))
                with mock.patch(
                    'subprocess.check_output',
                    side_effect=[
                        _SAMPLE_OTOOL_WITH_ID,
                        b'0000000000009000 T _foo\n',
                    ],
                ):
                    driver.output_toc(toc_name)
                self.assertEqual(int(os.path.getmtime(toc_name)), 1000)

                with mock.patch(
                    'subprocess.check_output',
                    side_effect=[
                        _SAMPLE_OTOOL_WITH_ID,
                        b'0000000000009000 T _foo\n000000000000a000 T _bar\n',
                    ],
                ):
                    driver.output_toc(toc_name)
                self.assertNotEqual(int(os.path.getmtime(toc_name)), 1000)
                with open(toc_name, 'rb') as f:
                    content = f.read()
                self.assertTrue(content.endswith(b'T _foo\nT _bar\n'))
            finally:
                os.chdir(orig_cwd)


class LinkerDriverNoDsymTest(unittest.TestCase):
    def test_nodsym_skips_object_path_lto_and_writes_dsym_stubs(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            out_bin = os.path.join(tmpdir, 'gen_tool')
            stale_file = os.path.join(
                tmpdir, 'gen_tool.dSYM', 'Contents', 'stale.txt'
            )
            os.makedirs(os.path.dirname(stale_file), exist_ok=True)
            with open(stale_file, 'wb') as f:
                f.write(b'stale')

            driver = linker_driver.LinkerDriver(
                [
                    'linker_driver.py',
                    '-Wcrl,driver,clang++',
                    '-Wcrl,object_path_lto',
                    f'-Wcrl,dsym,{tmpdir}',
                    '-Wcrl,dsymutilpath,/nonexistent/dsymutil',
                    '-Wcrl,nodsym,aarch64',
                    'main.o',
                    '-o',
                    out_bin,
                ]
            )
            with mock.patch('subprocess.check_call') as mock_check_call:
                driver.run()

            self.assertEqual(mock_check_call.call_count, 1)
            link_cmd = mock_check_call.call_args[0][0]
            self.assertEqual(link_cmd, ['clang++', 'main.o', '-o', out_bin])
            self.assertIsNone(driver._object_path_lto)

            dsym_dir = os.path.join(tmpdir, 'gen_tool.dSYM')
            self.assertFalse(os.path.exists(stale_file))
            self.assertTrue(
                os.path.isfile(os.path.join(dsym_dir, 'Contents', 'Info.plist'))
            )
            self.assertTrue(
                os.path.isfile(
                    os.path.join(
                        dsym_dir, 'Contents', 'Resources', 'DWARF', 'gen_tool'
                    )
                )
            )
            self.assertTrue(
                os.path.isfile(
                    os.path.join(
                        dsym_dir,
                        'Contents',
                        'Resources',
                        'Relocations',
                        'aarch64',
                        'gen_tool.yml',
                    )
                )
            )

    def test_nodsym_without_dsym_flag_creates_no_dsym_dir(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            out_bin = os.path.join(tmpdir, 'gen_tool')
            driver = linker_driver.LinkerDriver(
                [
                    'linker_driver.py',
                    '-Wcrl,driver,clang++',
                    '-Wcrl,nodsym,x86_64',
                    'main.o',
                    '-o',
                    out_bin,
                ]
            )
            with mock.patch('subprocess.check_call') as mock_check_call:
                driver.run()

            self.assertEqual(mock_check_call.call_count, 1)
            self.assertFalse(
                os.path.exists(os.path.join(tmpdir, 'gen_tool.dSYM'))
            )

    def test_nodsym_requires_arch(self):
        driver = linker_driver.LinkerDriver(
            [
                'linker_driver.py',
                '-Wcrl,driver,clang++',
                '-Wcrl,nodsym,',
                'main.o',
                '-o',
                'gen_tool',
            ]
        )
        with mock.patch('subprocess.check_call'):
            with self.assertRaises(ValueError):
                driver.run()


class LinkerDriverEntitlementsTest(unittest.TestCase):
    def test_entitlements_runs_after_strip_on_darwin(self):
        driver = linker_driver.LinkerDriver(
            [
                'linker_driver.py',
                '-Wcrl,driver,clang++',
                '-Wcrl,strip,-x',
                '-Wcrl,entitlements,mte.plist',
                'main.o',
                '-o',
                'prog',
            ]
        )
        with mock.patch.object(sys, 'platform', 'darwin'):
            with mock.patch('subprocess.check_call') as mock_check_call:
                driver.run()

        self.assertEqual(
            [call[0][0] for call in mock_check_call.call_args_list],
            [
                ['clang++', 'main.o', '-o', 'prog'],
                ['xcrun', 'strip', '-x', 'prog'],
                [
                    'xcrun',
                    'codesign',
                    '--force',
                    '--sign',
                    '-',
                    '--timestamp=none',
                    '--entitlements',
                    'mte.plist',
                    'prog',
                ],
            ],
        )

    def test_codesignpath_overrides_default_command(self):
        driver = linker_driver.LinkerDriver(
            [
                'linker_driver.py',
                '-Wcrl,driver,clang++',
                '-Wcrl,codesignpath,/usr/bin/codesign',
                '-Wcrl,entitlements,mte.plist',
                'main.o',
                '-o',
                'prog',
            ]
        )
        with mock.patch.object(sys, 'platform', 'linux'):
            with mock.patch('subprocess.check_call') as mock_check_call:
                driver.run()

        self.assertEqual(
            [call[0][0] for call in mock_check_call.call_args_list],
            [
                ['clang++', 'main.o', '-o', 'prog'],
                [
                    '/usr/bin/codesign',
                    '--force',
                    '--sign',
                    '-',
                    '--timestamp=none',
                    '--entitlements',
                    'mte.plist',
                    'prog',
                ],
            ],
        )

    def test_codesignpath_after_entitlements_flag(self):
        driver = linker_driver.LinkerDriver(
            [
                'linker_driver.py',
                '-Wcrl,driver,clang++',
                '-Wcrl,entitlements,mte.plist',
                '-Wcrl,codesignpath,/custom/codesign',
                'main.o',
                '-o',
                'prog',
            ]
        )
        with mock.patch.object(sys, 'platform', 'linux'):
            with mock.patch('subprocess.check_call') as mock_check_call:
                driver.run()

        self.assertEqual(
            [call[0][0] for call in mock_check_call.call_args_list],
            [
                ['clang++', 'main.o', '-o', 'prog'],
                [
                    '/custom/codesign',
                    '--force',
                    '--sign',
                    '-',
                    '--timestamp=none',
                    '--entitlements',
                    'mte.plist',
                    'prog',
                ],
            ],
        )

    def test_entitlements_skipped_on_non_darwin(self):
        driver = linker_driver.LinkerDriver(
            [
                'linker_driver.py',
                '-Wcrl,driver,clang++',
                '-Wcrl,entitlements,mte.plist',
                'main.o',
                '-o',
                'prog',
            ]
        )
        with mock.patch.object(sys, 'platform', 'linux'):
            with mock.patch('subprocess.check_call') as mock_check_call:
                driver.run()

        self.assertEqual(mock_check_call.call_count, 1)

    def test_entitlements_requires_path(self):
        driver = linker_driver.LinkerDriver(
            [
                'linker_driver.py',
                '-Wcrl,driver,clang++',
                '-Wcrl,entitlements,',
                'main.o',
                '-o',
                'prog',
            ]
        )
        with mock.patch('subprocess.check_call'):
            with self.assertRaises(ValueError):
                driver.run()

    def test_codesignpath_requires_path(self):
        driver = linker_driver.LinkerDriver(
            [
                'linker_driver.py',
                '-Wcrl,driver,clang++',
                '-Wcrl,codesignpath,',
                '-Wcrl,entitlements,mte.plist',
                'main.o',
                '-o',
                'prog',
            ]
        )
        with mock.patch('subprocess.check_call'):
            with self.assertRaises(ValueError):
                driver.run()

    def test_duplicate_entitlements_raises(self):
        driver = linker_driver.LinkerDriver(
            [
                'linker_driver.py',
                '-Wcrl,driver,clang++',
                '-Wcrl,entitlements,a.plist',
                '-Wcrl,entitlements,b.plist',
                'main.o',
                '-o',
                'prog',
            ]
        )
        with self.assertRaises(AssertionError):
            driver.run()

    def test_entitlements_failure_removes_output(self):
        driver = linker_driver.LinkerDriver(
            [
                'linker_driver.py',
                '-Wcrl,driver,clang++',
                '-Wcrl,entitlements,mte.plist',
                'main.o',
                '-o',
                'prog',
            ]
        )
        with mock.patch.object(sys, 'platform', 'darwin'):
            with mock.patch(
                'subprocess.check_call',
                side_effect=[None, RuntimeError('codesign failed')],
            ):
                with mock.patch.object(
                    linker_driver, '_remove_path'
                ) as mock_remove_path:
                    with self.assertRaises(RuntimeError):
                        driver.run()

        mock_remove_path.assert_called_once_with('prog')


class LinkerDriverObjectPathLtoTest(unittest.TestCase):
    def setUp(self):
        self._temp_dir = tempfile.TemporaryDirectory()
        self._orig_cwd = os.getcwd()
        os.chdir(self._temp_dir.name)

    def tearDown(self):
        os.chdir(self._orig_cwd)
        self._temp_dir.cleanup()

    def _run_driver(self, output, extra_args=None):
        args = [
            'linker_driver.py',
            '-Wcrl,driver,clang++',
            '-Wcrl,object_path_lto',
            '-o',
            output,
        ]
        if extra_args:
            args.extend(extra_args)
        linker_driver.LinkerDriver(args).run()

    def test_deterministic_path_and_cleanup(self):
        """Tests that `-object_path_lto` is deterministic and cleaned up."""
        expected_dir = os.path.join('obj', 'foo', 'bar.lto_objects')
        dummy_obj = os.path.join(expected_dir, '1.arm64.lto.o')
        seen_cmds = []

        def fake_check_call(cmd, env=None):
            seen_cmds.append(cmd)
            self.assertTrue(os.path.isdir(expected_dir))
            if cmd[0] == 'clang++':
                with open(dummy_obj, 'w') as f:
                    f.write('lto')
            elif cmd[0] == 'dsymutil':
                self.assertTrue(os.path.isfile(dummy_obj))

        with mock.patch.object(
            subprocess, 'check_call', side_effect=fake_check_call
        ):
            self._run_driver(
                'obj/foo/bar',
                ['-Wcrl,dsym,.', '-Wcrl,dsymutilpath,dsymutil'],
            )
            self.assertFalse(os.path.exists(expected_dir))
            self._run_driver(
                'obj/foo/bar',
                ['-Wcrl,dsym,.', '-Wcrl,dsymutilpath,dsymutil'],
            )
            self.assertFalse(os.path.exists(expected_dir))

        self.assertEqual(len(seen_cmds), 4)
        self.assertEqual(seen_cmds[0][0], 'clang++')
        self.assertEqual(seen_cmds[1][0], 'dsymutil')
        self.assertEqual(seen_cmds[2][0], 'clang++')
        self.assertEqual(seen_cmds[3][0], 'dsymutil')
        expected_flag = f'-Wl,-object_path_lto,{expected_dir}'
        self.assertIn(expected_flag, seen_cmds[0])
        self.assertEqual(seen_cmds[0], seen_cmds[2])

    def test_cleans_stale_dir_and_cleans_up_on_failure(self):
        """Tests stale directory removal before link and cleanup on failure."""
        expected_dir = 'prog.lto_objects'
        os.makedirs(expected_dir)
        stale_file = os.path.join(expected_dir, 'stale.o')
        with open(stale_file, 'w') as f:
            f.write('stale')

        def failing_check_call(cmd, env=None):
            self.assertTrue(os.path.isdir(expected_dir))
            self.assertFalse(os.path.exists(stale_file))
            raise subprocess.CalledProcessError(1, cmd)

        with mock.patch.object(
            subprocess, 'check_call', side_effect=failing_check_call
        ):
            with self.assertRaises(subprocess.CalledProcessError):
                self._run_driver('./prog')

        self.assertFalse(os.path.exists(expected_dir))

    def test_distinct_paths_for_different_outputs(self):
        """Tests that distinct linker outputs use distinct LTO directories."""
        seen_flags = []

        def fake_check_call(cmd, env=None):
            seen_flags.extend(
                a for a in cmd if a.startswith('-Wl,-object_path_lto,')
            )

        with mock.patch.object(
            subprocess, 'check_call', side_effect=fake_check_call
        ):
            self._run_driver('out_a')
            self._run_driver('out_b')

        self.assertEqual(
            seen_flags,
            [
                '-Wl,-object_path_lto,out_a.lto_objects',
                '-Wl,-object_path_lto,out_b.lto_objects',
            ],
        )


if __name__ == '__main__':
    unittest.main()
