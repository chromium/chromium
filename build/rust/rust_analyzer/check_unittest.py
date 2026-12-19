#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Tests for check.py. These never run the compiler; they replace it with a
fake which records the command and prints whatever the test tells it to."""

import json
import os
import subprocess
import sys
import unittest

sys.path.append(os.path.dirname(__file__))
import check
import project
import unittest_utils


def _make_diagnostic(message, file_name=None, code=None, level='error'):
    """Return a diagnostic in the compiler's JSON format. It points at
    `file_name`, if that's given."""
    spans = []
    if file_name:
        spans = [{'file_name': file_name, 'line_start': 3, 'expansion': None}]
    return {
        '$message_type': 'diagnostic',
        'message': message,
        'code': {'code': code, 'explanation': None} if code else None,
        'level': level,
        'spans': spans,
        'children': [],
        'rendered': f'{level}: {message}\n',
    }


class CheckTestCase(unittest_utils.CheckoutTestCase):
    """Sets up a crate (`//app:app`) that's been built in the fake build
    directory, and replaces `subprocess.run` with `fake_run`, which records
    the command instead of running the compiler."""

    def setUp(self):
        super().setUp()
        project.record_out_dir(self.paths, self.out)
        self.sysroot = os.path.join(self.src, 'third_party', 'rust-toolchain')
        self.crate_root = os.path.join(self.src, 'app', 'lib.rs')
        unittest_utils.write_file(self.crate_root)
        crate = {'label': '//app:app', 'root_module': self.crate_root}
        unittest_utils.write_file(
            os.path.join(self.out, 'rust-project.json'),
            json.dumps({'sysroot': self.sysroot, 'crates': [crate]}),
        )
        # Relative to the build directory.
        self.flags_file = os.path.join('obj', 'app', 'app.rustflags.json')
        self.write_build_files()

        # What the fake compiler does. Dicts in the output are printed as
        # JSON, like diagnostics. The dep-info is written to a file.
        self.compiler_exit_code = 0
        self.compiler_output = []
        self.compiler_dep_info = None
        # Recorded by `fake_run`.
        self.commands = []
        self.compiler_env = None
        self.compiler_working_dir = None
        self.compiler_scratch_files = None
        self.replace(check.subprocess, 'run', self.fake_run)

    def write_build_files(self, toolchain_dir='', runs_clippy=True):
        """Write what GN and a build leave behind for `//app:app`. The
        default toolchain has no `toolchain_dir`."""
        obj_dir = os.path.join(self.out, toolchain_dir, 'obj', 'app')
        flags = {
            'rustenv': {'OUT_DIR': 'gen/app/app'},
            # `@file` makes the compiler read more flags from that file.
            'rustflags': ['../../app/lib.rs', '@obj/app/app.rsp.rust'],
        }
        unittest_utils.write_file(
            os.path.join(obj_dir, 'app.rustflags.json'), json.dumps(flags)
        )
        # GN lists the Clippy step as a validation, after `|@`.
        build_line = 'build obj/app/libapp.rlib: rust_rlib ../../app/lib.rs'
        if runs_clippy:
            build_line += ' |@ phony/app/app_clippy'
        unittest_utils.write_file(
            os.path.join(obj_dir, 'app.ninja'),
            f'crate_name = app\n\n{build_line}\n',
        )

    def fake_run(self, command, **kwargs):
        """Stands in for `subprocess.run`."""
        self.commands.append(command)
        self.compiler_env = kwargs['env']
        self.compiler_working_dir = os.getcwd()
        scratch_dir = command[command.index('--out-dir') + 1]
        self.compiler_scratch_files = os.listdir(scratch_dir)
        if self.compiler_dep_info is not None:
            unittest_utils.write_file(
                os.path.join(scratch_dir, 'app.d'), self.compiler_dep_info
            )
        stderr = '\n'.join(
            json.dumps(line) if isinstance(line, dict) else line
            for line in self.compiler_output
        )
        return subprocess.CompletedProcess(
            command, self.compiler_exit_code, '', stderr
        )

    def get_compiler_path(self, name):
        if sys.platform == 'win32':
            name += '.exe'
        return os.path.join(self.sysroot, 'bin', name)

    def run_check(self):
        return check.check(self.paths, '//app:app')


