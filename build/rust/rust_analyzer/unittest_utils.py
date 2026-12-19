# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Shared setup for the unit tests in this directory."""

import contextlib
import io
import os
import sys
import tempfile
import unittest
from unittest import mock

import project


def write_file(path, text=''):
    """Write `text` to `path`, creating its directory if necessary."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8') as f:
        f.write(text)


class CheckoutTestCase(unittest.TestCase):
    """Gives each test a temporary directory which stands in for the Chromium
    checkout. `self.src` is its root, `self.out` is a build directory in it,
    and `self.paths` is its `project.Paths`."""

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        # Some of the code under test changes the working directory.
        self.addCleanup(os.chdir, os.getcwd())
        # The code under test resolves symlinks, so do it here as well.
        self.src = os.path.realpath(tmp.name)
        self.paths = project.Paths(self.src)
        self.replace(project, 'Paths', lambda: self.paths)
        self.out = os.path.join(self.src, 'out', 'Default')
        # An `args.gn` is what makes it a build directory.
        write_file(os.path.join(self.out, 'args.gn'))

    def replace(self, obj, name, fake):
        """Replace `obj.name` with `fake` until the end of the test."""
        patcher = mock.patch.object(obj, name, fake)
        patcher.start()
        self.addCleanup(patcher.stop)

    def run_main(self, main, *args):
        """Call a script's `main()` from the root of the checkout, with
        `args` as its command line. Returns its exit code and output."""
        os.chdir(self.src)
        output = io.StringIO()
        with mock.patch.object(sys, 'argv', ['script', *args]):
            with contextlib.redirect_stdout(output):
                with contextlib.redirect_stderr(output):
                    exit_code = main()
        return exit_code, output.getvalue()
