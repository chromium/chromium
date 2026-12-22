# Copyright 2016 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Test that the fuzzer works the way ClusterFuzz invokes it."""

import glob
import os
import shutil
import sys
import tempfile
import unittest

import setup


class WebBluetoothFuzzerTest(unittest.TestCase):
    def setUp(self):
        self._output_dir = tempfile.mkdtemp()
        self._resources_path = setup.RetrieveResources()

    def tearDown(self):
        shutil.rmtree(self._output_dir)
        shutil.rmtree(self._resources_path)

    def testCanGenerate100Files(self):
        sys.argv = [
            'fuzz_main_run.py',
            '--no_of_files=100',
            '--input_dir={}'.format(self._output_dir),
            '--output_dir={}'.format(self._output_dir),
        ]

        import fuzz_main_run

        fuzz_main_run.main()

        written_files = glob.glob(os.path.join(self._output_dir, '*.html'))

        self.assertEqual(
            100, len(written_files), 'Should have written 100 test files.'
        )

        for test_case in written_files:
            with open(test_case, encoding='utf-8') as f:
                contents = f.read()
                self.assertFalse('TRANSFORM' in contents)

                # Inspect only the generated test body at the end of the file,
                # skipping the inlined helper scripts above it (which use
                # <script type="text/javascript">).
                test_script = contents.rsplit('<script>\n', 1)[1]

                # Handles must be declared once in the outer promise_test()
                # scope so they stay accessible across later .then() and
                # .catch() callbacks instead of dropping out of scope.
                self.assertIn(
                    'let device, gatt, services, characteristics, descriptors;',
                    test_script,
                )

                # Verify callbacks don't use a handle name as their parameter
                # (e.g. `.then(device => ...)`), which creates a callback-local
                # variable instead of updating the shared outer variable.
                for handle in (
                    'device',
                    'gatt',
                    'services',
                    'characteristics',
                    'descriptors',
                ):
                    self.assertNotIn(f'.then({handle} =>', test_script)


if __name__ == '__main__':
    unittest.main()
