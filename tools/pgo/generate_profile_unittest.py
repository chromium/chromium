#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
'''Unit tests for generate_profile.py.'''

import os
import subprocess
import tempfile
import unittest
from unittest import mock

import psutil

import generate_profile


def _make_fake_proc(pid: int, exe: str | None) -> mock.MagicMock:
    proc = mock.MagicMock(spec=psutil.Process)
    proc.pid = pid
    proc.info = {'exe': exe}
    return proc


def _make_cli_args(tmpdir: str) -> generate_profile.OptionsNamespace:
    builddir = os.path.join(tmpdir, 'out')
    os.makedirs(builddir, exist_ok=True)
    args = generate_profile.OptionsNamespace()
    args.builddir = builddir
    args.profiledir = os.path.join(tmpdir, 'profile')
    args.android_browser = None
    args.target_arch = 'x64'
    args.verbose = 0
    args.quiet = 0
    args.dry_run = False
    args.skip_profdata = True
    args.separate_renderer_pgo = False
    return args


class FindBuilddirProcessesTest(unittest.TestCase):
    def test_matches_paths_inside_builddir(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            builddir = os.path.realpath(os.path.join(tmpdir, 'out', 'pgo'))
            sibling = os.path.realpath(os.path.join(tmpdir, 'out', 'pgo2'))
            os.makedirs(builddir)

            chrome = _make_fake_proc(100, os.path.join(builddir, 'chrome'))
            nested = _make_fake_proc(
                101, os.path.join(builddir, 'sub', 'helper')
            )
            sibling_proc = _make_fake_proc(102, os.path.join(sibling, 'chrome'))
            none_exe = _make_fake_proc(103, None)

            with mock.patch.object(
                psutil,
                'process_iter',
                autospec=True,
                return_value=[chrome, nested, sibling_proc, none_exe],
            ):
                found = generate_profile._find_builddir_processes(builddir)

            self.assertEqual([p.pid for p in found], [100, 101])


class WaitForBuilddirProcessesTest(unittest.TestCase):
    def test_returns_immediately_when_no_processes(self):
        with (
            mock.patch.object(
                generate_profile,
                '_find_builddir_processes',
                autospec=True,
                return_value=[],
            ) as find_mock,
            mock.patch.object(
                generate_profile, 'time', autospec=True
            ) as time_mock,
        ):
            time_mock.time.side_effect = [0.0, 0.0]
            generate_profile._wait_for_builddir_processes(
                '/tmp/out', max_wait_seconds=30
            )

        self.assertEqual(find_mock.call_count, 1)
        time_mock.sleep.assert_not_called()

    def test_waits_for_processes_to_exit_cleanly(self):
        proc = _make_fake_proc(200, '/tmp/out/chrome')
        with (
            mock.patch.object(
                generate_profile,
                '_find_builddir_processes',
                autospec=True,
                side_effect=[[proc], []],
            ),
            mock.patch.object(
                generate_profile, 'time', autospec=True
            ) as time_mock,
        ):
            time_mock.time.side_effect = [0.0, 0.0, 1.0]
            generate_profile._wait_for_builddir_processes(
                '/tmp/out', max_wait_seconds=30
            )

        time_mock.sleep.assert_called_once_with(1)

    def test_logs_warning_after_timeout(self):
        proc1 = _make_fake_proc(201, '/tmp/out/chrome')
        proc2 = _make_fake_proc(202, '/tmp/out/chrome')
        with (
            mock.patch.object(
                generate_profile,
                '_find_builddir_processes',
                autospec=True,
                return_value=[proc1, proc2],
            ),
            mock.patch.object(
                generate_profile, 'time', autospec=True
            ) as time_mock,
            self.assertLogs(generate_profile._LOGGER, level='WARNING') as logs,
        ):
            time_mock.time.side_effect = [0.0, 0.0, 31.0]
            generate_profile._wait_for_builddir_processes(
                '/tmp/out', max_wait_seconds=30
            )

        self.assertTrue(any('Timed out waiting' in msg for msg in logs.output))
        proc1.kill.assert_not_called()
        proc2.kill.assert_not_called()


class RunBenchmarkTest(unittest.TestCase):
    def test_does_not_wait_on_subprocess_failure(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            args = _make_cli_args(tmpdir)
            benchmark = generate_profile.Benchmark(
                'system_health', ['system_health.common_desktop']
            )
            with (
                mock.patch.object(generate_profile.sys, 'platform', 'linux'),
                mock.patch.object(
                    generate_profile.subprocess,
                    'run',
                    autospec=True,
                    side_effect=subprocess.CalledProcessError(1, ['cmd']),
                ),
                mock.patch.object(
                    generate_profile,
                    '_wait_for_builddir_processes',
                    autospec=True,
                ) as wait_mock,
            ):
                with self.assertRaises(subprocess.CalledProcessError):
                    generate_profile.run_benchmark(benchmark, args)

            wait_mock.assert_not_called()

    def test_waits_after_subprocess_success(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            args = _make_cli_args(tmpdir)
            benchmark = generate_profile.Benchmark(
                'system_health', ['system_health.common_desktop']
            )
            with (
                mock.patch.object(generate_profile.sys, 'platform', 'linux'),
                mock.patch.object(
                    generate_profile.subprocess, 'run', autospec=True
                ),
                mock.patch.object(
                    generate_profile,
                    '_wait_for_builddir_processes',
                    autospec=True,
                ) as wait_mock,
            ):
                generate_profile.run_benchmark(benchmark, args)

            wait_mock.assert_called_once_with(
                args.builddir, max_wait_seconds=30
            )


if __name__ == '__main__':
    unittest.main()
