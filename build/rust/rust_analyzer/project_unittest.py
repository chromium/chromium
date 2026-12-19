#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest

sys.path.append(os.path.dirname(__file__))
import project
import unittest_utils

# Directories relative to `//`.
_VENDORED_CRATES_DIR = 'third_party/rust/chromium_crates_io/vendor'
_TOOLCHAIN_DIR = 'third_party/rust-toolchain'
_STD_DIR = _TOOLCHAIN_DIR + '/lib/rustlib/src/rust/library'


class ProjectTestCase(unittest_utils.CheckoutTestCase):
    """Helpers for making up crates the way GN describes them."""

    def make_crate(self, label, crate_root, deps=(), exists=True):
        """Return GN's description of a crate. `crate_root` is relative to
        `//`, and `deps` are (position in the crate list, name) pairs. Creates
        an empty root file on disk unless `exists` is false."""
        crate_root = os.path.join(self.src, *crate_root.split('/'))
        if exists:
            unittest_utils.write_file(crate_root)
        target_dir, _, target_name = label[2:].partition(':')
        return {
            'root_module': crate_root,
            'label': label,
            'source': {
                'include_dirs': [os.path.dirname(crate_root) + os.sep],
                'exclude_dirs': [],
            },
            'target': 'x86_64-unknown-linux-gnu',
            'deps': [{'crate': crate, 'name': name} for crate, name in deps],
            'edition': '2021',
            'cfg': ['test', 'debug_assertions'],
            'env': {'OUT_DIR': f'gen/{target_dir}/{target_name}'},
        }

    def make_rust_project(self, crates):
        # GN writes these paths with `..` in them.
        toolchain = self.out + '/../../' + _TOOLCHAIN_DIR
        return {
            'sysroot': toolchain,
            'sysroot_src': self.out + '/../../' + _STD_DIR,
            'crates': crates,
        }

    def fix_up(self, crates):
        """Return the fixed-up version of a project with `crates`."""
        return project.fix_up_rust_project(
            self.make_rust_project(crates),
            self.out,
            self.src,
            self.paths.stamp_file,
            self.paths.cfg_cache_file,
        )

    def write_rust_project(self, crates):
        unittest_utils.write_file(
            os.path.join(self.out, 'rust-project.json'),
            json.dumps(self.make_rust_project(crates)),
        )


class OutDirTest(ProjectTestCase):
    def test_records_out_dir(self):
        # Not a build directory, since it has no `args.gn`.
        typo = os.path.join(self.src, 'out', 'Typo')
        with self.assertRaisesRegex(project.UserError, 'gn gen'):
            project.record_out_dir(self.paths, typo)
        with self.assertRaisesRegex(project.UserError, 'refresh.py'):
            project.get_last_out_dir(self.paths)

        out_dir_name = project.record_out_dir(self.paths, self.out + os.sep)
        self.assertEqual(out_dir_name, 'out/Default')
        self.assertEqual(project.get_last_out_dir(self.paths), 'out/Default')
        self.assertEqual(self.paths.resolve_out_dir(out_dir_name), self.out)

        # Outside the checkout, the name is an absolute path.
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        elsewhere = os.path.realpath(tmp.name)
        unittest_utils.write_file(os.path.join(elsewhere, 'args.gn'))
        out_dir_name = project.record_out_dir(self.paths, elsewhere)
        self.assertEqual(out_dir_name, elsewhere)
        self.assertEqual(self.paths.resolve_out_dir(out_dir_name), elsewhere)

    @unittest.skipIf(sys.platform == 'win32', 'needs symlinks')
    def test_resolves_symlink_on_every_use(self):
        """Ensure that links like `out/current_link` can be pointed elsewhere
        on subsequent runs."""
        other = os.path.join(self.src, 'out', 'Other')
        unittest_utils.write_file(os.path.join(other, 'args.gn'))
        link = os.path.join(self.src, 'out', 'current_link')

        os.symlink('Default', link)
        out_dir_name = project.record_out_dir(self.paths, link)
        self.assertEqual(out_dir_name, 'out/current_link')
        self.assertEqual(self.paths.resolve_out_dir(out_dir_name), self.out)
        os.remove(link)

        os.symlink('Other', link)
        self.assertEqual(self.paths.resolve_out_dir(out_dir_name), other)


