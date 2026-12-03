#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Tests for tombstones."""

import unittest
from unittest import mock

# Imported before devil so devil_chromium initializes sys.path.
import tombstones

from devil.android import device_errors


class TombstonesTest(unittest.TestCase):
    def test_ClearAllTombstones_deviceUnreachable(self):
        device = mock.MagicMock()
        device.PathExists.side_effect = device_errors.DeviceUnreachableError(
            'device offline'
        )
        with self.assertRaises(device_errors.DeviceUnreachableError):
            tombstones.ClearAllTombstones(device)

    def test_ResolveTombstones_deviceUnreachable(self):
        device = mock.MagicMock()
        device.PathExists.side_effect = device_errors.DeviceUnreachableError(
            'device offline'
        )
        resolved = tombstones.ResolveTombstones(
            device,
            resolve_all_tombstones=False,
            include_stack_symbols=False,
            wipe_tombstones=False,
            tombstone_symbolizer=mock.MagicMock(),
        )
        self.assertEqual([], resolved)

    def test_ResolveTombstones_skipsPbAndBenignWrapperInitSigsys(self):
        device = mock.MagicMock()
        device.product_cpu_abi = 'arm64-v8a'
        device.PathExists.return_value = True
        device.StatDirectory.return_value = [
            {'filename': 'tombstone_00', 'st_mtime': 100},
            {'filename': 'tombstone_00.pb', 'st_mtime': 100},
            {'filename': 'tombstone_01', 'st_mtime': 200},
            {'filename': 'tombstone_01.pb', 'st_mtime': 200},
        ]
        device.RunShellCommand.return_value = ['Mon Nov 30 23:06:37 UTC 2026']
        wrapper_init_sigsys = '\n'.join(
            [
                'pid: 13634, tid: 13634, name: main  '
                '>>> org.chromium.chrome <<<',
                'signal 31 (SIGSYS), code 1 (SYS_SECCOMP), fault addr --------',
                '  #00 pc 00000000000fe6a8  '
                '/apex/com.android.runtime/lib64/bionic/hwasan/libc.so '
                '(setgid+8)',
                '  #05 pc 0000000000431bb2  /system/framework/framework.jar '
                '(com.android.internal.content.om.OverlayConfig.'
                'createImmutableFrameworkIdmapsInZygote+98)',
                '  #22 pc 000000000052ebfa  /system/framework/framework.jar '
                '(com.android.internal.os.WrapperInit.main+150)',
            ]
        )
        real_crash = '\n'.join(
            [
                'pid: 14000, tid: 14000, name: main  '
                '>>> org.chromium.chrome <<<',
                'signal 11 (SIGSEGV), code 1 (SEGV_MAPERR), fault addr 0x0',
                '  #00 pc 0000000000012345  /data/app/libchrome.so',
            ]
        )
        data_by_file = {
            '/data/tombstones/tombstone_01': wrapper_init_sigsys,
            '/data/tombstones/tombstone_00': real_crash,
        }

        def _fake_shell(cmd, **_kwargs):
            if cmd[0] == 'date':
                return ['Mon Nov 30 23:06:37 UTC 2026']
            if cmd[0] == 'head':
                return data_by_file[cmd[-1]].splitlines()
            return []

        device.RunShellCommand.side_effect = _fake_shell
        device.ReadFile.side_effect = lambda path, as_root=True: data_by_file[
            path
        ]
        symbolizer = mock.MagicMock()
        symbolizer.ExtractAndResolveNativeStackTraces.return_value = [
            'SYMBOLIZED_REAL_CRASH'
        ]

        resolved = tombstones.ResolveTombstones(
            device,
            resolve_all_tombstones=True,
            include_stack_symbols=False,
            wipe_tombstones=True,
            tombstone_symbolizer=symbolizer,
        )

        # Binary .pb files must never be inspected or read; benign tombstones
        # are skipped via head without pulling the full file via ReadFile.
        head_paths = [
            c.args[0][-1]
            for c in device.RunShellCommand.call_args_list
            if c.args[0][0] == 'head'
        ]
        self.assertEqual(
            ['/data/tombstones/tombstone_01', '/data/tombstones/tombstone_00'],
            head_paths,
        )
        read_paths = [c.args[0] for c in device.ReadFile.call_args_list]
        self.assertEqual(['/data/tombstones/tombstone_00'], read_paths)
        # Only the real crash should be sent to the symbolizer.
        symbolizer.ExtractAndResolveNativeStackTraces.assert_called_once_with(
            real_crash.splitlines(), 'arm64-v8a', False
        )
        self.assertIn('SYMBOLIZED_REAL_CRASH', resolved)
        # All 4 files (including .pb) must still be wiped.
        rm_cmds = [
            c.args[0]
            for c in device.RunShellCommand.call_args_list
            if c.args[0][0] == 'rm'
        ]
        self.assertEqual(4, len(rm_cmds))

    def test_ResolveTombstones_nonWrapperInitSigsysIsStillSymbolized(self):
        device = mock.MagicMock()
        device.product_cpu_abi = 'arm64-v8a'
        device.PathExists.return_value = True
        device.StatDirectory.return_value = [
            {'filename': 'tombstone_00', 'st_mtime': 100},
        ]
        device.RunShellCommand.return_value = ['Mon Nov 30 23:06:37 UTC 2026']
        sandbox_sigsys = '\n'.join(
            [
                'pid: 14001, tid: 14001, name: renderer  '
                '>>> org.chromium.chrome:sandboxed_process0 <<<',
                'signal 31 (SIGSYS), code 1 (SYS_SECCOMP), fault addr --------',
                '  #00 pc 0000000000012345  /data/app/libchrome.so '
                '(sandbox::Trap)',
            ]
        )
        device.RunShellCommand.side_effect = lambda cmd, **_kwargs: (
            ['Mon Nov 30 23:06:37 UTC 2026']
            if cmd[0] == 'date'
            else sandbox_sigsys.splitlines()
        )
        device.ReadFile.return_value = sandbox_sigsys
        symbolizer = mock.MagicMock()
        symbolizer.ExtractAndResolveNativeStackTraces.return_value = [
            'SYMBOLIZED_SANDBOX_SIGSYS'
        ]

        resolved = tombstones.ResolveTombstones(
            device,
            resolve_all_tombstones=True,
            include_stack_symbols=False,
            wipe_tombstones=False,
            tombstone_symbolizer=symbolizer,
        )

        symbolizer.ExtractAndResolveNativeStackTraces.assert_called_once()
        self.assertIn('SYMBOLIZED_SANDBOX_SIGSYS', resolved)

    def test_ResolveTombstones_newestOnlyFallsBackPastBenignWrapperInit(self):
        device = mock.MagicMock()
        device.product_cpu_abi = 'arm64-v8a'
        device.PathExists.return_value = True
        device.StatDirectory.return_value = [
            {'filename': 'tombstone_00', 'st_mtime': 100},
            {'filename': 'tombstone_01', 'st_mtime': 200},
            {'filename': 'tombstone_02', 'st_mtime': 300},
        ]
        device.RunShellCommand.return_value = ['Mon Nov 30 23:06:37 UTC 2026']
        wrapper_init_sigsys = '\n'.join(
            [
                'signal 31 (SIGSYS), code 1 (SYS_SECCOMP), fault addr --------',
                '  #05 pc 00431bb2 /system/framework/framework.jar '
                '(com.android.internal.content.om.OverlayConfig.'
                'createImmutableFrameworkIdmapsInZygote+98)',
                '  #22 pc 0052ebfa /system/framework/framework.jar '
                '(com.android.internal.os.WrapperInit.main+150)',
            ]
        )
        newer_real_crash = '\n'.join(
            [
                'signal 11 (SIGSEGV), code 1 (SEGV_MAPERR), fault addr 0x1',
                '  #00 pc 0000000000012345  /data/app/libchrome.so',
            ]
        )
        older_real_crash = '\n'.join(
            [
                'signal 11 (SIGSEGV), code 1 (SEGV_MAPERR), fault addr 0x2',
                '  #00 pc 0000000000067890  /data/app/libchrome.so',
            ]
        )
        data_by_file = {
            '/data/tombstones/tombstone_02': wrapper_init_sigsys,
            '/data/tombstones/tombstone_01': newer_real_crash,
            '/data/tombstones/tombstone_00': older_real_crash,
        }

        def _fake_shell(cmd, **_kwargs):
            if cmd[0] == 'date':
                return ['Mon Nov 30 23:06:37 UTC 2026']
            if cmd[0] == 'head':
                return data_by_file[cmd[-1]].splitlines()
            return []

        device.RunShellCommand.side_effect = _fake_shell
        device.ReadFile.side_effect = lambda path, as_root=True: data_by_file[
            path
        ]
        symbolizer = mock.MagicMock()
        symbolizer.ExtractAndResolveNativeStackTraces.return_value = [
            'SYMBOLIZED_NEWER_REAL_CRASH'
        ]

        resolved = tombstones.ResolveTombstones(
            device,
            resolve_all_tombstones=False,
            include_stack_symbols=False,
            wipe_tombstones=False,
            tombstone_symbolizer=symbolizer,
        )

        # Should skip newest benign tombstone_02 via head without ReadFile,
        # resolve tombstone_01, and stop without inspecting older tombstone_00.
        head_paths = [
            c.args[0][-1]
            for c in device.RunShellCommand.call_args_list
            if c.args[0][0] == 'head'
        ]
        self.assertEqual(
            ['/data/tombstones/tombstone_02', '/data/tombstones/tombstone_01'],
            head_paths,
        )
        read_paths = [c.args[0] for c in device.ReadFile.call_args_list]
        self.assertEqual(['/data/tombstones/tombstone_01'], read_paths)
        symbolizer.ExtractAndResolveNativeStackTraces.assert_called_once_with(
            newer_real_crash.splitlines(), 'arm64-v8a', False
        )
        self.assertIn('SYMBOLIZED_NEWER_REAL_CRASH', resolved)


if __name__ == '__main__':
    # Suppress logging messages.
    unittest.main(buffer=True)
