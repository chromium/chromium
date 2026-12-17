# Copyright 2014 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.


import html.parser
import json
import logging
import os
import re
import tempfile
import threading
import xml.etree.ElementTree

from devil.android import apk_helper
from pylib import constants
from pylib.constants import host_paths
from pylib.base import base_test_result
from pylib.base import test_instance
from pylib.base import test_run
from pylib.symbols import deobfuscator
from pylib.symbols import stack_symbolizer
from pylib.utils import test_filter

with host_paths.SysPath(host_paths.BUILD_UTIL_PATH):
    from lib.common import unittest_util

BROWSER_TEST_SUITES = [
    'android_browsertests',
    'android_sync_integration_tests',
    'components_browsertests',
    'content_browsertests',
]

# The max number of tests to run on a batch during the test run.
MAX_BATCH_SIZE = 256

# Browser tests run each test in its own process, so are much slower than other
# gtests. Batches must complete within the batch timeout (10x --shard-timeout).
_BROWSER_TEST_MAX_BATCH_SIZE = 64

RUN_IN_SUB_THREAD_TEST_SUITES = [
    # Multiprocess tests should be run outside of the main thread.
    'base_unittests',  # file_locking_unittest.cc uses a child process.
    'gwp_asan_unittests',
    'ipc_perftests',
    'ipc_tests',
    'mojo_perftests',
    'mojo_unittests',
    'net_unittests',
]


_EXTRA_NATIVE_TEST_ACTIVITY = (
    'org.chromium.native_test.NativeTestInstrumentationTestRunner.'
    'NativeTestActivity'
)
_EXTRA_RUN_IN_SUB_THREAD = 'org.chromium.native_test.NativeTest.RunInSubThread'
EXTRA_SHARD_NANO_TIMEOUT = (
    'org.chromium.native_test.NativeTestInstrumentationTestRunner.'
    'ShardNanoTimeout'
)
_EXTRA_SHARD_SIZE_LIMIT = (
    'org.chromium.native_test.NativeTestInstrumentationTestRunner.'
    'ShardSizeLimit'
)

_PREFIX_DISABLED = 'DISABLED_'
_PREFIX_FLAKY = 'FLAKY_'
_PREFIX_PRE = 'PRE_'

# TODO(jbudorick): Remove these once we're no longer parsing stdout to generate
# results.
_RE_TEST_STATUS = re.compile(
    # Test state.
    r'\[ +((?:RUN)|(?:FAILED)|(?:OK)|(?:CRASHED)|(?:SKIPPED)) +\] ?'
    # Test name.
    r'([^ ]+)?'
    # Optional parameters.
    r'(?:, where'
    #   Type parameter
    r'(?: TypeParam = [^()]*(?: and)?)?'
    #   Value parameter
    r'(?: GetParam\(\) = [^()]*)?'
    # End of optional parameters.
    ')?'
    # Optional test execution time.
    r'(?: \((\d+) ms\))?$'
)
# Crash detection constants.
_RE_TEST_ERROR = re.compile(
    r'FAILURES!!! Tests run: \d+,'
    r' Failures: \d+, Errors: 1'
)
_RE_TEST_CURRENTLY_RUNNING = re.compile(
    r'\[.*ERROR:.*?\] Currently running: (.*)'
)
_RE_TEST_DCHECK_FATAL = re.compile(r'\[.*:FATAL:.*\] (.*)')

# Detect a new launcher invocation. When encountered, the output parser will
# stop recording logs for a suddenly crashed test (if one was running) in the
# previous invocation.
_RE_LAUNCHER_MAIN_START = re.compile(r'>>ScopedMainEntryLogger')

# Regex that matches the printout when there are test failures.
# matches "[  FAILED  ] 1 test, listed below:"
_RE_ANY_TESTS_FAILED = re.compile(r'\[ +FAILED +\].*listed below')

# Detect stack line in stdout.
_STACK_LINE_RE = re.compile(r'\s*#\d+')


def ParseGTestListTests(raw_list):
    """Parses a raw test list as provided by --gtest_list_tests.

    Args:
      raw_list: The raw test listing with the following format:

      IPCChannelTest.
        SendMessageInChannelConnected
      IPCSyncChannelTest.
        Simple
        DISABLED_SendWithTimeoutMixedOKAndTimeout

    Returns:
      A list of all tests. For the above raw listing:

      [IPCChannelTest.SendMessageInChannelConnected, IPCSyncChannelTest.Simple,
       IPCSyncChannelTest.DISABLED_SendWithTimeoutMixedOKAndTimeout]
    """
    ret = []
    current = ''
    for test in raw_list:
        if not test:
            continue
        if not test.startswith(' '):
            test_case = test.split()[0]
            if test_case.endswith('.'):
                current = test_case
        else:
            test = test.strip()
            if test and 'YOU HAVE' not in test:
                test_name = test.split()[0]
                ret += [current + test_name]
    return ret


