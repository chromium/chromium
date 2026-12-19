#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Tests for refresh.py. These never run GN or a build; they just record the
commands that the script tries to run."""

import contextlib
import io
import json
import os
import sys
import unittest

sys.path.append(os.path.dirname(__file__))
import project
import refresh
import unittest_utils

# The start of a build.ninja file, where GN stores its command.
_BUILD_NINJA = """\
ninja_required_version = 1.7.2

rule gn
  command = {gn_command}
  pool = console
  description = Regenerating ninja files
"""


class RefreshTest(unittest_utils.CheckoutTestCase):
    """Replaces `subprocess.call` with `fake_call`, which records each
    command in `self.commands` instead of running it."""

    def setUp(self):
        super().setUp()
        self.build_ninja = os.path.join(self.out, 'build.ninja')
        # As GN stores it: with `$` escaped, and two Ninja-only switches.
        self.write_build_ninja(
            "gn --root=../.. -q '--filters=//a b' --add=$$HOME gen . "
            '--regeneration'
        )
        # Listed in `rust-project.json`. None means no proc macros.
        self.proc_macro_library = os.path.join(self.out, 'host', 'libm.so')

        # The two commands that `refresh()` should run.
        self.gn_command = (
            "gn --root=../.. '--filters=//a b' --add=$HOME gen . "
            '--export-rust-project'
        )
        self.build_command = ['the-build-tool', '-C', self.out, '-k', '0']
        self.build_command += [os.path.join('host', 'libm.so')]

        # Recorded by `fake_call`.
        self.commands = []
        self.gn_working_dir = None
        self.gn_ran_through_shell = None
        self.gn_fails = False
        self.build_fails = False

        self.replace(refresh.subprocess, 'call', self.fake_call)
        # The real one picks a build tool based on what's installed.
        self.replace(
            refresh.gn_helpers,
            'CreateBuildCommand',
            lambda out_dir: ['the-build-tool', '-C', out_dir],
        )

    def write_build_ninja(self, gn_command):
        unittest_utils.write_file(
            self.build_ninja, _BUILD_NINJA.format(gn_command=gn_command)
        )

    def fake_call(self, command, shell=False):
        """Stands in for `subprocess.call`."""
        self.commands.append(command)
        # The GN command is a string, and the build command is a list.
        if isinstance(command, str):
            self.gn_working_dir = os.getcwd()
            self.gn_ran_through_shell = shell
            # The real GN would write this file.
            self.write_rust_project()
            return 1 if self.gn_fails else 0
        return 1 if self.build_fails else 0

    def write_rust_project(self):
        crates = [
            {
                'label': '//a:a',
                'root_module': os.path.join(self.src, 'a', 'lib.rs'),
            }
        ]
        if self.proc_macro_library:
            crates.append(
                {
                    'label': '//m:m',
                    'root_module': os.path.join(self.src, 'm', 'lib.rs'),
                    'proc_macro_dylib_path': self.proc_macro_library,
                }
            )
        unittest_utils.write_file(
            os.path.join(self.out, 'rust-project.json'),
            json.dumps({'crates': crates}),
        )

    def run_refresh(self):
        with contextlib.redirect_stdout(io.StringIO()):
            refresh.refresh(self.paths, 'out/Default')

    def test_runs_gn_then_builds_proc_macros(self):
        self.run_refresh()
        self.assertEqual(self.commands, [self.gn_command, self.build_command])
        self.assertEqual(self.gn_working_dir, self.out)
        # The same way Ninja would run it.
        self.assertEqual(self.gn_ran_through_shell, os.name != 'nt')

        # From then on, the command GN stores already has the switch.
        self.write_build_ninja(
            'gn --root=../.. -q --export-rust-project --regeneration gen .'
        )
        self.assertEqual(
            refresh.get_gn_gen_command(self.build_ninja),
            'gn --root=../.. --export-rust-project gen .',
        )

        # A stamp file means rust-analyzer has loaded the project, so a
        # refresh should also tell it to reload.
        unittest_utils.write_file(self.paths.stamp_file, 'old-stamp\n')
        self.run_refresh()
        self.assertNotEqual(project.read_stamp_file(self.paths), 'old-stamp')

    def test_errors(self):
        self.gn_fails = True
        with self.assertRaisesRegex(project.UserError, 'gn gen failed'):
            self.run_refresh()
        self.assertEqual(self.commands, [self.gn_command])

        self.gn_fails = False
        self.build_fails = True
        with self.assertRaisesRegex(project.UserError, 'Not everything'):
            self.run_refresh()

        # Without a build.ninja, there's no GN command to run.
        os.remove(self.build_ninja)
        self.commands.clear()
        with self.assertRaisesRegex(project.UserError, 'gn gen out/Default'):
            self.run_refresh()
        self.assertEqual(self.commands, [])

    def test_uses_last_provided_out_dir(self):
        # Nothing has been recorded yet.
        exit_code, output = self.run_main(refresh.main)
        self.assertEqual(exit_code, 1)
        self.assertIn('refresh.py <build directory>', output)
        self.assertEqual(self.commands, [])

        exit_code, _ = self.run_main(refresh.main, self.out)
        self.assertEqual(exit_code, 0)
        self.assertEqual(project.get_last_out_dir(self.paths), 'out/Default')
        self.assertEqual(self.commands, [self.gn_command, self.build_command])

        self.commands.clear()
        exit_code, _ = self.run_main(refresh.main)
        self.assertEqual(exit_code, 0)
        self.assertEqual(self.commands, [self.gn_command, self.build_command])


if __name__ == '__main__':
    unittest.main()