class FixUpRustProjectTest(ProjectTestCase):
    def test_describes_standard_library_separately(self):
        """GN lists the standard library's crates with the others, once per
        toolchain. The default toolchain's copy should end up in
        `sysroot_project`."""
        core_rs = _STD_DIR + '/core/src/lib.rs'
        std_rs = _STD_DIR + '/std/src/lib.rs'
        crates = [
            # A host toolchain's copy, which GN can list first.
            self.make_crate('//build/rust/std/rules:core', core_rs),
            self.make_crate(
                '//build/rust/std/rules:std', std_rs, [(0, 'core')]
            ),
            self.make_crate('//a:a', 'a/lib.rs', [(0, 'core'), (1, 'std')]),
            # The default toolchain's copy.
            self.make_crate('//build/rust/std/rules:core', core_rs),
            self.make_crate(
                '//build/rust/std/rules:std', std_rs, [(3, 'core')]
            ),
            self.make_crate(
                '//b:b', 'b/lib.rs', [(3, 'core'), (4, 'std'), (2, 'a')]
            ),
        ]
        # Non-default toolchains build into `<toolchain name>/gen/...`.
        for crate in crates[:3]:
            crate['env']['OUT_DIR'] = 'clang_x64/' + crate['env']['OUT_DIR']
        for crate in crates[3:]:
            crate['target'] = 'aarch64-apple-darwin'
        for crate in crates:
            # Only the last two can affect which cfgs are set.
            crate['compiler_args'] = [
                '--edition=2021',
                '-Cmetadata=' + crate['label'],
                '--target=' + crate['target'],
                '-Cpanic=abort',
            ]

        commands = []

        def fake_run(command, **_kwargs):
            commands.append(command)
            return subprocess.CompletedProcess(
                command, 0, 'panic="abort"\nunix\n', ''
            )

        self.replace(project.subprocess, 'run', fake_run)
        sysroot = os.path.join(self.src, *_TOOLCHAIN_DIR.split('/'))
        rustc = os.path.join(
            sysroot, 'bin', 'rustc.exe' if sys.platform == 'win32' else 'rustc'
        )
        unittest_utils.write_file(rustc)
        fixed_up_rust_project = self.fix_up(crates)
        # The answers are cached, so `rustc` doesn't run again.
        self.assertEqual(self.fix_up(crates), fixed_up_rust_project)
        # It was asked once for each distinct set of flags.
        targets = ('x86_64-unknown-linux-gnu', 'aarch64-apple-darwin')
        self.assertCountEqual(
            commands,
            [
                [rustc, '--print', 'cfg', '--target=' + target, '-Cpanic=abort']
                for target in targets
            ],
        )

        # The paths don't have GN's `..` in them any more.
        self.assertEqual(fixed_up_rust_project['sysroot'], sysroot)
        self.assertEqual(
            fixed_up_rust_project['sysroot_src'],
            os.path.join(self.src, *_STD_DIR.split('/')),
        )

        std_crates = fixed_up_rust_project['sysroot_project']['crates']
        self.assertEqual(
            [crate['display_name'] for crate in std_crates], ['core', 'std']
        )
        self.assertEqual(std_crates[1]['deps'], [{'crate': 0, 'name': 'core'}])
        self.assertEqual(std_crates[1]['target'], 'aarch64-apple-darwin')
        # The cfgs that the compiler sets are shared by crates with the same
        # flags. The standard library has its own copy of the groups.
        cfg_groups = {
            f'--target={target} -Cpanic=abort': ['panic="abort"', 'unix']
            for target in targets
        }
        self.assertEqual(fixed_up_rust_project['cfg_groups'], cfg_groups)
        self.assertEqual(
            fixed_up_rust_project['sysroot_project']['cfg_groups'], cfg_groups
        )
        self.assertEqual(
            std_crates[1]['cfg_groups'],
            ['--target=aarch64-apple-darwin -Cpanic=abort'],
        )

        regular_crates = fixed_up_rust_project['crates']
        self.assertEqual(
            [crate['label'] for crate in regular_crates], ['//a:a', '//b:b']
        )
        self.assertEqual(regular_crates[0]['deps'], [])
        self.assertEqual(regular_crates[1]['deps'], [{'crate': 0, 'name': 'a'}])
        self.assertEqual(
            regular_crates[0]['cfg_groups'],
            ['--target=x86_64-unknown-linux-gnu -Cpanic=abort'],
        )

    def test_marks_workspace_members(self):
        members = [
            self.make_crate('//base:base', 'base/lib.rs'),
            # Generated code and other third-party code count as ours.
            self.make_crate('//base:bindings', 'out/Default/gen/base/b.rs'),
            self.make_crate(
                '//third_party/boringssl:bssl_sys',
                'third_party/boringssl/src/rust/bssl-sys/src/lib.rs',
            ),
        ]
        non_members = [
            self.make_crate(
                '//third_party/rust/serde/v1:lib',
                _VENDORED_CRATES_DIR + '/serde-v1/src/lib.rs',
            ),
            self.make_crate(
                '//build/rust/crubit:cpp_std',
                _TOOLCHAIN_DIR + '/lib/third_party/crubit/support/cpp_std.rs',
            ),
        ]
        fixed_up_crates = self.fix_up(members + non_members)['crates']
        for crate in fixed_up_crates[: len(members)]:
            self.assertTrue(crate['is_workspace_member'], crate['label'])
            self.assertEqual(
                crate['build'],
                {
                    'label': crate['label'],
                    'build_file': self.paths.stamp_file,
                    'target_kind': 'lib',
                },
            )
            self.assertEqual(crate['cfg'], ['test', 'debug_assertions'])
        for crate in fixed_up_crates[len(members) :]:
            self.assertFalse(crate['is_workspace_member'], crate['label'])
            self.assertNotIn('build', crate)
            self.assertEqual(crate['cfg'], ['debug_assertions'])

    def test_makes_generated_code_usable(self):
        # This crate includes generated code from its `OUT_DIR`.
        includes = self.make_crate('//a:a', 'a/lib.rs')
        source_dir = os.path.join(self.src, 'a') + os.sep
        gen_dir = os.path.join(self.out, 'gen', 'a', 'a')
        # For this one, GN lists `OUT_DIR` as an include directory already.
        listed = self.make_crate('//b:b', 'b/lib.rs')
        listed_source_dir = os.path.join(self.src, 'b') + os.sep
        listed_gen_dir = os.path.join(self.out, 'gen', 'b', 'b')
        listed['source']['include_dirs'].append(listed_gen_dir + os.sep)

        # Neither `OUT_DIR` is an include directory until it exists.
        fixed_up_crates = self.fix_up([includes, listed])['crates']
        self.assertEqual(fixed_up_crates[0]['env']['OUT_DIR'], gen_dir)
        self.assertEqual(
            fixed_up_crates[0]['source']['include_dirs'], [source_dir]
        )
        self.assertEqual(
            fixed_up_crates[1]['source']['include_dirs'], [listed_source_dir]
        )

        # Once a build creates them, each one is listed (but only once).
        unittest_utils.write_file(os.path.join(gen_dir, 'bindgen.rs'))
        unittest_utils.write_file(os.path.join(listed_gen_dir, 'bindgen.rs'))
        fixed_up_crates = self.fix_up([includes, listed])['crates']
        self.assertEqual(
            fixed_up_crates[0]['source']['include_dirs'],
            [source_dir, gen_dir + os.sep],
        )
        self.assertEqual(
            fixed_up_crates[1]['source']['include_dirs'],
            [listed_source_dir, listed_gen_dir + os.sep],
        )

    def test_drops_crates_with_missing_root_module(self):
        """rust-analyzer skips live diagnostics for the whole workspace if any
        crate's root file is missing from disk."""
        missing = self.make_crate(
            '//gen:missing', 'out/Default/gen/missing/lib.rs', exists=False
        )
        crate_a = self.make_crate('//a:a', 'a/lib.rs')
        crate_b = self.make_crate(
            '//b:b', 'b/lib.rs', [(0, 'missing'), (1, 'a')]
        )
        crates = [missing, crate_a, crate_b]
        for i, crate in enumerate(crates):
            crate['crate_id'] = i

        fixed_up_crates = self.fix_up(crates)['crates']
        self.assertEqual(
            [crate['label'] for crate in fixed_up_crates], ['//a:a', '//b:b']
        )
        self.assertEqual(
            [crate['crate_id'] for crate in fixed_up_crates], [0, 1]
        )
        self.assertEqual(fixed_up_crates[0]['deps'], [])
        self.assertEqual(
            fixed_up_crates[1]['deps'], [{'crate': 0, 'name': 'a'}]
        )

        # Once a build creates the root file, the crate comes back with its
        # dependency edge intact.
        unittest_utils.write_file(missing['root_module'])
        fixed_up_crates = self.fix_up(crates)['crates']
        self.assertEqual(
            [crate['label'] for crate in fixed_up_crates],
            ['//gen:missing', '//a:a', '//b:b'],
        )
        self.assertEqual(
            [crate['crate_id'] for crate in fixed_up_crates], [0, 1, 2]
        )
        self.assertEqual(
            fixed_up_crates[2]['deps'],
            [{'crate': 0, 'name': 'missing'}, {'crate': 1, 'name': 'a'}],
        )