class CheckTest(CheckTestCase):
    def test_finds_flags_file_in_any_toolchain(self):
        """The default toolchain (`obj/`) comes before the others."""
        os.chdir(self.out)
        in_other_toolchain = os.path.join('host_tools', self.flags_file)
        self.write_build_files('host_tools')
        self.assertEqual(check.find_flags_file('//app:app'), self.flags_file)
        os.remove(self.flags_file)
        self.assertEqual(check.find_flags_file('//app:app'), in_other_toolchain)
        os.remove(in_other_toolchain)
        self.assertIsNone(check.find_flags_file('//app:app'))

    def test_runs_compiler_with_flags_from_last_build(self):
        scratch_dir = os.path.join(self.paths.state_dir, 'check')
        # A killed check can leave files behind.
        unittest_utils.write_file(os.path.join(scratch_dir, 'libapp.rmeta'))

        self.assertEqual(self.run_check(), [])
        expected_command = [
            self.get_compiler_path('clippy-driver'),
            # From the last build, relative to the build directory.
            '../../app/lib.rs',
            '@obj/app/app.rsp.rust',
            # Added by us.
            '--emit=metadata,dep-info',
            '--out-dir',
            scratch_dir,
            '--error-format=json',
        ]
        self.assertEqual(self.commands, [expected_command])
        self.assertEqual(self.compiler_working_dir, self.out)
        self.assertEqual(self.compiler_env['OUT_DIR'], 'gen/app/app')
        self.assertEqual(self.compiler_scratch_files, [])
        # A check also tells rust-analyzer if the project has changed.
        self.assertIsNotNone(project.read_stamp_file(self.paths))

        self.write_build_files(runs_clippy=False)
        self.run_check()
        self.assertEqual(self.commands[-1][0], self.get_compiler_path('rustc'))

        # If the project changed, we rewrite the stamp file and skip compiling
        # since the reload will cancel this check anyway.
        old_stamp = project.read_stamp_file(self.paths)
        unittest_utils.write_file(
            os.path.join(self.out, 'rust-project.json'),
            json.dumps({'sysroot': self.sysroot, 'crates': []}),
        )
        commands_before = len(self.commands)
        self.assertEqual(self.run_check(), [])
        self.assertNotEqual(project.read_stamp_file(self.paths), old_stamp)
        self.assertEqual(len(self.commands), commands_before)

    def test_returns_diagnostics_that_point_at_code(self):
        """Paths become absolute; diagnostics without a location are dropped."""
        error = _make_diagnostic('mismatched types', '../../app/lib.rs')
        error['children'] = [
            _make_diagnostic('expected due to this', 'gen/app/bindings.rs')
        ]
        self.compiler_exit_code = 1
        self.compiler_output = [
            error,
            _make_diagnostic('aborting due to 1 previous error'),
        ]
        (diagnostic,) = self.run_check()
        self.assertEqual(diagnostic['message'], 'mismatched types')
        self.assertEqual(diagnostic['spans'][0]['file_name'], self.crate_root)
        self.assertEqual(
            diagnostic['children'][0]['spans'][0]['file_name'],
            os.path.join(self.out, 'gen', 'app', 'bindings.rs'),
        )

    def test_shows_error_in_macro_at_first_location_in_crate(self):
        """See `check._point_into_crate`."""

        def make_span(file_name, byte_start, expanded_from=None):
            """`expanded_from` is (macro name, span of the macro call)."""
            span = {
                'file_name': file_name,
                'byte_start': byte_start,
                'byte_end': byte_start + 1,
                'is_primary': False,
                'label': None,
                'expansion': None,
            }
            if expanded_from:
                macro, call = expanded_from
                span['expansion'] = {'span': call, 'macro_decl_name': macro}
            return span

        # First chain: another crate's macro, used inside a `for` loop in one
        # of this crate's macros, which is called from lib.rs.
        call = make_span('../../app/lib.rs', 50)
        for_loop = make_span('../../app/my macros.rs', 20, ('wrap!', call))
        in_macro = make_span(
            '../../app/my macros.rs',
            30,
            ('desugaring of `for` loop', for_loop),
        )
        in_other_crate = make_span(
            '../../other/lib.rs', 0, ('other::expect_eq!', in_macro)
        )
        # Second chain: a proc macro, whose output is at the call itself.
        proc_macro_call = make_span('../../app/lib.rs', 70)
        generated = make_span(
            '../../app/lib.rs', 70, ('pm::make!', proc_macro_call)
        )
        in_other_crate['is_primary'] = True
        generated['is_primary'] = True
        error = _make_diagnostic('mismatched types')
        error['spans'] = [in_other_crate, generated]
        self.compiler_exit_code = 1
        self.compiler_output = [error]
        # In the compiler's dep-info format.
        self.compiler_dep_info = (
            'libapp.rmeta: ../../app/lib.rs ../../app/my\\ macros.rs\n'
            '\n'
            '../../app/lib.rs:\n'
            '../../app/my\\ macros.rs:\n'
        )

        # Only the `wrap!` call gets a label: not the `for` loop, and not the
        # proc macro call, since that's where the error already is.
        first, second, labeled = self.run_check()[0]['spans']
        self.assertEqual(
            first['file_name'], os.path.join(self.src, 'other', 'lib.rs')
        )
        last_in_chain = first['expansion']['span']
        self.assertEqual(
            last_in_chain['file_name'],
            os.path.join(self.src, 'app', 'my macros.rs'),
        )
        self.assertEqual(last_in_chain['byte_start'], 30)
        self.assertIsNone(last_in_chain['expansion'])
        self.assertIsNone(second['expansion'])
        self.assertEqual(labeled['file_name'], self.crate_root)
        self.assertEqual(labeled['byte_start'], 50)
        self.assertEqual(labeled['label'], 'in this expansion of `wrap!`')
        self.assertFalse(labeled['is_primary'])

    def test_says_how_to_build_crate_that_was_never_built(self):
        os.remove(os.path.join(self.out, self.flags_file))
        # The command is on its own line, so `.` has to match newlines.
        with self.assertRaisesRegex(
            project.UserError,
            '(?s)not been built in out/Default yet.*'
            'autoninja -C out/Default app:app',
        ):
            self.run_check()
        # Proc macro targets are internal, so we point at refresh.py instead.
        with self.assertRaisesRegex(
            project.UserError,
            '(?s)not been built in out/Default yet.*'
            '12-refresh_rust_analyzer.*'
            'python3 build/rust/rust_analyzer/refresh.py out/Default',
        ):
            check.check(self.paths, '//app:app__proc_macro')
        self.assertEqual(self.commands, [])

    def test_says_how_to_build_when_libraries_are_out_of_date(self):
        self.compiler_exit_code = 1
        for code in ('E0460', 'E0514', 'E0786'):
            with self.subTest(code=code):
                self.compiler_output = [
                    _make_diagnostic('an error', '../../app/lib.rs', code)
                ]
                with self.assertRaisesRegex(
                    project.UserError,
                    '(?s)out of date.*autoninja -C out/Default app:app',
                ):
                    self.run_check()

        # This one might be a real mistake, so it's kept, and gets a hint.
        self.compiler_output = [
            _make_diagnostic(
                "can't find crate for `a`", '../../app/lib.rs', 'E0463'
            )
        ]
        (diagnostic,) = self.run_check()
        self.assertEqual(diagnostic['message'], "can't find crate for `a`")
        (hint,) = diagnostic['children']
        self.assertRegex(
            hint['message'],
            '(?s)may be missing or out of date.*'
            'autoninja -C out/Default app:app',
        )

    def test_explains_failure_that_does_not_point_at_code(self):
        self.compiler_exit_code = 1
        self.compiler_output = [
            # A located warning doesn't explain the failure.
            _make_diagnostic(
                'unused variable', '../../app/lib.rs', level='warning'
            ),
            _make_diagnostic('unknown lint', level='warning'),
            _make_diagnostic("couldn't find file `../../app/other.rs`"),
        ]
        with self.assertRaisesRegex(
            project.UserError, "could not be checked: couldn't find file"
        ):
            self.run_check()

        # With no errors at all (e.g. a crash), we quote the first line.
        self.compiler_exit_code = 101
        self.compiler_output = [
            # Not a diagnostic.
            {'$message_type': 'artifact', 'artifact': 'libapp.rmeta'},
            "thread 'rustc' panicked",
        ]
        with self.assertRaisesRegex(
            project.UserError, "could not be checked: thread 'rustc' panicked"
        ):
            self.run_check()


