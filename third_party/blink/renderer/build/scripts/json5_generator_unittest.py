# Copyright 2019 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import contextlib
import os
import shutil
import tempfile
import unittest

from json5_generator import Json5File, Writer


@contextlib.contextmanager
def tmp_dir():
    tmp = tempfile.mkdtemp(prefix='json5_generator_')
    try:
        yield tmp
    finally:
        shutil.rmtree(tmp)


class CleanupWriter(Writer):
    def __init__(self, output_dir, cleanup):
        super(CleanupWriter, self).__init__([], output_dir)
        self._cleanup = cleanup


class DummyWriter(Writer):
    def __init__(self, output_dir, outputs):
        super(DummyWriter, self).__init__([], output_dir)
        self._outputs = outputs


class Json5FileTest(unittest.TestCase):
    def path_of_test_file(self, file_name):
        return os.path.join(
            os.path.dirname(os.path.realpath(__file__)), 'tests', file_name
        )

    def test_valid_dict_value_parse(self):
        actual = Json5File.load_from_files(
            [self.path_of_test_file('json5_generator_valid_dict_value.json5')]
        ).name_dictionaries
        expected = [
            {'name': 'item1', 'param1': {'keys': 'valid', 'random': 'values'}},
            {
                'name': 'item2',
                'param1': {'random': 'values', 'default': 'valid'},
            },
            {'name': 'item3', 'param1': {'keys': 'valid', 'default': 'values'}},
        ]
        self.assertEqual(len(actual), len(expected))
        for exp, act in zip(expected, actual):
            self.assertDictEqual(exp['param1'], act['param1'])
            self.assertIsNone(act['param2'])

    def test_valid_dict_value_parse_override(self):
        json5_file = Json5File.load_from_files(
            [self.path_of_test_file('json5_generator_valid_dict_value.json5')]
        )
        json5_file.load_override_file(
            self.path_of_test_file(
                'json5_generator_valid_dict_value.override.json5'
            )
        )

        actual = json5_file.name_dictionaries
        expected = [
            {'name': 'item1', 'param1': {'keys': 'valid', 'default': 'values'}},
            {
                'name': 'item2',
                'param1': {'random': 'values', 'default': 'valid'},
            },
            {'name': 'item3', 'param2': {'key': 'single', 'default': 'value'}},
            {'name': 'item4', 'param1': {'keys': 'valid', 'random': 'values'}},
        ]
        self.assertEqual(len(actual), len(expected))
        for exp, act in zip(expected, actual):
            param_name = 'param1'
            if exp['name'] == 'item3':
                self.assertIsNone(act['param1'])
                param_name = 'param2'
            self.assertDictEqual(exp[param_name], act[param_name])

    def test_no_valid_keys(self):
        with self.assertRaises(AssertionError):
            Json5File.load_from_files(
                [self.path_of_test_file('json5_generator_no_valid_keys.json5')]
            )

    def test_value_not_in_valid_values(self):
        with self.assertRaises(Exception):
            Json5File.load_from_files(
                [self.path_of_test_file('json5_generator_invalid_value.json5')]
            )

    def test_key_not_in_valid_keys(self):
        with self.assertRaises(Exception):
            Json5File.load_from_files(
                [self.path_of_test_file('json5_generator_invalid_key.json5')]
            )

    def test_cleanup_multiple_files(self):
        with tmp_dir() as tmp:
            path1 = os.path.join(tmp, 'file1.h')
            path2 = os.path.join(tmp, 'file2.h')

            with open(path1, 'wb') as f:
                f.write(b'File1')
            with open(path2, 'wb') as f:
                f.write(b'File2')

            self.assertTrue(os.path.exists(path1))
            self.assertTrue(os.path.exists(path2))
            CleanupWriter(tmp, set(['file1.h', 'file2.h'])).cleanup_files(tmp)
            self.assertFalse(os.path.exists(path1))
            self.assertFalse(os.path.exists(path2))

    def test_cleanup_partial_files(self):
        with tmp_dir() as tmp:
            path1 = os.path.join(tmp, 'file1.h')
            path2 = os.path.join(tmp, 'file2.h')

            with open(path1, 'wb') as f:
                f.write(b'File1')
            with open(path2, 'wb') as f:
                f.write(b'File2')

            self.assertTrue(os.path.exists(path1))
            self.assertTrue(os.path.exists(path2))
            CleanupWriter(tmp, set(['file2.h'])).cleanup_files(tmp)
            self.assertTrue(os.path.exists(path1))
            self.assertFalse(os.path.exists(path2))

    def test_cleanup_nonexisting(self):
        with tmp_dir() as tmp:
            path1 = os.path.join(tmp, 'file1.h')
            with open(path1, 'wb') as f:
                f.write(b'File1')
            self.assertTrue(os.path.exists(path1))
            # Don't throw when trying to clean up something that doesn't exist.
            CleanupWriter(tmp, set(['file1.h', 'file2.h'])).cleanup_files(tmp)
            self.assertFalse(os.path.exists(path1))


class WriterWriteFilesTest(unittest.TestCase):
    def test_write_utf8_and_skip_if_unchanged(self):
        # Includes curly quotes whose UTF-8 encoding contains 0x9d, which is
        # undefined in cp1252 on Windows.
        contents = '// \u201ctransition: all\u201d\n'
        with tmp_dir() as tmp:
            path = os.path.join(tmp, 'out.h')
            writer = DummyWriter(tmp, {'out.h': lambda: contents})
            writer.write_files(tmp)

            with open(path, 'rb') as f:
                self.assertEqual(f.read(), contents.encode('utf-8'))

            # Set an older mtime and verify an unchanged write leaves it alone.
            old_mtime = os.path.getmtime(path) - 10
            os.utime(path, (old_mtime, old_mtime))
            writer.write_files(tmp)
            self.assertEqual(os.path.getmtime(path), old_mtime)

    def test_overwrite_existing_non_utf8_file(self):
        contents = '// \u201ctransition: all\u201d\n'
        with tmp_dir() as tmp:
            path = os.path.join(tmp, 'out.h')
            writer = DummyWriter(tmp, {'out.h': lambda: contents})

            # Existing file containing legacy cp1252 bytes (invalid UTF-8).
            with open(path, 'wb') as f:
                f.write(b'// \x93transition: all\x94\n')
            writer.write_files(tmp)
            with open(path, 'rb') as f:
                self.assertEqual(f.read(), contents.encode('utf-8'))

    def test_overwrite_existing_utf8_file(self):
        contents = '// \u201ctransition: all\u201d\n'
        with tmp_dir() as tmp:
            path = os.path.join(tmp, 'out.h')
            writer = DummyWriter(tmp, {'out.h': lambda: contents})

            # Existing file containing different UTF-8 bytes with 0x9d.
            with open(path, 'wb') as f:
                f.write('// \u201call\u201d\n'.encode('utf-8'))
            writer.write_files(tmp)
            with open(path, 'rb') as f:
                self.assertEqual(f.read(), contents.encode('utf-8'))


if __name__ == "__main__":
    unittest.main()
