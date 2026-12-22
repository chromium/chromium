#!/usr/bin/env vpython3
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests for hostside_test_instance."""

import os
import pathlib
import tempfile
import unittest
from unittest import mock

from pylib.hostside import hostside_test_instance


def _CreateArgs(**kwargs):
    defaults = {
        'test_suite': 'CtsHostsideWebViewTests',
        'tradefed_executable': None,
        'tradefed_aapt_path': None,
        'tradefed_adb_path': None,
        'additional_apks': [],
        'use_webview_provider': None,
        'repeat': 0,
        'num_retries': 0,
        'test_filters': None,
        'test_filter_files': None,
        'isolated_script_test_filters': None,
        'test_launcher_shard_index': 0,
        'test_launcher_total_shards': 1,
    }
    defaults.update(kwargs)
    return mock.Mock(**defaults)


class HostsideTestInstanceTest(unittest.TestCase):
    def testUsesWebviewProviderMappingIfExists(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            apk_path = os.path.join(tmpdir, 'SystemWebView64.apk')
            mapping_path = f'{apk_path}.mapping'
            pathlib.Path(mapping_path).touch()
            ti = hostside_test_instance.HostsideTestInstance(
                _CreateArgs(use_webview_provider=apk_path), None
            )
            self.assertEqual(ti._proguard_mapping_path, mapping_path)

    def testSkipsMissingWebviewProviderMapping(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            apk_path = os.path.join(tmpdir, 'SystemWebView64.apk')
            ti = hostside_test_instance.HostsideTestInstance(
                _CreateArgs(use_webview_provider=apk_path), None
            )
            self.assertIsNone(ti._proguard_mapping_path)

    def testMaybeDeobfuscateLines_noMapping(self):
        ti = hostside_test_instance.HostsideTestInstance(_CreateArgs(), None)
        ti.SetUp()
        self.assertEqual(ti.MaybeDeobfuscateLines(['line1']), ['line1'])
        ti.TearDown()

    @mock.patch('pylib.symbols.deobfuscator.DeobfuscatorPool')
    def testSetUpAndTearDownDeobfuscator(self, mock_pool_cls):
        mock_pool = mock_pool_cls.return_value
        mock_pool.TransformLines.return_value = ['deobfuscated']
        with tempfile.TemporaryDirectory() as tmpdir:
            apk_path = os.path.join(tmpdir, 'SystemWebView64.apk')
            mapping_path = f'{apk_path}.mapping'
            pathlib.Path(mapping_path).touch()
            ti = hostside_test_instance.HostsideTestInstance(
                _CreateArgs(use_webview_provider=apk_path), None
            )
        ti.SetUp()
        mock_pool_cls.assert_called_once_with(mapping_path)
        self.assertEqual(ti.MaybeDeobfuscateLines(['raw']), ['deobfuscated'])
        mock_pool.TransformLines.assert_called_once_with(['raw'])
        ti.TearDown()
        mock_pool.Close.assert_called_once()


if __name__ == '__main__':
    unittest.main(verbosity=2)