def ParseGTestOutput(output, symbolizer, device_abi):
    """Parses raw gtest output and returns a list of results.

    Args:
      output: A list of output lines.
      symbolizer: The symbolizer used to symbolize stack.
      device_abi: Device abi that is needed for symbolization.
    Returns:
      A list of base_test_result.BaseTestResults.
    """
    duration = 0
    fallback_result_type = None
    log = []
    stack = []
    result_type = None
    results = []
    test_name = None
    skipping_failure_summary = False

    def symbolize_stack_and_merge_with_log():
        log_string = '\n'.join(log or [])
        if not stack:
            stack_string = ''
        else:
            stack_string = '\n'.join(
                symbolizer.ExtractAndResolveNativeStackTraces(stack, device_abi)
            )
        return '%s\n%s' % (log_string, stack_string)

    def handle_possibly_unknown_test():
        if test_name is not None:
            results.append(
                base_test_result.BaseTestResult(
                    TestNameWithoutDisabledPrefix(test_name),
                    # If we get here, that means we started a test, but it did not
                    # produce a definitive test status output, so assume it crashed.
                    # crbug/1191716
                    fallback_result_type or base_test_result.ResultType.CRASH,
                    duration,
                    log=symbolize_stack_and_merge_with_log(),
                )
            )

    for l in output:  # noqa: E741
        matcher = _RE_TEST_STATUS.match(l)
        launcher_main_start_match = _RE_LAUNCHER_MAIN_START.match(l)
        if skipping_failure_summary:
            if not launcher_main_start_match:
                continue
            skipping_failure_summary = False
        if matcher:
            if matcher.group(1) == 'RUN':
                handle_possibly_unknown_test()
                duration = 0
                fallback_result_type = None
                log = []
                stack = []
                result_type = None
            elif matcher.group(1) == 'OK':
                result_type = base_test_result.ResultType.PASS
            elif matcher.group(1) == 'SKIPPED':
                result_type = base_test_result.ResultType.SKIP
            elif matcher.group(1) == 'FAILED':
                result_type = base_test_result.ResultType.FAIL
            elif matcher.group(1) == 'CRASHED':
                fallback_result_type = base_test_result.ResultType.CRASH
            # Be aware that test name and status might not appear on same line.
            test_name = matcher.group(2) if matcher.group(2) else test_name
            duration = int(matcher.group(3)) if matcher.group(3) else 0

        else:
            # Can possibly add more matchers, such as different results from DCHECK.
            currently_running_matcher = _RE_TEST_CURRENTLY_RUNNING.match(l)
            dcheck_matcher = _RE_TEST_DCHECK_FATAL.match(l)

            if currently_running_matcher:
                test_name = currently_running_matcher.group(1)
                result_type = base_test_result.ResultType.CRASH
                duration = (
                    None  # Don't know. Not using 0 as this is unknown vs 0.
                )
            elif dcheck_matcher or launcher_main_start_match:
                result_type = base_test_result.ResultType.CRASH
                duration = (
                    None  # Don't know.  Not using 0 as this is unknown vs 0.
                )

        if not launcher_main_start_match:
            log.append(l)
            if not matcher and _STACK_LINE_RE.match(l):
                stack.append(l)

        if _RE_ANY_TESTS_FAILED.match(l):
            # Android browser tests concatenate multiple launcher invocations.
            # Ignore this invocation's summary without dropping later results.
            skipping_failure_summary = True
            continue

        if result_type and test_name:
            # Don't bother symbolizing output if the test passed.
            if result_type == base_test_result.ResultType.PASS:
                stack = []
            results.append(
                base_test_result.BaseTestResult(
                    TestNameWithoutDisabledPrefix(test_name),
                    result_type,
                    duration,
                    log=symbolize_stack_and_merge_with_log(),
                )
            )
            test_name = None

    handle_possibly_unknown_test()

    return results