class MainTest(CheckTestCase):
    def run_script(self, saved_file):
        """Run the script as rust-analyzer does when `saved_file` is saved.
        Returns its exit code and the diagnostics it printed."""
        exit_code, output = self.run_main(check.main, '//app:app', saved_file)
        return exit_code, [json.loads(line) for line in output.splitlines()]

    def test_prints_one_diagnostic_per_line(self):
        self.compiler_output = [
            _make_diagnostic('unused variable', '../../app/lib.rs'),
            _make_diagnostic('unused import', '../../app/lib.rs'),
        ]
        exit_code, diagnostics = self.run_script(self.crate_root)
        self.assertEqual(exit_code, 0)
        self.assertEqual(
            [d['message'] for d in diagnostics],
            ['unused variable', 'unused import'],
        )

    def test_prints_warning_on_saved_file_if_check_fails(self):
        os.remove(os.path.join(self.out, self.flags_file))
        saved_file = os.path.join(self.src, 'app', 'helper.rs')
        exit_code, diagnostics = self.run_script(saved_file)
        self.assertEqual(exit_code, 0)
        (warning,) = diagnostics
        self.assertEqual(warning['level'], 'warning')
        self.assertRegex(
            warning['message'], '^No compiler diagnostics: //app:app has not'
        )
        # It covers the whole file, and says how to hide it.
        (span,) = warning['spans']
        self.assertEqual(span['file_name'], saved_file)
        self.assertEqual(span['line_start'], 1)
        self.assertGreater(span['line_end'], 100_000)
        self.assertEqual(warning['code']['code'], 'chromium::needs_build')
        self.assertIn(
            'chromium::needs_build', warning['children'][0]['message']
        )


if __name__ == '__main__':
    unittest.main()