class SyncRustAnalyzerTest(ProjectTestCase):
    def test_rewrites_stamp_file_only_when_project_changes(self):
        """The stamp file also has to stay the same file, since rust-analyzer
        watches the file itself rather than its name."""
        self.write_rust_project([self.make_crate('//a:a', 'a/lib.rs')])
        project.sync_rust_analyzer(self.paths, 'out/Default')
        old_stamp = project.read_stamp_file(self.paths)
        inode = os.stat(self.paths.stamp_file).st_ino
        # An old mtime lets us tell if the file gets written again.
        os.utime(self.paths.stamp_file, (1000, 1000))

        # A different interpreter doesn't count as a change.
        self.replace(project.sys, 'executable', 'another-python')
        project.sync_rust_analyzer(self.paths, 'out/Default')
        self.assertEqual(os.stat(self.paths.stamp_file).st_mtime, 1000)

        self.write_rust_project([self.make_crate('//b:b', 'b/lib.rs')])
        project.sync_rust_analyzer(self.paths, 'out/Default')
        self.assertNotEqual(project.read_stamp_file(self.paths), old_stamp)
        self.assertEqual(os.stat(self.paths.stamp_file).st_ino, inode)


class MainTest(ProjectTestCase):
    def test_prints_project(self):
        project.record_out_dir(self.paths, self.out)
        self.write_rust_project([self.make_crate('//a:a', 'a/lib.rs')])
        exit_code, output = self.run_main(project.main)
        self.assertEqual(exit_code, 0)
        message = json.loads(output)
        self.assertEqual(message['kind'], 'finished')
        self.assertEqual(message['buildfile'], self.paths.stamp_file)
        crates = message['project']['crates']
        self.assertEqual([crate['label'] for crate in crates], ['//a:a'])
        # check.py is next to this file.
        check_py = os.path.join(
            os.path.dirname(os.path.realpath(__file__)), 'check.py'
        )
        self.assertEqual(
            message['project']['runnables'],
            [
                {
                    'kind': 'flycheck',
                    'program': sys.executable,
                    'args': [check_py, '{label}', '{saved_file}'],
                    'cwd': self.src,
                }
            ],
        )

    def test_prints_error_that_says_what_to_do(self):
        """The error has to say to restart, since rust-analyzer won't retry."""
        project.record_out_dir(self.paths, self.out)
        exit_code, output = self.run_main(project.main)
        self.assertEqual(exit_code, 1)
        message = json.loads(output)
        self.assertEqual(message['kind'], 'error')
        self.assertRegex(
            message['error'],
            '12-refresh_rust_analyzer.*refresh.py.*Then restart rust-analyzer',
        )
        self.assertIsNone(project.read_stamp_file(self.paths))

    def test_prints_error_before_failing_unexpectedly(self):
        """Without a reply, rust-analyzer would wait forever."""

        def fail(paths):
            raise RuntimeError('something unexpected')

        self.replace(project, 'get_last_out_dir', fail)
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            with self.assertRaises(RuntimeError):
                project.main()
        message = json.loads(output.getvalue())
        self.assertEqual(message['kind'], 'error')
        self.assertIn('something unexpected', message['error'])


if __name__ == '__main__':
    unittest.main()