def ParseGTestXML(xml_content):
    """Parse gtest XML result."""
    results = []
    if not xml_content:
        return results

    html_parser = html.parser.HTMLParser()

    testsuites = xml.etree.ElementTree.fromstring(xml_content)
    for testsuite in testsuites:
        suite_name = testsuite.attrib['name']
        for testcase in testsuite:
            case_name = testcase.attrib['name']
            result_type = base_test_result.ResultType.PASS
            log = []
            for failure in testcase:
                result_type = base_test_result.ResultType.FAIL
                log.append(html_parser.unescape(failure.attrib['message']))

            results.append(
                base_test_result.BaseTestResult(
                    '%s.%s'
                    % (suite_name, TestNameWithoutDisabledPrefix(case_name)),
                    result_type,
                    int(float(testcase.attrib['time']) * 1000),
                    log=('\n'.join(log) if log else ''),
                )
            )

    return results


def ParseGTestJSON(json_content):
    """Parse results in the JSON Test Results format."""
    results = []
    if not json_content:
        return results

    json_data = json.loads(json_content)

    openstack = list(json_data['tests'].items())

    while openstack:
        name, value = openstack.pop()

        if 'expected' in value and 'actual' in value:
            if value['actual'] == 'PASS':
                result_type = base_test_result.ResultType.PASS
            elif value['actual'] == 'SKIP':
                result_type = base_test_result.ResultType.SKIP
            elif value['actual'] == 'CRASH':
                result_type = base_test_result.ResultType.CRASH
            elif value['actual'] == 'TIMEOUT':
                result_type = base_test_result.ResultType.TIMEOUT
            else:
                result_type = base_test_result.ResultType.FAIL
            results.append(base_test_result.BaseTestResult(name, result_type))
        else:
            openstack += [("%s.%s" % (name, k), v) for k, v in value.items()]

    return results


def ParseGTestListTestsJSON(json_content):
    """Parses the list of tests in JSON format.

    See PrintJsonTestList() in googletest/src/gtest.cc for the format of this
    JSON.

    Args:
      json_content: The JSON content as a string.

    Returns:
      A dict mapping test names to a dict containing 'file' and 'line'.
    """
    test_locations = {}
    if not json_content:
        return test_locations

    try:
        json_data = json.loads(json_content)
    except ValueError:
        logging.warning('Failed to parse gtest list tests JSON.')
        return test_locations

    for suite in json_data.get('testsuites', []):
        suite_name = suite.get('name')
        for test in suite.get('testsuite', []):
            test_name = test.get('name')
            file_name = test.get('file')
            if suite_name and test_name and file_name:
                # Gtest JSON 'file' paths are often relative to the build directory.
                # We want to normalize them to be relative to the source root.
                if file_name.startswith('../../'):
                    file_name = file_name.replace('../../', '//', 1)
                test_locations[f'{suite_name}.{test_name}'] = file_name
    return test_locations


def _TestNameWithoutPrefix(full_test_name, prefixes):
    """Get full test name without any prefix from the given list of prefixes.

    Args:
      full_test_name: A string containing the full name of a test, e.g.
          TestSuite1.TestName1
      prefixes: A list of prefixes to remove from the test name.
    Returns:
      A full test name without any given prefix.
    """
    for prefix in prefixes:
        full_test_name = full_test_name.replace(prefix, '')
    return full_test_name


def TestNameWithoutDisabledPrefix(full_test_name):
    """Get full test name without disabled prefixes 'DISABLED_' or 'FLAKY_'."""
    return _TestNameWithoutPrefix(
        full_test_name, [_PREFIX_DISABLED, _PREFIX_FLAKY]
    )


def TestNameWithoutPrefixes(full_test_name):
    """Get full test name without prefixes 'DISABLED_', 'FLAKY_', or 'PRE_'."""
    return _TestNameWithoutPrefix(
        full_test_name, [_PREFIX_DISABLED, _PREFIX_FLAKY, _PREFIX_PRE]
    )


def TestNameWithPrePrefix(full_test_name):
    """Get full test name with PRE_ added to the test name.

    Note that the DISABLED_ prefix will be stripped if present.

    For example:
     - TestSuite1.TestName1 -> TestSuite1.PRE_TestName1
     - TestSuite1.PRE_TestName2 -> TestSuite1.PRE_PRE_TestName2
     - TestSuite1.DISABLED_TestName3 -> TestSuite1.PRE_TestName3
    """
    full_test_name = TestNameWithoutDisabledPrefix(full_test_name)
    test_suite, test_name = full_test_name.split('.', maxsplit=1)
    return f'{test_suite}.{_PREFIX_PRE}{test_name}'


