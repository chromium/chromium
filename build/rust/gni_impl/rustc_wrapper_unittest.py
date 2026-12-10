#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import io
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.append(os.path.dirname(__file__))
import rustc_wrapper
from rustc_wrapper import PrepareRustEnvForExecution


class PrepareRustEnvForExecutionTest(unittest.TestCase):
    def test_prepends_active_python_dir_to_existing_path(self) -> None:
        env = {'PATH': '/usr/bin:/bin'}
        expected_python_dir = os.path.dirname(os.path.abspath(sys.executable))

        PrepareRustEnvForExecution(env)

        self.assertEqual(
            env['PATH'],
            f'{expected_python_dir}{os.pathsep}/usr/bin:/bin',
        )

    @mock.patch.dict(os.environ, {}, clear=True)
    def test_prepends_active_python_dir_when_path_unset(self) -> None:
        env: dict[str, str] = {}
        expected_python_dir = os.path.dirname(os.path.abspath(sys.executable))

        PrepareRustEnvForExecution(env)

        self.assertEqual(
            env['PATH'],
            f'{expected_python_dir}{os.pathsep}{os.defpath}',
        )


# TODO(https://crbug.com/590642761): Remove along with the temporary Windows
# timeout diagnostics in rustc_wrapper.py once the hang root cause is fixed.
class WindowsTimeoutTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmpdir = tempfile.TemporaryDirectory()
        self.tmpdir = pathlib.Path(self._tmpdir.name)
        self.output_path = self.tmpdir / 'libfoo.rlib'
        self.depfile_path = self.tmpdir / 'libfoo.rlib.d'

    def tearDown(self) -> None:
        self._tmpdir.cleanup()

    def test_default_timeout_enabled_only_on_windows_host(self) -> None:
        with mock.patch.object(sys, 'platform', 'win32'):
            self.assertEqual(
                rustc_wrapper._DefaultRustcTimeoutSeconds(),
                rustc_wrapper._WINDOWS_RUSTC_TIMEOUT_SECONDS,
            )
        for platform in ('linux', 'darwin'):
            with mock.patch.object(sys, 'platform', platform):
                self.assertIsNone(rustc_wrapper._DefaultRustcTimeoutSeconds())

    def test_format_windows_process_tree(self) -> None:
        long_cmd = 'helper.exe ' + 'x' * 300
        procs = [
            {
                'ProcessId': 100,
                'ParentProcessId': 50,
                'Name': 'rustc.exe',
                'ThreadCount': 16,
                'UserModeTime': 14_250_000,
                'KernelModeTime': 3_100_000,
                'CommandLine': 'rustc.exe @foo.rsp',
            },
            {
                'ProcessId': 202,
                'ParentProcessId': 100,
                'Name': 'lld-link.exe',
                'ThreadCount': 8,
            },
            {
                'ProcessId': 201,
                'ParentProcessId': 100,
                'Name': '',
                'ThreadCount': 2,
                'CommandLine': long_cmd,
            },
            {
                'ProcessId': 999,
                'ParentProcessId': 1,
                'Name': 'unrelated.exe',
                'ThreadCount': 4,
            },
        ]

        lines = rustc_wrapper._FormatWindowsProcessTree(100, procs)

        self.assertEqual(len(lines), 3)
        self.assertEqual(
            lines[0],
            '  pid=100 ppid=50 exe=rustc.exe threads=16 '
            'user=1.43s kernel=0.31s cmd=rustc.exe @foo.rsp',
        )
        self.assertTrue(
            lines[1].startswith('    pid=201 ppid=100 exe=<unknown> threads=2')
        )
        self.assertTrue(lines[1].endswith('...'))
        self.assertEqual(
            lines[2],
            '    pid=202 ppid=100 exe=lld-link.exe threads=8',
        )

    def test_format_windows_process_tree_handles_missing_root_and_cycles(
        self,
    ) -> None:
        self.assertEqual(
            rustc_wrapper._FormatWindowsProcessTree(100, []),
            ['  (process not found in snapshot)'],
        )
        procs = [
            {'ProcessId': 100, 'ParentProcessId': 200, 'Name': 'rustc.exe'},
            {'ProcessId': 200, 'ParentProcessId': 100, 'Name': 'child.exe'},
        ]
        lines = rustc_wrapper._FormatWindowsProcessTree(100, procs)
        self.assertEqual(len(lines), 2)
        self.assertIn('pid=100', lines[0])
        self.assertIn('pid=200', lines[1])

    def test_run_rustc_normal_exit(self) -> None:
        fake_proc = mock.MagicMock(pid=1234)
        fake_proc.wait.return_value = 0

        with mock.patch.object(
            subprocess, 'Popen', return_value=fake_proc
        ) as popen_mock:
            result = rustc_wrapper.RunRustc(
                [pathlib.Path('rustc'), '--version'],
                env={'PATH': '/usr/bin'},
                output_path=self.output_path,
                depfile_path=self.depfile_path,
                timeout_seconds=1800,
            )

        popen_mock.assert_called_once_with(
            [pathlib.Path('rustc'), '--version'], env={'PATH': '/usr/bin'}
        )
        fake_proc.wait.assert_called_once_with(timeout=1800)
        fake_proc.kill.assert_not_called()
        self.assertEqual(result.returncode, 0)

    def test_run_rustc_windows_timeout_logs_tree_and_runs_taskkill(
        self,
    ) -> None:
        self.depfile_path.write_text('libfoo.rlib: foo.rs\n', encoding='utf-8')
        fake_proc = mock.MagicMock(pid=100)
        fake_proc.wait.side_effect = [
            subprocess.TimeoutExpired(cmd=['rustc.exe'], timeout=1800),
            -1,
        ]
        ps_payload = json.dumps(
            {
                'ProcessId': 100,
                'ParentProcessId': 50,
                'Name': 'rustc.exe',
                'ThreadCount': 16,
                'UserModeTime': 15_000_000,
                'KernelModeTime': 2_500_000,
            }
        )
        run_results = [
            subprocess.CompletedProcess(
                ['powershell.exe'], 0, stdout=ps_payload, stderr=''
            ),
            subprocess.CompletedProcess(
                ['taskkill.exe'],
                0,
                stdout=(
                    'SUCCESS: The process with PID 100 has been terminated.\n'
                ),
                stderr='',
            ),
        ]
        stderr = io.StringIO()

        with (
            mock.patch.object(sys, 'platform', 'win32'),
            mock.patch.object(sys, 'stderr', stderr),
            mock.patch.object(subprocess, 'Popen', return_value=fake_proc),
            mock.patch.object(
                subprocess, 'run', side_effect=run_results
            ) as run_mock,
        ):
            with self.assertRaises(SystemExit) as cm:
                rustc_wrapper.RunRustc(
                    [pathlib.Path('third_party/rust/bin/rustc.exe')],
                    env={},
                    output_path=self.output_path,
                    depfile_path=self.depfile_path,
                    timeout_seconds=1800,
                )

        self.assertEqual(cm.exception.code, 124)
        self.assertEqual(run_mock.call_count, 2)
        self.assertEqual(
            run_mock.call_args_list[0].args[0][0], 'powershell.exe'
        )
        self.assertEqual(
            run_mock.call_args_list[1].args[0],
            ['taskkill.exe', '/F', '/T', '/PID', '100'],
        )
        fake_proc.kill.assert_not_called()
        err_text = stderr.getvalue()
        self.assertIn(
            'ERROR: `rustc.exe` (pid=100) timed out after 1800s while building',
            err_text,
        )
        self.assertIn(f'NOTE: output {self.output_path}: missing', err_text)
        self.assertIn(f'NOTE: depfile {self.depfile_path}: exists (', err_text)
        self.assertIn(
            'pid=100 ppid=50 exe=rustc.exe threads=16 user=1.50s kernel=0.25s',
            err_text,
        )
        self.assertIn('NOTE: taskkill: SUCCESS:', err_text)

    def test_run_rustc_windows_timeout_falls_back_to_kill_on_errors(
        self,
    ) -> None:
        fake_proc = mock.MagicMock(pid=100)
        fake_proc.wait.side_effect = [
            subprocess.TimeoutExpired(cmd=['rustc.exe'], timeout=1800),
            subprocess.TimeoutExpired(
                cmd=['rustc.exe'], timeout=rustc_wrapper._TERMINATE_WAIT_SECONDS
            ),
        ]
        stderr = io.StringIO()

        with (
            mock.patch.object(sys, 'platform', 'win32'),
            mock.patch.object(sys, 'stderr', stderr),
            mock.patch.object(subprocess, 'Popen', return_value=fake_proc),
            mock.patch.object(
                subprocess, 'run', side_effect=OSError('helper unavailable')
            ),
        ):
            with self.assertRaises(SystemExit) as cm:
                rustc_wrapper.RunRustc(
                    [pathlib.Path('rustc.exe')],
                    env={},
                    output_path=self.output_path,
                    depfile_path=self.depfile_path,
                    timeout_seconds=1800,
                )

        self.assertEqual(cm.exception.code, 124)
        fake_proc.kill.assert_called_once()
        err_text = stderr.getvalue()
        self.assertIn('timeout diagnostics failed', err_text)
        self.assertIn('taskkill failed', err_text)
        self.assertIn('did not exit within', err_text)

    def test_real_subprocess_timeout_exits_124(self) -> None:
        stderr = io.StringIO()
        with mock.patch.object(sys, 'stderr', stderr):
            with self.assertRaises(SystemExit) as cm:
                rustc_wrapper.RunRustc(
                    [sys.executable, '-c', 'import time; time.sleep(60)'],
                    env=dict(os.environ),
                    output_path=self.output_path,
                    depfile_path=self.depfile_path,
                    timeout_seconds=0.1,
                )

        self.assertEqual(cm.exception.code, 124)
        self.assertIn('timed out after 0.1s while building', stderr.getvalue())


