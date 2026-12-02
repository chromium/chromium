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

    def test_ignores_relative_paths_matching_cwd(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            builddir = os.path.realpath(os.path.join(tmpdir, 'out', 'pgo'))
            os.makedirs(builddir)

            # Kernel-backed Windows processes return bare relative names that
            # must not resolve against cwd == builddir.
            registry = _make_fake_proc(124, 'Registry')
            mem_comp = _make_fake_proc(1752, 'MemCompression')

            old_cwd = os.getcwd()
            try:
                os.chdir(builddir)
                with mock.patch.object(
                    psutil,
                    'process_iter',
                    return_value=[registry, mem_comp],
                ):
                    found = generate_profile._find_builddir_processes(builddir)
            finally:
                os.chdir(old_cwd)

            self.assertEqual(found, [])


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


class TryKillProcessesTest(unittest.TestCase):
    def test_returns_immediately_when_no_processes(self):
        with mock.patch.object(psutil, 'wait_procs') as wait_mock:
            generate_profile._try_kill_processes([], max_wait_seconds=30)

        wait_mock.assert_not_called()

    def test_kills_processes_and_waits(self):
        proc1 = _make_fake_proc(201, '/tmp/out/chrome')
        proc2 = _make_fake_proc(202, '/tmp/out/chrome')
        with mock.patch.object(
            psutil, 'wait_procs', return_value=([proc1, proc2], [])
        ) as wait_mock:
            generate_profile._try_kill_processes(
                [proc1, proc2], max_wait_seconds=30
            )

        proc1.kill.assert_called_once()
        proc2.kill.assert_called_once()
        wait_mock.assert_called_once_with([proc1, proc2], timeout=30)

    def test_logs_when_processes_survive_kill_timeout(self):
        proc = _make_fake_proc(206, '/tmp/out/chrome')
        with (
            mock.patch.object(psutil, 'wait_procs', return_value=([], [proc])),
            self.assertLogs(generate_profile._LOGGER, level='WARNING') as logs,
        ):
            generate_profile._try_kill_processes([proc], max_wait_seconds=30)

        self.assertTrue(
            any('still alive' in msg and '206' in msg for msg in logs.output)
        )

    def test_skips_already_exited_processes(self):
        gone = _make_fake_proc(207, '/tmp/out/chrome')
        gone.kill.side_effect = psutil.NoSuchProcess(207)
        running = _make_fake_proc(208, '/tmp/out/chrome')
        with mock.patch.object(
            psutil, 'wait_procs', autospec=True, return_value=([running], [])
        ) as wait_mock:
            generate_profile._try_kill_processes(
                [gone, running], max_wait_seconds=30
            )

        wait_mock.assert_called_once_with([running], timeout=30)

    def test_does_not_wait_when_all_processes_already_exited(self):
        gone = _make_fake_proc(209, '/tmp/out/chrome')
        gone.kill.side_effect = psutil.NoSuchProcess(209)
        with mock.patch.object(
            psutil, 'wait_procs', autospec=True
        ) as wait_mock:
            generate_profile._try_kill_processes([gone], max_wait_seconds=30)

        wait_mock.assert_not_called()


class RunBenchmarkTest(unittest.TestCase):
    def test_does_not_wait_on_subprocess_failure(self):
        proc = _make_fake_proc(203, '/tmp/out/chrome')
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
                    '_find_builddir_processes',
                    return_value=[proc],
                ),
                mock.patch.object(
                    generate_profile,
                    '_wait_for_builddir_processes',
                    autospec=True,
                ) as wait_mock,
                mock.patch.object(
                    generate_profile, '_try_kill_processes'
                ) as kill_mock,
            ):
                with self.assertRaises(subprocess.CalledProcessError):
                    generate_profile.run_benchmark(benchmark, args)

            wait_mock.assert_not_called()
            kill_mock.assert_called_once_with([proc], max_wait_seconds=30)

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
                    '_find_builddir_processes',
                    return_value=[],
                ),
                mock.patch.object(
                    generate_profile,
                    '_wait_for_builddir_processes',
                    autospec=True,
                ) as wait_mock,
                mock.patch.object(
                    generate_profile, '_try_kill_processes'
                ) as kill_mock,
            ):
                generate_profile.run_benchmark(benchmark, args)

            wait_mock.assert_called_once_with(
                args.builddir, max_wait_seconds=30
            )
            kill_mock.assert_not_called()

    def test_raises_lingering_processes_error_when_stragglers_remain(self):
        proc = _make_fake_proc(201, '/tmp/out/chrome')
        with tempfile.TemporaryDirectory() as tmpdir:
            args = _make_cli_args(tmpdir)
            benchmark = generate_profile.Benchmark(
                'system_health', ['system_health.common_desktop']
            )
            with (
                mock.patch.object(generate_profile.sys, 'platform', 'linux'),
                mock.patch.object(generate_profile.subprocess, 'run'),
                mock.patch.object(
                    generate_profile,
                    '_find_builddir_processes',
                    return_value=[proc],
                ),
                mock.patch.object(
                    generate_profile, '_wait_for_builddir_processes'
                ) as wait_mock,
                mock.patch.object(
                    generate_profile, '_try_kill_processes'
                ) as kill_mock,
            ):
                with self.assertRaises(
                    generate_profile.LingeringProcessesError
                ):
                    generate_profile.run_benchmark(benchmark, args)

            wait_mock.assert_called_once_with(
                args.builddir, max_wait_seconds=30
            )
            kill_mock.assert_called_once_with([proc], max_wait_seconds=30)


class RunBenchmarkWithRepeatsTest(unittest.TestCase):
    def test_retries_on_lingering_processes_error(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            args = _make_cli_args(tmpdir)
            args.repeats = 2
            benchmark = generate_profile.Benchmark(
                'system_health', ['system_health.common_desktop']
            )
            with mock.patch.object(
                generate_profile,
                'run_benchmark',
                autospec=True,
                side_effect=[
                    generate_profile.LingeringProcessesError('stragglers'),
                    None,
                ],
            ) as run_mock:
                failures = generate_profile.run_benchmark_with_repeats(
                    benchmark, args
                )

        self.assertEqual(failures, 1)
        self.assertEqual(run_mock.call_count, 2)


if __name__ == '__main__':
    unittest.main()
