# Copyright 2016 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import contextlib
import io
import unittest
from unittest.mock import patch

from blinkpy.common.checkout.git_mock import MockGit
from blinkpy.tool.blink_tool import BlinkTool


# Avoid creating a real `Git` object, since it runs a command in its
# constructor.
@patch(
    'blinkpy.tool.blink_tool.BlinkTool.git',
    lambda self, path=None: MockGit(path),
)
class BlinkToolTest(unittest.TestCase):
    def test_split_args_basic(self):
        self.assertEqual(
            BlinkTool._split_command_name_from_args(
                ['--global-option', 'command', '--option', 'arg']
            ),
            ('command', ['--global-option', '--option', 'arg']),
        )

    def test_split_args_empty(self):
        self.assertEqual(
            BlinkTool._split_command_name_from_args([]), (None, [])
        )

    def test_split_args_with_no_options(self):
        self.assertEqual(
            BlinkTool._split_command_name_from_args(['command', 'arg']),
            ('command', ['arg']),
        )

    def test_command_by_name(self):
        tool = BlinkTool('path')
        self.assertEqual(tool.command_by_name('help').name, 'help')
        self.assertIsNone(tool.command_by_name('non-existent'))

    def test_help_command(self):
        with (
            contextlib.redirect_stdout(io.StringIO()) as out,
            contextlib.redirect_stderr(io.StringIO()) as err,
            self.assertNoLogs(),
        ):
            tool = BlinkTool('path')
            tool.main(['tool', 'help'])
        self.assertTrue(out.getvalue().startswith('Usage: '))
        self.assertEqual('', err.getvalue())

    def test_help_argument(self):
        with (
            contextlib.redirect_stdout(io.StringIO()) as out,
            contextlib.redirect_stderr(io.StringIO()) as err,
            self.assertNoLogs(),
        ):
            tool = BlinkTool('path')
            # optparse calls sys.exit after showing help.
            with self.assertRaises(SystemExit):
                tool.main(['tool', '--help'])
        self.assertTrue(out.getvalue().startswith('Usage: '))
        self.assertEqual('', err.getvalue())