class ProfileUseInputsTest(unittest.TestCase):
    def test_split_pgo_flags(self) -> None:
        args = [
            '--edition=2021',
            '-Cprofile-generate',
            '-Cprofile-use=pgo/default.profdata',
            '-Cprofile-use=',
            '-C',
            'profile-use=../../profiles/renderer.profdata',
            '-C',
            'profile-generate=out/pgo',
            '-C',
            'profile-use=',
            '-C',
            'opt-level=3',
            '-C',
        ]
        filtered, pgo_flags, profile_paths = rustc_wrapper.split_pgo_flags(args)
        self.assertEqual(
            filtered,
            ['--edition=2021', '-C', 'opt-level=3', '-C'],
        )
        self.assertEqual(
            pgo_flags,
            [
                '-Cprofile-generate',
                '-Cprofile-use=pgo/default.profdata',
                '-Cprofile-use=',
                '-C',
                'profile-use=../../profiles/renderer.profdata',
                '-C',
                'profile-generate=out/pgo',
                '-C',
                'profile-use=',
            ],
        )
        self.assertEqual(
            profile_paths,
            ['pgo/default.profdata', '../../profiles/renderer.profdata'],
        )

    def test_verify_inputs_accepts_extracted_profile_use_path(self) -> None:
        abs_build_root = os.getcwd().replace('\\', '/') + '/'
        cases = [
            ('chrome/build/test.profdata', 'chrome/build/test.profdata'),
            ('./chrome/build/test.profdata', 'chrome/build/test.profdata'),
            (r'chrome\build\test.profdata', 'chrome/build/test.profdata'),
            (
                abs_build_root + 'chrome/build/test.profdata',
                'chrome/build/test.profdata',
            ),
        ]
        for flag_path, dep_path in cases:
            args = ['-Cprofile-use=' + flag_path]
            sources = {'lib.rs'}
            _, _, profile_paths = rustc_wrapper.split_pgo_flags(args)
            for path in profile_paths:
                sources.add(rustc_wrapper.normalize_path(path, abs_build_root))
            self.assertTrue(
                rustc_wrapper.verify_inputs(
                    f'libfoo.rlib: lib.rs {dep_path}', sources, abs_build_root
                )
            )


if __name__ == '__main__':
    unittest.main()
