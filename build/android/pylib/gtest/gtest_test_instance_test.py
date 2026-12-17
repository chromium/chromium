#!/usr/bin/env vpython3
# Copyright 2014 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.


import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.append(
    os.path.abspath(os.path.join(os.path.dirname(__file__), '../..'))
)

from pylib.base import base_test_result
from pylib.gtest import gtest_test_instance


class GtestTestInstanceTests(unittest.TestCase):
    def testParseGTestListTests_simple(self):
        raw_output = [
            'TestCaseOne.',
            '  testOne',
            '  testTwo',
            'TestCaseTwo.',
            '  testThree',
            '  testFour',
        ]
        actual = gtest_test_instance.ParseGTestListTests(raw_output)
        expected = [
            'TestCaseOne.testOne',
            'TestCaseOne.testTwo',
            'TestCaseTwo.testThree',
            'TestCaseTwo.testFour',
        ]
        self.assertEqual(expected, actual)

    def testParseGTestListTests_typeParameterized_old(self):
        raw_output = [
            'TPTestCase/WithTypeParam/0.',
            '  testOne',
            '  testTwo',
        ]
        actual = gtest_test_instance.ParseGTestListTests(raw_output)
        expected = [
            'TPTestCase/WithTypeParam/0.testOne',
            'TPTestCase/WithTypeParam/0.testTwo',
        ]
        self.assertEqual(expected, actual)

    def testParseGTestListTests_typeParameterized_new(self):
        raw_output = [
            'TPTestCase/WithTypeParam/0.  # TypeParam = TypeParam0',
            '  testOne',
            '  testTwo',
        ]
        actual = gtest_test_instance.ParseGTestListTests(raw_output)
        expected = [
            'TPTestCase/WithTypeParam/0.testOne',
            'TPTestCase/WithTypeParam/0.testTwo',
        ]
        self.assertEqual(expected, actual)

    def testParseGTestListTests_valueParameterized_old(self):
        raw_output = [
            'VPTestCase.',
            '  testWithValueParam/0',
            '  testWithValueParam/1',
        ]
        actual = gtest_test_instance.ParseGTestListTests(raw_output)
        expected = [
            'VPTestCase.testWithValueParam/0',
            'VPTestCase.testWithValueParam/1',
        ]
        self.assertEqual(expected, actual)

    def testParseGTestListTests_valueParameterized_new(self):
        raw_output = [
            'VPTestCase.',
            '  testWithValueParam/0  # GetParam() = 0',
            '  testWithValueParam/1  # GetParam() = 1',
        ]
        actual = gtest_test_instance.ParseGTestListTests(raw_output)
        expected = [
            'VPTestCase.testWithValueParam/0',
            'VPTestCase.testWithValueParam/1',
        ]
        self.assertEqual(expected, actual)

    def testParseGTestListTests_emptyTestName(self):
        raw_output = [
            'TestCase.',
            '  ',
            '  nonEmptyTestName',
        ]
        actual = gtest_test_instance.ParseGTestListTests(raw_output)
        expected = [
            'TestCase.nonEmptyTestName',
        ]
        self.assertEqual(expected, actual)

    def testParseGTestOutput_pass(self):
        raw_output = [
            '[ RUN      ] FooTest.Bar',
            '[       OK ] FooTest.Bar (1 ms)',
        ]
        actual = gtest_test_instance.ParseGTestOutput(raw_output, None, None)
        self.assertEqual(1, len(actual))
        self.assertEqual('FooTest.Bar', actual[0].GetName())
        self.assertEqual(1, actual[0].GetDuration())
        self.assertEqual(base_test_result.ResultType.PASS, actual[0].GetType())

    def testParseGTestOutput_fail(self):
        raw_output = [
            '[ RUN      ] FooTest.Bar',
            '[   FAILED ] FooTest.Bar (1 ms)',
        ]
        actual = gtest_test_instance.ParseGTestOutput(raw_output, None, None)
        self.assertEqual(1, len(actual))
        self.assertEqual('FooTest.Bar', actual[0].GetName())
        self.assertEqual(1, actual[0].GetDuration())
        self.assertEqual(base_test_result.ResultType.FAIL, actual[0].GetType())

    def testParseGTestOutput_failureSummaryBetweenInvocations(self):
        raw_output = [
            '>>ScopedMainEntryLogger',
            '[ RUN      ] FooTest.Fails',
            '[   FAILED ] FooTest.Fails (1 ms)',
            '[  FAILED  ] 1 test, listed below:',
            '[  FAILED  ] FooTest.Fails',
            '<<ScopedMainEntryLogger',
            '>>ScopedMainEntryLogger',
            '[ RUN      ] FooTest.Passes',
            '[       OK ] FooTest.Passes (2 ms)',
            '<<ScopedMainEntryLogger',
        ]
        actual = gtest_test_instance.ParseGTestOutput(raw_output, None, None)

        self.assertEqual(2, len(actual))
        self.assertEqual('FooTest.Fails', actual[0].GetName())
        self.assertEqual(base_test_result.ResultType.FAIL, actual[0].GetType())
        self.assertEqual('FooTest.Passes', actual[1].GetName())
        self.assertEqual(base_test_result.ResultType.PASS, actual[1].GetType())

    def testParseGTestOutput_crash(self):
        raw_output = [
            '[ RUN      ] FooTest.Bar',
            '[  CRASHED ] FooTest.Bar (1 ms)',
        ]
        actual = gtest_test_instance.ParseGTestOutput(raw_output, None, None)
        self.assertEqual(1, len(actual))
        self.assertEqual('FooTest.Bar', actual[0].GetName())
        self.assertEqual(1, actual[0].GetDuration())
        self.assertEqual(base_test_result.ResultType.CRASH, actual[0].GetType())

    def testParseGTestOutput_errorCrash(self):
        raw_output = [
            '[ RUN      ] FooTest.Bar',
            '[ERROR:blah] Currently running: FooTest.Bar',
        ]
        actual = gtest_test_instance.ParseGTestOutput(raw_output, None, None)
        self.assertEqual(1, len(actual))
        self.assertEqual('FooTest.Bar', actual[0].GetName())
        self.assertIsNone(actual[0].GetDuration())
        self.assertEqual(base_test_result.ResultType.CRASH, actual[0].GetType())

    def testParseGTestOutput_fatalDcheck(self):
        raw_output = [
            '[ RUN      ] FooTest.Bar',
            '[0324/183029.116334:FATAL:test_timeouts.cc(103)] Check failed: !init',
        ]
        actual = gtest_test_instance.ParseGTestOutput(raw_output, None, None)
        self.assertEqual(1, len(actual))
        self.assertEqual('FooTest.Bar', actual[0].GetName())
        self.assertIsNone(actual[0].GetDuration())
        self.assertEqual(base_test_result.ResultType.CRASH, actual[0].GetType())

    def testParseGTestOutput_crashWithoutCheckOrErrorMessage(self):
        """Regression test for https://crbug.com/355630342."""
        raw_output = [
            '>>ScopedMainEntryLogger',
            '[ RUN      ] FooTest.WillCrashSuddenly',
            'BrowserTestBase received signal: Segmentation fault. Backtrace:',
            '<fake backtrace line>',
            '>>ScopedMainEntryLogger',
            'Note: Google Test filter = FooTest.DoNotConsume',
            '[ RUN      ] FooTest.DoNotConsume',
            '[       OK ] FooTest.DoNotConsume (1 ms)',
            '<<ScopedMainEntryLogger',
        ]
        actual = gtest_test_instance.ParseGTestOutput(raw_output, None, None)
        self.assertEqual(2, len(actual))

        self.assertEqual('FooTest.WillCrashSuddenly', actual[0].GetName())
        self.assertIsNone(actual[0].GetDuration())
        self.assertEqual(base_test_result.ResultType.CRASH, actual[0].GetType())
        self.assertEqual(
            [
                '[ RUN      ] FooTest.WillCrashSuddenly',
                'BrowserTestBase received signal: Segmentation fault. Backtrace:',
                '<fake backtrace line>',
            ],
            actual[0].GetLog().splitlines(),
        )

        self.assertEqual('FooTest.DoNotConsume', actual[1].GetName())
        self.assertEqual(1, actual[1].GetDuration())
        self.assertEqual(base_test_result.ResultType.PASS, actual[1].GetType())
        self.assertEqual(
            [
                '[ RUN      ] FooTest.DoNotConsume',
                '[       OK ] FooTest.DoNotConsume (1 ms)',
            ],
            actual[1].GetLog().splitlines(),
        )

    def testParseGTestOutput_unknown(self):
        raw_output = [
            '[ RUN      ] FooTest.Bar',
        ]
        actual = gtest_test_instance.ParseGTestOutput(raw_output, None, None)
        self.assertEqual(1, len(actual))
        self.assertEqual('FooTest.Bar', actual[0].GetName())
        self.assertEqual(0, actual[0].GetDuration())
        self.assertEqual(base_test_result.ResultType.CRASH, actual[0].GetType())

    def testParseGTestOutput_nonterminalUnknown(self):
        raw_output = [
            '[ RUN      ] FooTest.Bar',
            '[ RUN      ] FooTest.Baz',
            '[       OK ] FooTest.Baz (1 ms)',
        ]
        actual = gtest_test_instance.ParseGTestOutput(raw_output, None, None)
        self.assertEqual(2, len(actual))

        self.assertEqual('FooTest.Bar', actual[0].GetName())
        self.assertEqual(0, actual[0].GetDuration())
        self.assertEqual(base_test_result.ResultType.CRASH, actual[0].GetType())

        self.assertEqual('FooTest.Baz', actual[1].GetName())
        self.assertEqual(1, actual[1].GetDuration())
        self.assertEqual(base_test_result.ResultType.PASS, actual[1].GetType())

    def testParseGTestOutput_deathTestCrashOk(self):
        raw_output = [
            '[ RUN      ] FooTest.Bar',
            '[ CRASHED      ]',
            '[       OK ] FooTest.Bar (1 ms)',
        ]
        actual = gtest_test_instance.ParseGTestOutput(raw_output, None, None)
        self.assertEqual(1, len(actual))

        self.assertEqual('FooTest.Bar', actual[0].GetName())
        self.assertEqual(1, actual[0].GetDuration())
        self.assertEqual(base_test_result.ResultType.PASS, actual[0].GetType())

    def testParseGTestOutput_typeParameterized(self):
        raw_output = [
            '[ RUN      ] Baz/FooTest.Bar/0',
            '[   FAILED ] Baz/FooTest.Bar/0, where TypeParam =  (1 ms)',
        ]
        actual = gtest_test_instance.ParseGTestOutput(raw_output, None, None)
        self.assertEqual(1, len(actual))
        self.assertEqual('Baz/FooTest.Bar/0', actual[0].GetName())
        self.assertEqual(1, actual[0].GetDuration())
        self.assertEqual(base_test_result.ResultType.FAIL, actual[0].GetType())

    def testParseGTestOutput_valueParameterized(self):
        raw_output = [
            '[ RUN      ] Baz/FooTest.Bar/0',
            '[   FAILED ] Baz/FooTest.Bar/0,'
            + ' where GetParam() = 4-byte object <00-00 00-00> (1 ms)',
        ]
        actual = gtest_test_instance.ParseGTestOutput(raw_output, None, None)
        self.assertEqual(1, len(actual))
        self.assertEqual('Baz/FooTest.Bar/0', actual[0].GetName())
        self.assertEqual(1, actual[0].GetDuration())
        self.assertEqual(base_test_result.ResultType.FAIL, actual[0].GetType())

    def testParseGTestOutput_typeAndValueParameterized(self):
        raw_output = [
            '[ RUN      ] Baz/FooTest.Bar/0',
            '[   FAILED ] Baz/FooTest.Bar/0,'
            + ' where TypeParam =  and GetParam() =  (1 ms)',
        ]
        actual = gtest_test_instance.ParseGTestOutput(raw_output, None, None)
        self.assertEqual(1, len(actual))
        self.assertEqual('Baz/FooTest.Bar/0', actual[0].GetName())
        self.assertEqual(1, actual[0].GetDuration())
        self.assertEqual(base_test_result.ResultType.FAIL, actual[0].GetType())

    def testParseGTestOutput_skippedTest(self):
        raw_output = [
            '[ RUN      ] FooTest.Bar',
            '[  SKIPPED ] FooTest.Bar (1 ms)',
        ]
        actual = gtest_test_instance.ParseGTestOutput(raw_output, None, None)
        self.assertEqual(1, len(actual))
        self.assertEqual('FooTest.Bar', actual[0].GetName())
        self.assertEqual(1, actual[0].GetDuration())
        self.assertEqual(base_test_result.ResultType.SKIP, actual[0].GetType())

    def testParseGTestXML_none(self):
        actual = gtest_test_instance.ParseGTestXML(None)
        self.assertEqual([], actual)

    def testParseGTestJSON_none(self):
        actual = gtest_test_instance.ParseGTestJSON(None)
        self.assertEqual([], actual)

    def testParseGTestJSON_example(self):
        raw_json = """
      {
        "tests": {
          "mojom_tests": {
            "parse": {
              "ast_unittest": {
                "ASTTest": {
                  "testNodeBase": {
                    "expected": "PASS",
                    "actual": "PASS",
                    "artifacts": {
                      "screenshot": ["screenshots/page.png"]
                    }
                  }
                }
              }
            }
          }
        },
        "interrupted": false,
        "path_delimiter": ".",
        "version": 3,
        "seconds_since_epoch": 1406662283.764424,
        "num_failures_by_type": {
          "FAIL": 0,
          "PASS": 1
        },
        "artifact_types": {
          "screenshot": "image/png"
        }
      }"""
        actual = gtest_test_instance.ParseGTestJSON(raw_json)
        self.assertEqual(1, len(actual))
        self.assertEqual(
            'mojom_tests.parse.ast_unittest.ASTTest.testNodeBase',
            actual[0].GetName(),
        )
        self.assertEqual(base_test_result.ResultType.PASS, actual[0].GetType())

    def testParseGTestJSON_skippedTest_example(self):
        raw_json = """
      {
        "tests": {
          "mojom_tests": {
            "parse": {
              "ast_unittest": {
                "ASTTest": {
                  "testNodeBase": {
                    "expected": "SKIP",
                    "actual": "SKIP"
                  }
                }
              }
            }
          }
        },
        "interrupted": false,
        "path_delimiter": ".",
        "version": 3,
        "seconds_since_epoch": 1406662283.764424,
        "num_failures_by_type": {
          "SKIP": 1
        }
      }"""
        actual = gtest_test_instance.ParseGTestJSON(raw_json)
        self.assertEqual(1, len(actual))
        self.assertEqual(
            'mojom_tests.parse.ast_unittest.ASTTest.testNodeBase',
            actual[0].GetName(),
        )
        self.assertEqual(base_test_result.ResultType.SKIP, actual[0].GetType())

    def testParseGTestListTestsJSON_example(self):
        actual = gtest_test_instance.ParseGTestListTestsJSON(None)
        self.assertEqual({}, actual)

        actual = gtest_test_instance.ParseGTestListTestsJSON('invalid json')
        self.assertEqual({}, actual)

        raw_json = """
      {
        "testsuites": [
          {
            "name": "SuiteOne",
            "testsuite": [
              {
                "name": "TestOne",
                "file": "../../path/to/file_one.cc",
                "line": 10
              },
              {
                "name": "TestTwo",
                "file": "path/to/file_two.cc",
                "line": 20
              }
            ]
          },
          {
            "name": "SuiteTwo",
            "testsuite": [
              {
                "name": "TestThree",
                "file": "../../path/to/file_three.cc",
                "line": 30
              }
            ]
          }
        ]
      }"""
        actual = gtest_test_instance.ParseGTestListTestsJSON(raw_json)
        expected = {
            'SuiteOne.TestOne': '//path/to/file_one.cc',
            'SuiteOne.TestTwo': 'path/to/file_two.cc',
            'SuiteTwo.TestThree': '//path/to/file_three.cc',
        }
        self.assertEqual(expected, actual)

    def testTestNameWithoutDisabledPrefix_disabled(self):
        test_name_list = [
            'A.DISABLED_B',
            'DISABLED_A.B',
            'DISABLED_A.DISABLED_B',
        ]
        for test_name in test_name_list:
            actual = gtest_test_instance.TestNameWithoutDisabledPrefix(
                test_name
            )
            expected = 'A.B'
            self.assertEqual(expected, actual)

    def testTestNameWithoutDisabledPrefix_flaky(self):
        test_name_list = [
            'A.FLAKY_B',
            'FLAKY_A.B',
            'FLAKY_A.FLAKY_B',
        ]
        for test_name in test_name_list:
            actual = gtest_test_instance.TestNameWithoutDisabledPrefix(
                test_name
            )
            expected = 'A.B'
            self.assertEqual(expected, actual)

    def testTestNameWithoutDisabledPrefix_notDisabledOrFlaky(self):
        test_name = 'A.B'
        actual = gtest_test_instance.TestNameWithoutDisabledPrefix(test_name)
        expected = 'A.B'
        self.assertEqual(expected, actual)

    def testTestNameWithoutPrefix(self):
        test_name_list = [
            'A.DISABLED_B',
            'DISABLED_A.B',
            'DISABLED_A.DISABLED_B',
            'A.FLAKY_B',
            'FLAKY_A.B',
            'FLAKY_A.FLAKY_B',
            'A.PRE_B',
            'A.PRE_PRE_B',
            'A.DISABLED_PRE_B',
            'A.DISABLED_PRE_PRE_B',
            'DISABLED_A.DISABLED_PRE_B',
            'DISABLED_A.DISABLED_PRE_PRE_B',
        ]
        for test_name in test_name_list:
            actual = gtest_test_instance.TestNameWithoutPrefixes(test_name)
            expected = 'A.B'
            self.assertEqual(expected, actual)

    def testTestNameWithPrePrefix(self):
        test_data = [
            ('A.B', 'A.PRE_B'),
            ('A.PRE_B', 'A.PRE_PRE_B'),
            ('A.DISABLED_B', 'A.PRE_B'),
            ('A.DISABLED_PRE_B', 'A.PRE_PRE_B'),
        ]
        for test_name, expected in test_data:
            actual = gtest_test_instance.TestNameWithPrePrefix(test_name)
            self.assertEqual(expected, actual)

    def testIsPreTest(self):
        test_data = [
            ('A.PRE_B', True),
            ('A.PRE_PRE_B', True),
            ('A.DISABLED_PRE_B', True),
            ('A.DISABLED_PRE_PRE_B', True),
            ('A.B', False),
            ('A.DISABLED_B', False),
        ]
        for test_name, expected in test_data:
            actual = gtest_test_instance.IsPreTest(test_name)
            self.assertEqual(expected, actual)

    def testFilterTestNames_withPrePrefixStripping(self):
        test_list = [
            'Suite.Test',
            'Suite.PRE_Test',
            'Suite.PRE_PRE_Test',
            'Other.Test',
        ]
        actual = gtest_test_instance.unittest_util.FilterTestNames(
            test_list, 'Suite.Test', gtest_test_instance.TestNameWithoutPrefixes
        )
        expected = ['Suite.Test', 'Suite.PRE_Test', 'Suite.PRE_PRE_Test']
        self.assertEqual(expected, actual)

        actual = gtest_test_instance.unittest_util.FilterTestNames(
            test_list,
            'Suite.PRE_Test',
            gtest_test_instance.TestNameWithoutPrefixes,
        )
        expected = ['Suite.PRE_Test']
        self.assertEqual(expected, actual)

        actual = gtest_test_instance.unittest_util.FilterTestNames(
            test_list,
            '-Suite.Test',
            gtest_test_instance.TestNameWithoutPrefixes,
        )
        expected = ['Other.Test']
        self.assertEqual(expected, actual)

    def _createTestInstance(
        self,
        temp_dir,
        gtest_filters,
        suite_name='test_suite',
        run_disabled=False,
        runtime_deps_path=None,
        device_data_filters=None,
        delegate=None,
    ):
        exe_dist_dir = os.path.join(temp_dir, f'{suite_name}__dist')
        os.makedirs(exe_dist_dir, exist_ok=True)
        args = mock.MagicMock()
        args.suite_name = [suite_name]
        args.executable_dist_dir = exe_dist_dir
        args.test_launcher_batch_limit = None
        args.additional_apks = []
        args.app_data_files = None
        args.command_line_flags = None
        args.device_flags_file = None
        args.run_disabled = run_disabled
        args.gtest_filter = None
        args.test_filter_files = None
        args.wait_for_java_debugger = False
        args.proguard_mapping_path = None
        args.runtime_deps_path = runtime_deps_path
        args.device_data_filters = device_data_filters
        with (
            mock.patch(
                'pylib.constants.GetOutDirectory', return_value=temp_dir
            ),
            mock.patch(
                'pylib.utils.test_filter.InitializeFiltersFromArgs',
                return_value=gtest_filters,
            ),
        ):
            return gtest_test_instance.GtestTestInstance(
                args, delegate or mock.MagicMock(), lambda msg: self.fail(msg)
            )

    def testSetUp_passesDeviceDataFilters(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            runtime_deps_path = os.path.join(temp_dir, 'test.runtime_deps')
            device_data_filters = ['-//content/test/data/gpu/*']
            delegate = mock.MagicMock(return_value=[('host/a', 'dev/a')])
            instance = self._createTestInstance(
                temp_dir,
                [],
                suite_name='crashpad_tests',
                runtime_deps_path=runtime_deps_path,
                device_data_filters=device_data_filters,
                delegate=delegate,
            )
            instance.SetUp()
            delegate.assert_called_once_with(
                runtime_deps_path,
                device_data_filters=device_data_filters,
            )
            self.assertEqual(
                instance.GetDataDependencies(), [('host/a', 'dev/a')]
            )

    def testFilterTests_disabledAndFlakyHint(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            instance = self._createTestInstance(
                temp_dir, ['Suite.Test2:Suite.Test1'], run_disabled=False
            )
            test_list = [
                'Suite.Test1',
                'Suite.PRE_Test1',
                'Suite.Test2',
                'Suite.DISABLED_Test2',
                'Suite.FLAKY_Test1',
                'Suite.DISABLED_Test3',
                'Suite.DISABLED_PRE_Test1',
                'Suite.Other',
            ]
            with mock.patch(
                'pylib.base.test_run.ShowDisabledTestsHint'
            ) as mock_hint:
                actual = instance.FilterTests(test_list)
            self.assertEqual(
                actual, ['Suite.Test2', 'Suite.Test1', 'Suite.PRE_Test1']
            )
            mock_hint.assert_called_once_with(count=3)

    def testFilterTests_runDisabledAndMultipleFilters(self):
        with tempfile.TemporaryDirectory() as temp_dir:
            instance = self._createTestInstance(
                temp_dir,
                ['Suite.*', '-Suite.PRE_Test1'],
                run_disabled=True,
            )
            test_list = [
                'Suite.Test1',
                'Suite.PRE_Test1',
                'Suite.DISABLED_Test2',
                'Suite.DISABLED_PRE_Test1',
                'Suite.FLAKY_Test3',
                'Other.Test1',
            ]
            with mock.patch(
                'pylib.base.test_run.ShowDisabledTestsHint'
            ) as mock_hint:
                actual = instance.FilterTests(
                    test_list, disabled_prefixes=['DISABLED_']
                )
            self.assertEqual(
                actual,
                [
                    'Suite.Test1',
                    'Suite.FLAKY_Test3',
                    'Suite.DISABLED_Test2',
                ],
            )
            mock_hint.assert_not_called()


if __name__ == '__main__':
    unittest.main(verbosity=2)
