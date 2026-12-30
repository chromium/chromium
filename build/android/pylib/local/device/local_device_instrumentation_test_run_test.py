#!/usr/bin/env vpython3
# Copyright 2017 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Tests for local_device_instrumentation_test_run."""

import contextlib
import os
import random
import sys
import unittest
from unittest import mock

sys.path.append(
    os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
)

from pylib.base import base_test_result
from pylib.base import mock_environment
from pylib.base import mock_test_instance
from pylib.instrumentation import test_result as instr_test_result
from pylib.local.device import local_device_instrumentation_test_run


class LocalDeviceInstrumentationTestRunTest(unittest.TestCase):
    def setUp(self):
        super().setUp()
        self._env = mock_environment.MockEnvironment()
        self._env.trace_output = None
        self._ti = mock_test_instance.MockTestInstance()
        self._obj = local_device_instrumentation_test_run.LocalDeviceInstrumentationTestRun(
            self._env, self._ti
        )

    # TODO(crbug.com/41361955): Decide whether the _ShouldRetry hook is worth
    # retaining and remove these tests if not.

    def testShouldRetry_failure(self):
        test = {
            'annotations': {},
            'class': 'SadTest',
            'method': 'testFailure',
        }
        result = base_test_result.BaseTestResult(
            'SadTest.testFailure', base_test_result.ResultType.FAIL
        )
        self.assertTrue(self._obj._ShouldRetry(test, result))

    def testShouldRetry_retryOnFailure(self):
        test = {
            'annotations': {'RetryOnFailure': None},
            'class': 'SadTest',
            'method': 'testRetryOnFailure',
        }
        result = base_test_result.BaseTestResult(
            'SadTest.testRetryOnFailure', base_test_result.ResultType.FAIL
        )
        self.assertTrue(self._obj._ShouldRetry(test, result))

    def testShouldRetry_notRun(self):
        test = {
            'annotations': {},
            'class': 'SadTest',
            'method': 'testNotRun',
        }
        result = base_test_result.BaseTestResult(
            'SadTest.testNotRun', base_test_result.ResultType.NOTRUN
        )
        self.assertTrue(self._obj._ShouldRetry(test, result))

    def testIsRenderTest_matchedWithKey(self):
        test = {
            'annotations': {'Feature': {'value': ['RenderTest', 'dummy']}},
            'class': 'DummyTest',
            'method': 'testRun',
        }
        self.assertTrue(
            local_device_instrumentation_test_run._IsRenderTest(test)
        )

    def testIsRenderTest_noMatchedKey(self):
        test = {
            'annotations': {'Feature': {'value': ['abc', 'dummy']}},
            'class': 'DummyTest',
            'method': 'testRun',
        }
        self.assertFalse(
            local_device_instrumentation_test_run._IsRenderTest(test)
        )

    def testIsUiCaptureTest_matched(self):
        annotations = {'Feature': {'value': ['UiCatalogue']}}
        test = create_test(annotations, 'TestClass', 'testMethod')
        self.assertTrue(
            local_device_instrumentation_test_run._IsUiCaptureTest(test)
        )

    def testIsUiCaptureTest_noMatched(self):
        annotations = {'Feature': {'value': ['OtherFeature']}}
        test = create_test(annotations, 'TestClass', 'testMethod')
        self.assertFalse(
            local_device_instrumentation_test_run._IsUiCaptureTest(test)
        )

    def testIsUiCaptureTest_batchList(self):
        annotations_without = {'Feature': {'value': ['OtherFeature']}}
        test_without = create_test(
            annotations_without, 'TestClass', 'testMethod1'
        )
        annotations_with = {'Feature': {'value': ['UiCatalogue']}}
        test_with = create_test(annotations_with, 'TestClass', 'testMethod2')
        self.assertTrue(
            local_device_instrumentation_test_run._IsUiCaptureTest(
                [test_without, test_with]
            )
        )

    def testReplaceUncommonChars(self):
        original = 'abc#edf'
        self.assertEqual(
            local_device_instrumentation_test_run._ReplaceUncommonChars(
                original
            ),
            'abc__edf',
        )
        original = 'abc#edf#hhf'
        self.assertEqual(
            local_device_instrumentation_test_run._ReplaceUncommonChars(
                original
            ),
            'abc__edf__hhf',
        )
        original = 'abcedfhhf'
        self.assertEqual(
            local_device_instrumentation_test_run._ReplaceUncommonChars(
                original
            ),
            'abcedfhhf',
        )
        original = None
        with self.assertRaises(ValueError):
            local_device_instrumentation_test_run._ReplaceUncommonChars(
                original
            )
        original = ''
        with self.assertRaises(ValueError):
            local_device_instrumentation_test_run._ReplaceUncommonChars(
                original
            )

    def test_ApplyExternalSharding(self):
        test1_batch1 = create_test(
            {'Batch': {'value': 'batch1'}}, 'com.example.TestA', 'test1'
        )
        test2 = create_test(
            {'Features$EnableFeatures': {'value': 'defg'}},
            'com.example.TestB',
            'test2',
        )
        test3 = create_test({}, 'com.example.TestC', 'test3')
        test3_multiprocess = create_test(
            {}, 'com.example.TestC', 'test3__multiprocess_mode'
        )
        test4_batch1 = create_test(
            {'Batch': {'value': 'batch1'}}, 'com.example.TestD', 'test4'
        )
        test5_batch1 = create_test(
            {'Batch': {'value': 'batch1'}}, 'com.example.TestE', 'test5'
        )
        test6 = create_test({}, 'com.example.TestF', 'test6')
        test7 = create_test({}, 'com.example.TestG', 'test7')
        test8 = create_test({}, 'com.example.TestH', 'test8')

        tests = [
            test1_batch1,
            test2,
            test3,
            test3_multiprocess,
            test4_batch1,
            test5_batch1,
            test6,
            test7,
            test8,
        ]

        self._obj._env.sharding_strategy = 'bounded-load'
        expected_shard0 = self._obj._ApplyExternalSharding(tests, 0, 2)
        expected_shard1 = self._obj._ApplyExternalSharding(tests, 1, 2)

        random.shuffle(tests)
        self.assertListEqual(
            self._obj._ApplyExternalSharding(tests, 0, 2), expected_shard0
        )
        self.assertListEqual(
            self._obj._ApplyExternalSharding(tests, 1, 2), expected_shard1
        )
        random.shuffle(tests)
        self.assertListEqual(
            self._obj._ApplyExternalSharding(tests, 0, 2), expected_shard0
        )
        self.assertListEqual(
            self._obj._ApplyExternalSharding(tests, 1, 2), expected_shard1
        )

    def test_GetTestsToRetry(self):
        test1_batch1 = create_test(
            {'Batch': {'value': 'batch1'}}, 'com.example.TestA', 'test1'
        )
        test2_batch1 = create_test(
            {'Batch': {'value': 'batch1'}}, 'com.example.TestB', 'test2'
        )
        test3 = create_test({}, 'com.example.TestC', 'test3')
        test4 = create_test({}, 'com.example.TestD', 'test4')
        test_data = [
            (test1_batch1, base_test_result.ResultType.PASS),
            (test2_batch1, base_test_result.ResultType.FAIL),
            (test3, base_test_result.ResultType.PASS),
            (test4, base_test_result.ResultType.FAIL),
        ]
        all_tests = [[test1_batch1, test2_batch1], test3, test4]
        try_results = base_test_result.TestRunResults()
        for test, test_result in test_data:
            try_results.AddResult(
                base_test_result.BaseTestResult(
                    self._obj._GetUniqueTestName(test), test_result
                )
            )
        actual_retry = self._obj._GetTestsToRetry(all_tests, try_results)
        expected_retry = [
            [test2_batch1],
            test4,
        ]
        self.assertListEqual(actual_retry, expected_retry)

    def test_ResetLeftoverCtsMockIme_otherImeIsUntouched(self):
        device = mock.MagicMock()
        device.RunShellCommand.return_value = (
            'com.google.android.inputmethod.latin/'
            'com.android.inputmethod.latin.LatinIME'
        )
        self._obj._ResetLeftoverCtsMockIme(device)
        device.RunShellCommand.assert_called_once_with(
            ['settings', 'get', 'secure', 'default_input_method'],
            single_line=True,
            check_return=True,
        )
        device.Uninstall.assert_not_called()

    def test_ResetLeftoverCtsMockIme_mockImeIsReset(self):
        device = mock.MagicMock()
        device.RunShellCommand.side_effect = [
            'com.android.cts.mockime/.MockIme',
            [],
        ]
        self._obj._ResetLeftoverCtsMockIme(device)
        device.RunShellCommand.assert_called_with(
            ['ime', 'reset'], check_return=True
        )
        # MockIme must stay installed: CTS suites install it themselves.
        device.Uninstall.assert_not_called()

    def test_ResetLeftoverCtsMockIme_failureIsSwallowed(self):
        device = mock.MagicMock()
        device_errors = local_device_instrumentation_test_run.device_errors
        device.RunShellCommand.side_effect = device_errors.CommandFailedError(
            'boom'
        )
        # Must not raise.
        self._obj._ResetLeftoverCtsMockIme(device)

    def test_DesktopSoftKeyboards_enabledPackagesAreRestored(self):
        device = mock.MagicMock()
        device.GetCurrentUser.return_value = 10
        device.RunShellCommand.side_effect = [
            ['package:com.google.android.inputmethod.latin'],
            ['package:com.google.android.tts'],
        ]
        self._obj._DisableDesktopSoftKeyboards(device)
        device.RunShellCommand.assert_called_with(
            [
                'pm',
                'list',
                'packages',
                '-e',
                '--user',
                '10',
                'com.google.android.tts',
            ],
            check_return=True,
        )
        self.assertListEqual(
            device.SetAppEnabled.call_args_list,
            [
                mock.call(
                    'com.google.android.inputmethod.latin', False, user_id=10
                ),
                mock.call('com.google.android.tts', False, user_id=10),
            ],
        )

        device.SetAppEnabled.reset_mock()
        self._obj._RestoreDesktopSoftKeyboards(device)
        # Gboard first, so that it becomes the default keyboard again.
        self.assertListEqual(
            device.SetAppEnabled.call_args_list,
            [
                mock.call(
                    'com.google.android.inputmethod.latin', True, user_id=10
                ),
                mock.call('com.google.android.tts', True, user_id=10),
            ],
        )

        # Restoring a second time does nothing.
        device.SetAppEnabled.reset_mock()
        self._obj._RestoreDesktopSoftKeyboards(device)
        device.SetAppEnabled.assert_not_called()

    def test_DesktopSoftKeyboards_disabledPackageStaysDisabled(self):
        device = mock.MagicMock()
        device.GetCurrentUser.return_value = 10
        device.RunShellCommand.side_effect = [
            ['package:com.google.android.inputmethod.latin'],
            # Speech Services is not enabled. The filter matches substrings,
            # so another package can be listed.
            ['package:com.google.android.tts.other'],
        ]
        self._obj._DisableDesktopSoftKeyboards(device)
        device.SetAppEnabled.assert_called_once_with(
            'com.google.android.inputmethod.latin', False, user_id=10
        )

        device.SetAppEnabled.reset_mock()
        self._obj._RestoreDesktopSoftKeyboards(device)
        device.SetAppEnabled.assert_called_once_with(
            'com.google.android.inputmethod.latin', True, user_id=10
        )

    def test_DesktopSoftKeyboards_restoreFailureIsSwallowed(self):
        device = mock.MagicMock()
        device.GetCurrentUser.return_value = 10
        device.RunShellCommand.side_effect = [
            ['package:com.google.android.inputmethod.latin'],
            ['package:com.google.android.tts'],
        ]
        self._obj._DisableDesktopSoftKeyboards(device)

        device_errors = local_device_instrumentation_test_run.device_errors
        device.SetAppEnabled.reset_mock()
        device.SetAppEnabled.side_effect = device_errors.CommandFailedError(
            'boom'
        )
        # Must not raise, and must still try the second package.
        self._obj._RestoreDesktopSoftKeyboards(device)
        self.assertEqual(device.SetAppEnabled.call_count, 2)

    def _SetUpRunTestMocks(self, test):
        self._ti = mock.MagicMock()
        self._obj._test_instance = self._ti
        self._ti.GenerateTestResults.return_value = [
            base_test_result.BaseTestResult(
                f"{test['class']}#{test['method']}",
                base_test_result.ResultType.PASS,
            )
        ]
        self._ti.store_tombstones = False
        self._ti.coverage_directory = None
        self._ti.apk_under_test = None
        self._ti.enable_breakpad_dump = False
        self._ti.wait_for_java_debugger = False
        self._ti.webview_rebaseline_mode = False
        self._ti.flags = []
        self._ti.timeout_scale = 1
        self._ti.test_package = 'com.example.test'
        self._ti.junit4_runner_class = 'TestRunner'

        device = mock.MagicMock()
        device.product_cpu_abi = 'x86_64'
        device.build_version_sdk = 34
        device.GetExternalStoragePath.return_value = '/sdcard'
        device.PathExists.return_value = True
        device.ListDirectory.return_value = []
        device.StartInstrumentation.return_value = (
            0,
            [
                'INSTRUMENTATION_STATUS: class=com.example.MyTest\n',
                'INSTRUMENTATION_STATUS: test=testFoo\n',
                'INSTRUMENTATION_STATUS_CODE: 1\n',
                'INSTRUMENTATION_STATUS: class=com.example.MyTest\n',
                'INSTRUMENTATION_STATUS: test=testFoo\n',
                'INSTRUMENTATION_STATUS_CODE: 0\n',
                'INSTRUMENTATION_CODE: -1\n',
            ],
        )
        return device

    @mock.patch.object(
        local_device_instrumentation_test_run.LocalDeviceInstrumentationTestRun,
        '_ArchiveLogcat',
        return_value=contextlib.nullcontext(mock.MagicMock()),
    )
    @mock.patch.object(
        local_device_instrumentation_test_run,
        'DismissCrashDialogs',
        return_value=set(),
    )
    @mock.patch('devil.android.device_temp_file.NamedDeviceTemporaryDirectory')
    def testRunTest_skipsUiCaptureDirWithoutUiCatalogueFeature(
        self, mock_temp_dir, _mock_dismiss, _mock_logcat
    ):
        test = {
            'class': 'com.example.MyTest',
            'method': 'testFoo',
            'annotations': {},
        }
        device = self._SetUpRunTestMocks(test)

        self._obj._RunTest(device, test)

        mock_temp_dir.assert_not_called()
        extras = device.StartInstrumentation.call_args.kwargs['extras']
        self.assertNotIn(
            local_device_instrumentation_test_run.EXTRA_UI_CAPTURE_DIR, extras
        )
        device.ListDirectory.assert_not_called()

    @mock.patch.object(
        local_device_instrumentation_test_run.LocalDeviceInstrumentationTestRun,
        '_ArchiveLogcat',
        return_value=contextlib.nullcontext(mock.MagicMock()),
    )
    @mock.patch.object(
        local_device_instrumentation_test_run,
        'DismissCrashDialogs',
        return_value=set(),
    )
    @mock.patch('devil.android.device_temp_file.NamedDeviceTemporaryDirectory')
    def testRunTest_createsUiCaptureDirWithUiCatalogueFeature(
        self, mock_temp_dir, _mock_dismiss, _mock_logcat
    ):
        mock_temp_dir.return_value.name = '/sdcard/tmp_ui_capture'
        test = {
            'class': 'com.example.MyTest',
            'method': 'testFoo',
            'annotations': {'Feature': {'value': ['UiCatalogue']}},
        }
        device = self._SetUpRunTestMocks(test)

        self._obj._RunTest(device, test)

        mock_temp_dir.assert_called_once()
        extras = device.StartInstrumentation.call_args.kwargs['extras']
        self.assertEqual(
            '/sdcard/tmp_ui_capture',
            extras[local_device_instrumentation_test_run.EXTRA_UI_CAPTURE_DIR],
        )
        device.ListDirectory.assert_called_once()

    @mock.patch.object(
        local_device_instrumentation_test_run.LocalDeviceInstrumentationTestRun,
        '_ArchiveLogcat',
        return_value=contextlib.nullcontext(mock.MagicMock()),
    )
    @mock.patch.object(
        local_device_instrumentation_test_run,
        'DismissCrashDialogs',
        return_value=set(),
    )
    def testRunTest_rerunsCascadingFailures(self, _mock_dismiss, _mock_logcat):
        tests = [
            create_test({}, 'com.example.MyTest', f'test{i}') for i in range(5)
        ]
        device = self._SetUpRunTestMocks(tests[0])
        types = base_test_result.ResultType
        runner = 'org.chromium.base.test.BaseJUnit4ClassRunner'
        cascading_failure = (
            f'{runner}$CascadingFailureException: A previous batched test'
            ' (test0) failed and may be the cause of this failure (see'
            ' "Caused By").'
        )

        def all_tests_fail(*_args):
            # Reports what BaseJUnit4ClassRunner does when all the tests fail.
            extras = device.StartInstrumentation.call_args.kwargs['extras']
            names = extras['class'].split(',')
            if f'{runner}.SkipAfterCascadingFailure' in extras:
                names = names[:2]
            reasons = ['java.lang.AssertionError'] + [cascading_failure] * 4
            return [
                base_test_result.BaseTestResult(
                    name, types.FAIL, failure_reason=reason
                )
                for name, reason in zip(names, reasons)
            ]

        self._ti.GenerateTestResults.side_effect = all_tests_fail

        for _ in range(3):
            # Each try reruns the batch twice at most, then runs all its tests.
            (batch,) = self._obj._GetTestsToRetry(
                [tests], base_test_result.TestRunResults()
            )
            for expected_types, expected_rerun in (
                ([types.FAIL] * 2 + [types.NOTRUN] * 3, tests[1:]),
                ([types.FAIL] * 2 + [types.NOTRUN] * 2, tests[2:]),
                ([types.FAIL] * 3, None),
            ):
                results, batch = self._obj._RunTest(device, batch)
                self.assertEqual([r.GetType() for r in results], expected_types)
                self.assertEqual(batch, expected_rerun)

    def test_CleanDownloads_q(self):
        self._env.force_main_user = False
        device = mock.MagicMock()
        device.build_version_sdk = 29
        device.GetExternalStoragePath.return_value = '/sdcard'
        self._obj._CleanDownloads(device)
        device.RunShellCommand.assert_has_calls(
            [
                mock.call(
                    [
                        'content',
                        'delete',
                        '--uri',
                        'content://media/external/downloads',
                    ],
                    check_return=True,
                ),
                mock.call(
                    'rm -rf /sdcard/Download/*',
                    shell=True,
                    check_return=True,
                    as_root=False,
                ),
            ]
        )

    def test_CleanDownloads_preQ(self):
        self._env.force_main_user = False
        device = mock.MagicMock()
        device.build_version_sdk = 28
        device.GetExternalStoragePath.return_value = '/sdcard'
        self._obj._CleanDownloads(device)
        device.RunShellCommand.assert_called_once_with(
            'rm -rf /sdcard/Download/*',
            shell=True,
            check_return=True,
            as_root=False,
        )

    def test_CleanDownloads_failureIsSwallowed(self):
        self._env.force_main_user = False
        device = mock.MagicMock()
        device.build_version_sdk = 29
        device.GetExternalStoragePath.return_value = '/sdcard'
        device_errors = local_device_instrumentation_test_run.device_errors
        device.RunShellCommand.side_effect = device_errors.CommandFailedError(
            'boom'
        )
        # Must not raise, and the file cleanup still runs after the MediaStore
        # cleanup fails.
        self._obj._CleanDownloads(device)
        self.assertEqual(device.RunShellCommand.call_count, 2)

    def test_CleanDownloads_unsafePathIsNotDeleted(self):
        self._env.force_main_user = False
        for storage_path in ('', '/', '.', '/sdcard/..', 'sdcard'):
            device = mock.MagicMock()
            device.build_version_sdk = 28
            device.GetExternalStoragePath.return_value = storage_path
            self._obj._CleanDownloads(device)
            device.RunShellCommand.assert_not_called()

    def test_CleanDownloads_unsafeResolvedPathIsNotDeleted(self):
        self._env.force_main_user = True
        device = mock.MagicMock()
        device.build_version_sdk = 28
        device.GetExternalStoragePath.return_value = '/sdcard'
        device.ResolveSpecialPath.return_value = ''
        self._obj._CleanDownloads(device)
        device.RunShellCommand.assert_not_called()

    def testIsSafeDownloadsDir(self):
        is_safe = local_device_instrumentation_test_run._IsSafeDownloadsDir
        for path in ('/sdcard/Download', '/data/media/10/Download'):
            self.assertTrue(is_safe(path), path)
        for path in (
            None,
            '',
            '/',
            'Download',
            '/Download',
            '/sdcard/../Download',
            '/sdcard/Download/',
            '/sdcard/Downloads',
            '/sdcard/Download/..',
        ):
            self.assertFalse(is_safe(path), path)

    def testEstimateTestGroupRuntime(self):
        # single (non-batched) test dict with no special annotations
        # (weight = 8.0 launch)
        self.assertEqual(
            self._obj._EstimateTestGroupRuntime({'annotations': {}}), 8.0
        )

        # test dict with TimeoutScale: {'value': 4}
        # (weight = 8.0 + 3.0 * (4 - 1) = 17.0)
        self.assertEqual(
            self._obj._EstimateTestGroupRuntime(
                {'annotations': {'TimeoutScale': {'value': 4}}}
            ),
            17.0,
        )

        # multi-test batch of non-unit tests
        # (weight = 8.0 + 3.0 * (2 - 1) = 11.0)
        self.assertEqual(
            self._obj._EstimateTestGroupRuntime(
                [{'annotations': {}}, {'annotations': {}}]
            ),
            11.0,
        )

        # one-test batch of non-unit tests (weight = 8.0, same as non-batched)
        self.assertEqual(
            self._obj._EstimateTestGroupRuntime([{'annotations': {}}]), 8.0
        )

        # unit test batch with Batch: {'value': 'UnitTests'}
        # (weight = 1.0 + 0.05 = 1.05)
        self.assertEqual(
            self._obj._EstimateTestGroupRuntime(
                {'annotations': {'Batch': {'value': 'UnitTests'}}}
            ),
            1.05,
        )

        # unit test batch with multiple tests and TimeoutScale
        self.assertEqual(
            self._obj._EstimateTestGroupRuntime(
                [
                    {'annotations': {'Batch': {'value': 'UnitTests'}}},
                    {
                        'annotations': {
                            'Batch': {'value': 'UnitTests'},
                            'TimeoutScale': {'value': 4},
                        }
                    },
                ]
            ),
            1.25,
        )

    @mock.patch.object(
        local_device_instrumentation_test_run.LocalDeviceInstrumentationTestRun,
        '_ArchiveLogcat',
        return_value=contextlib.nullcontext(mock.MagicMock()),
    )
    @mock.patch('os.path.exists', return_value=True)
    @mock.patch(
        'pylib.utils.code_coverage_utils.PullAndMaybeMergeClangCoverageFiles'
    )
    def test_RunTest_coverage_force_main_user(
        self, mock_pull_clang, _mock_exists, _mock_logcat
    ):
        self._env.force_main_user = True
        self._ti.coverage_directory = '/host/coverage/dir'
        self._ti.apk_under_test = None
        self._ti.use_native_coverage_listener = False
        self._ti.enable_breakpad_dump = False
        self._ti.coverage_on_the_fly = False
        self._ti.GetRunDisabledFlag.return_value = False
        self._ti.is_unit_test = False
        self._ti.GetTimeout.return_value = 60
        self._ti.flags = []
        self._ti.package = 'com.example.test'
        self._ti.activity = 'TestActivity'
        self._ti.test_runner = 'TestRunner'

        device = mock.MagicMock()
        device.product_cpu_abi = 'x86_64'
        device.build_version_sdk = 34
        device.GetExternalStoragePath.return_value = '/sdcard'
        device.ResolveSpecialPath.side_effect = lambda p: (
            '/data/media/10' + p[len('/sdcard') :]
            if p.startswith('/sdcard')
            else p
        )
        device.PathExists.return_value = True
        device.StartInstrumentation.return_value = (0, ['OK'])

        test = {
            'class': 'com.example.MyTest',
            'method': 'testFoo',
            'annotations': {},
        }
        self._obj._RunTest(device, test)

        expected_jacoco_device_file = '/data/media/10/chrome/test/coverage/com.example.MyTest_testFoo.exec'
        device.PathExists.assert_any_call(
            expected_jacoco_device_file, as_root=True, retries=0
        )
        device.PullFile.assert_any_call(
            expected_jacoco_device_file, '/host/coverage/dir', as_root=True
        )
        device.RemovePath.assert_any_call(
            expected_jacoco_device_file, force=True, as_root=True
        )
        mock_pull_clang.assert_called_once_with(
            device,
            '/data/media/10/chrome/test/coverage/profraw',
            '/host/coverage/dir',
            'com.example.MyTest_testFoo',
            as_root=True,
        )

    @mock.patch.object(
        local_device_instrumentation_test_run.LocalDeviceInstrumentationTestRun,
        '_ArchiveLogcat',
        return_value=contextlib.nullcontext(mock.MagicMock()),
    )
    @mock.patch('os.path.exists', return_value=True)
    @mock.patch(
        'pylib.utils.code_coverage_utils.PullAndMaybeMergeClangCoverageFiles'
    )
    def test_RunTest_coverage_normal_user(
        self, mock_pull_clang, _mock_exists, _mock_logcat
    ):
        self._env.force_main_user = False
        self._ti.coverage_directory = '/host/coverage/dir'
        self._ti.apk_under_test = None
        self._ti.use_native_coverage_listener = False
        self._ti.enable_breakpad_dump = False
        self._ti.coverage_on_the_fly = False
        self._ti.GetRunDisabledFlag.return_value = False
        self._ti.is_unit_test = False
        self._ti.GetTimeout.return_value = 60
        self._ti.flags = []
        self._ti.package = 'com.example.test'
        self._ti.activity = 'TestActivity'
        self._ti.test_runner = 'TestRunner'

        device = mock.MagicMock()
        device.product_cpu_abi = 'x86_64'
        device.build_version_sdk = 34
        device.GetExternalStoragePath.return_value = '/sdcard'
        device.PathExists.return_value = True
        device.StartInstrumentation.return_value = (0, ['OK'])

        test = {
            'class': 'com.example.MyTest',
            'method': 'testFoo',
            'annotations': {},
        }
        self._obj._RunTest(device, test)

        expected_jacoco_device_file = (
            '/sdcard/chrome/test/coverage/com.example.MyTest_testFoo.exec'
        )
        device.PathExists.assert_any_call(
            expected_jacoco_device_file, as_root=False, retries=0
        )
        device.PullFile.assert_any_call(
            expected_jacoco_device_file, '/host/coverage/dir', as_root=False
        )
        device.RemovePath.assert_any_call(
            expected_jacoco_device_file, force=True, as_root=False
        )
        mock_pull_clang.assert_called_once_with(
            device,
            '/sdcard/chrome/test/coverage/profraw',
            '/host/coverage/dir',
            'com.example.MyTest_testFoo',
            as_root=False,
        )

    def test_PackSkippedWhenListedTests(self):
        self._ti.GetRunDisabledFlag.return_value = False
        skip1 = dict(create_test({}, 'A', 't1'), ignored_when_listed=True)
        skip2 = dict(create_test({}, 'B', 't2'), ignored_when_listed=True)
        skip3 = dict(create_test({}, 'C', 't3'), ignored_when_listed=True)
        runs = create_test({}, 'D', 't4')
        flags = dict(skip1, flags=['--foo'])
        tests = [skip1, [skip2, skip3], runs, flags, [runs, skip1]]
        packed = self._obj._PackSkippedWhenListedTests(tests)
        self.assertEqual(
            packed, [runs, flags, [runs, skip1], [skip1, skip2, skip3]]
        )
        self.assertIsInstance(
            packed[-1],
            local_device_instrumentation_test_run._SkippedWhenListedTests,
        )
        # Listing does not evaluate DisableIf the way --run-disabled does.
        self._ti.GetRunDisabledFlag.return_value = True
        self.assertEqual(self._obj._PackSkippedWhenListedTests(tests), tests)

    def test_RunSkippedWhenListedTests_rerunsTestsThatRan(self):
        skipped = create_test({}, 'A', 'skipped')
        ran = create_test({}, 'B', 'ran')
        assumed = create_test({}, 'C', 'assumed')
        group = local_device_instrumentation_test_run._SkippedWhenListedTests(
            [skipped, ran, assumed]
        )
        result = instr_test_result.InstrumentationTestResult
        types = base_test_result.ResultType
        assumption = result('C#assumed', types.SKIP, 0)
        assumption.skipped_by_assumption = True
        solo = {
            'ran': result('B#ran', types.PASS, 0),
            'assumed': result('C#assumed', types.PASS, 0),
        }
        packed_results = [
            result('A#skipped', types.SKIP, 0),
            result('B#ran', types.FAIL, 0),
            assumption,
        ]
        with mock.patch.object(self._obj, '_RunTest') as run_test:
            run_test.side_effect = lambda d, t: (
                (packed_results, None)
                if isinstance(t, list)
                else ([solo[t['method']]], [t] if t is ran else None)
            )
            results, rerun = self._obj._RunSkippedWhenListedTests(
                'device', group
            )
        self.assertEqual(rerun, [ran])
        # BaseTestResult.__eq__ only compares names.
        self.assertEqual(
            [(r.GetName(), r.GetType()) for r in results],
            [
                ('A#skipped', types.SKIP),
                ('B#ran', types.PASS),
                ('C#assumed', types.PASS),
            ],
        )
        self.assertEqual(
            self._obj._GetTestsToRetry(
                [group], base_test_result.TestRunResults()
            ),
            [skipped, ran, assumed],
        )


def create_test(annotation_dict, class_name, method_name):
    # Helper function to generate test dict
    test = {
        'annotations': annotation_dict,
        'class': class_name,
        'method': method_name,
    }
    return test


if __name__ == '__main__':
    unittest.main(verbosity=2)