def IsPreTest(full_test_name):
    """Check if a full test name is a PRE_ test.

    Since both of the following are valid PRE_ tests, we just check if PRE_ exists
    in the test name:
     - TestSuite1.PRE_TestName2
     - TestSuite1.DISABLED_PRE_TestName3
    """
    _, test_name = full_test_name.split('.', maxsplit=1)
    return _PREFIX_PRE in test_name


class GtestTestInstance(test_instance.TestInstance):
    def __init__(self, args, data_deps_delegate, error_func):
        super().__init__()
        # TODO(jbudorick): Support multiple test suites.
        if len(args.suite_name) > 1:
            raise ValueError(
                'Platform mode currently supports only 1 gtest suite'
            )
        self._additional_apks = []
        self._coverage_dir = args.coverage_dir
        self._exe_dist_dir = None
        self._external_shard_index = args.test_launcher_shard_index
        self._extract_test_list_from_filter = args.extract_test_list_from_filter
        self._filter_tests_lock = threading.Lock()
        self._gs_test_artifacts_bucket = args.gs_test_artifacts_bucket
        self._isolated_script_test_output = args.isolated_script_test_output
        self._isolated_script_test_perf_output = (
            args.isolated_script_test_perf_output
        )
        self._render_test_output_dir = args.render_test_output_dir
        self._shard_timeout = args.shard_timeout
        self._store_tombstones = args.store_tombstones
        self._suite = args.suite_name[0]
        self._total_external_shards = args.test_launcher_total_shards
        self._wait_for_java_debugger = args.wait_for_java_debugger
        self._use_existing_test_data = args.use_existing_test_data
        self._deploy_mock_openxr_runtime = args.deploy_mock_openxr_runtime
        self._proguard_mapping_path = args.proguard_mapping_path
        self._deobfuscator = None

        # GYP:
        if args.executable_dist_dir:
            self._exe_dist_dir = os.path.abspath(args.executable_dist_dir)
        else:
            # TODO(agrieve): Remove auto-detection once recipes pass flag explicitly.
            exe_dist_dir = os.path.join(
                constants.GetOutDirectory(), '%s__dist' % self._suite
            )

            if os.path.exists(exe_dist_dir):
                self._exe_dist_dir = exe_dist_dir

        max_batch_size = MAX_BATCH_SIZE
        if self._suite in BROWSER_TEST_SUITES:
            max_batch_size = _BROWSER_TEST_MAX_BATCH_SIZE
        self._test_launcher_batch_limit = max_batch_size
        if (
            args.test_launcher_batch_limit
            and 0 < args.test_launcher_batch_limit < max_batch_size
        ):
            self._test_launcher_batch_limit = args.test_launcher_batch_limit

        apk_path = os.path.join(
            constants.GetOutDirectory(),
            '%s_apk' % self._suite,
            '%s-debug.apk' % self._suite,
        )
        if not os.path.exists(apk_path):
            self._apk_helper = None
        else:
            self._apk_helper = apk_helper.ApkHelper(apk_path)
            self._extras = {
                _EXTRA_NATIVE_TEST_ACTIVITY: self._apk_helper.GetActivityName(),
            }
            if args.timeout_scale and args.timeout_scale != 1:
                self._extras[_EXTRA_RUN_IN_SUB_THREAD] = 1

            if self._suite in RUN_IN_SUB_THREAD_TEST_SUITES:
                self._extras[_EXTRA_RUN_IN_SUB_THREAD] = 1
            if self._suite in BROWSER_TEST_SUITES:
                self._extras[_EXTRA_SHARD_SIZE_LIMIT] = 1
                self._extras[EXTRA_SHARD_NANO_TIMEOUT] = int(
                    1e9 * self._shard_timeout
                )
                self._shard_timeout = 10 * self._shard_timeout
            if args.wait_for_java_debugger:
                self._extras[EXTRA_SHARD_NANO_TIMEOUT] = int(1e15)  # Forever

        self._symbolizer = stack_symbolizer.Symbolizer(
            self._apk_helper.path if self._apk_helper else None
        )

        if not self._apk_helper and not self._exe_dist_dir:
            error_func('Could not find apk or executable for %s' % self._suite)

        for x in args.additional_apks:
            if not os.path.exists(x):
                error_func('Could not find additional APK: %s' % x)

            apk = apk_helper.ToHelper(x)
            self._additional_apks.append(apk)

        self._data_deps = []
        self._gtest_filters = test_filter.InitializeFiltersFromArgs(args)
        self._run_disabled = args.run_disabled
        self._run_pre_tests = args.run_pre_tests

        self._data_deps_delegate = data_deps_delegate
        self._runtime_deps_path = args.runtime_deps_path
        self._device_data_filters = args.device_data_filters
        if not self._runtime_deps_path:
            logging.warning('No data dependencies will be pushed.')

        if args.app_data_files:
            self._app_data_files = args.app_data_files
            if args.app_data_file_dir:
                self._app_data_file_dir = args.app_data_file_dir
            else:
                self._app_data_file_dir = tempfile.mkdtemp()
                logging.critical(
                    'Saving app files to %s', self._app_data_file_dir
                )
        else:
            self._app_data_files = None
            self._app_data_file_dir = None

        self._flags = None
        self._initializeCommandLineFlags(args)

        # TODO(jbudorick): Remove this once it's deployed.
        self._enable_xml_result_parsing = args.enable_xml_result_parsing

    def _initializeCommandLineFlags(self, args):
        self._flags = []
        if args.command_line_flags:
            self._flags.extend(args.command_line_flags)
        if args.device_flags_file:
            with open(args.device_flags_file) as f:
                stripped_lines = (l.strip() for l in f)  # noqa: E741
                self._flags.extend(flag for flag in stripped_lines if flag)
        if args.run_disabled:
            self._flags.append('--gtest_also_run_disabled_tests')

    @property
    def activity(self):
        return self._apk_helper and self._apk_helper.GetActivityName()

    @property
    def additional_apks(self):
        return self._additional_apks

    @property
    def apk(self):
        return self._apk_helper and self._apk_helper.path

    @property
    def apk_helper(self):
        return self._apk_helper

    @property
    def app_file_dir(self):
        return self._app_data_file_dir

    @property
    def app_files(self):
        return self._app_data_files

    @property
    def coverage_dir(self):
        return self._coverage_dir

    @property
    def deploy_mock_openxr_runtime(self):
        return self._deploy_mock_openxr_runtime

    @property
    def enable_xml_result_parsing(self):
        return self._enable_xml_result_parsing

    @property
    def exe_dist_dir(self):
        return self._exe_dist_dir

    @property
    def external_shard_index(self):
        return self._external_shard_index

    @property
    def extract_test_list_from_filter(self):
        return self._extract_test_list_from_filter

    @property
    def extras(self):
        return self._extras

    @property
    def flags(self):
        return self._flags

    @property
    def gs_test_artifacts_bucket(self):
        return self._gs_test_artifacts_bucket

    @property
    def gtest_filters(self):
        return self._gtest_filters

    @property
    def isolated_script_test_output(self):
        return self._isolated_script_test_output

    @property
    def isolated_script_test_perf_output(self):
        return self._isolated_script_test_perf_output

    @property
    def render_test_output_dir(self):
        return self._render_test_output_dir

    @property
    def package(self):
        return self._apk_helper and self._apk_helper.GetPackageName()

    @property
    def permissions(self):
        return self._apk_helper and self._apk_helper.GetPermissions()

    @property
    def runner(self):
        return self._apk_helper and self._apk_helper.GetInstrumentationName()

    @property
    def shard_timeout(self):
        return self._shard_timeout

    @property
    def store_tombstones(self):
        return self._store_tombstones

    @property
    def suite(self):
        return self._suite

    @property
    def symbolizer(self):
        return self._symbolizer

    @property
    def test_launcher_batch_limit(self):
        return self._test_launcher_batch_limit

    @property
    def total_external_shards(self):
        return self._total_external_shards

    @property
    def wait_for_java_debugger(self):
        return self._wait_for_java_debugger

    @property
    def use_existing_test_data(self):
        return self._use_existing_test_data

    @property
    def run_pre_tests(self):
        return self._run_pre_tests

    # override
    def TestType(self):
        return 'gtest'

    # override
    def GetPreferredAbis(self):
        if not self._apk_helper:
            return None
        return self._apk_helper.GetAbis()

    # override
    def SetUp(self):
        """Map data dependencies via isolate."""
        if self.wait_for_java_debugger:
            if self._apk_helper and not self._apk_helper.GetIsDebuggable():
                raise Exception(
                    'Passed --wait-for-java-debugger flag but did not set '
                    'debuggable_apks = true in GN args'
                )
        self._data_deps.extend(
            self._data_deps_delegate(
                self._runtime_deps_path,
                device_data_filters=self._device_data_filters,
            )
        )
        if self._proguard_mapping_path:
            self._deobfuscator = deobfuscator.DeobfuscatorPool(
                self._proguard_mapping_path
            )

    def GetLogcatPackageNames(self):
        ret = {x.GetPackageName() for x in self._additional_apks}
        if pkg := self.package:
            ret.add(pkg)
        return ','.join(sorted(ret))

    def MaybeDeobfuscateLines(self, lines):
        if not self._deobfuscator:
            return lines
        return self._deobfuscator.TransformLines(lines)

    def GetDataDependencies(self):
        """Returns the test suite's data dependencies.

        Returns:
          A list of (host_path, device_path) tuples to push. If device_path is
          None, the client is responsible for determining where to push the file.
        """
        return self._data_deps

    def FilterTests(self, test_list, disabled_prefixes=None):
        """Filters |test_list| based on prefixes and, if present, a filter string.

        Args:
          test_list: The list of tests to filter.
          disabled_prefixes: A list of test prefixes to filter. Defaults to
            DISABLED_, FLAKY_, FAILS_, PRE_, and MANUAL_
        Returns:
          A filtered list of tests to run.
        """
        gtest_filter_strings = [
            self._GenerateDisabledFilterString(disabled_prefixes)
        ]
        if self._gtest_filters:
            gtest_filter_strings.extend(self._gtest_filters)

        filtered_test_list = test_list
        # This lock is required because on older versions of Python
        # |unittest_util.FilterTestNames| use of |fnmatch| is not threadsafe.
        with self._filter_tests_lock:
            for gtest_filter_string in gtest_filter_strings:
                logging.debug('Filtering tests using: %s', gtest_filter_string)
                filtered_test_list = unittest_util.FilterTestNames(
                    filtered_test_list,
                    gtest_filter_string,
                    TestNameWithoutPrefixes,
                )

            if self._gtest_filters:
                filtered_set = set(filtered_test_list)
                disabled_candidates = []
                for test in dict.fromkeys(test_list):
                    if test in filtered_set:
                        continue
                    test_name_no_disabled = TestNameWithoutDisabledPrefix(test)
                    if test_name_no_disabled != test:
                        disabled_candidates.append(
                            (test, test_name_no_disabled)
                        )

                disabled_tests = []
                if disabled_candidates:
                    matched_base_names = list(
                        dict.fromkeys(
                            base_name for _, base_name in disabled_candidates
                        )
                    )
                    for gtest_filter in self._gtest_filters:
                        matched_base_names = unittest_util.FilterTestNames(
                            matched_base_names,
                            gtest_filter,
                            TestNameWithoutPrefixes,
                        )
                        if not matched_base_names:
                            break
                    matched_base_set = set(matched_base_names)
                    disabled_tests = [
                        test
                        for test, base_name in disabled_candidates
                        if base_name in matched_base_set
                    ]
                if disabled_tests:
                    if self._run_disabled:
                        filtered_test_list += disabled_tests
                    else:
                        test_run.ShowDisabledTestsHint(
                            count=len(disabled_tests)
                        )
        return filtered_test_list

    def _GenerateDisabledFilterString(self, disabled_prefixes):
        disabled_filter_items = []

        if disabled_prefixes is None:
            disabled_prefixes = ['FAILS_']
            if '--run-manual' not in self._flags:
                disabled_prefixes += ['MANUAL_']
            if not self._run_disabled:
                disabled_prefixes += ['DISABLED_', 'FLAKY_']

        disabled_filter_items += ['%s*' % dp for dp in disabled_prefixes]
        disabled_filter_items += ['*.%s*' % dp for dp in disabled_prefixes]

        disabled_tests_file_path = os.path.join(
            host_paths.DIR_SOURCE_ROOT,
            'build',
            'android',
            'pylib',
            'gtest',
            'filter',
            '%s_disabled' % self._suite,
        )
        if disabled_tests_file_path and os.path.exists(
            disabled_tests_file_path
        ):
            with open(disabled_tests_file_path) as disabled_tests_file:
                disabled_filter_items += [
                    '%s' % l
                    for l in (line.strip() for line in disabled_tests_file)  # noqa: E741
                    if l and not l.startswith('#')
                ]

        return '*-%s' % ':'.join(disabled_filter_items)

    # override
    def TearDown(self):
        """Do nothing."""
        self.symbolizer.CleanUp()
        if self._deobfuscator:
            self._deobfuscator.Close()
            self._deobfuscator = None
