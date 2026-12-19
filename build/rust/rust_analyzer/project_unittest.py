#!/usr/bin/env python3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import os
import sys
import tempfile
import unittest

sys.path.append(os.path.dirname(__file__))
import project
import unittest_utils


class OutDirTest(unittest_utils.CheckoutTestCase):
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


if __name__ == '__main__':
    unittest.main()
