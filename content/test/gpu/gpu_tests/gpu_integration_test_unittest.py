# Copyright 2016 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

# It's reasonable for unittests to be messing with protected members.
# Additionally, there is a lot to test, so line count is expected to be large.


import copy
import dataclasses
import json
import os
import tempfile
import typing
from typing import Any, Type
import unittest
from unittest import mock

# vpython-provided modules.
from pyfakefs import fake_filesystem_unittest

# Needed in order for the tools/perf and Telemetry imports to work.
# pylint: disable=unused-import
from gpu_path_util import setup_telemetry_paths  # noqa: F401
from gpu_path_util import setup_tools_perf_paths  # noqa: F401

# pylint: disable=unused-import
from chrome_telemetry_build import chromium_config
import py_utils
from py_utils import tempfile_ext
from telemetry.internal.browser import browser_options as bo
from telemetry.internal.util import binary_manager
from telemetry.internal.platform import system_info
from telemetry.testing import browser_test_runner
from telemetry.testing import fakes
from telemetry.testing import run_browser_tests
from telemetry.testing import serially_executed_browser_test_case

import gpu_path_util
import gpu_project_config
from gpu_tests import common_browser_args as cba
from gpu_tests import common_typing as ct
from gpu_tests import context_lost_integration_test
from gpu_tests import gpu_helper
from gpu_tests import gpu_integration_test
from gpu_tests import trace_integration_test as trace_it
from gpu_tests import webgl1_conformance_integration_test as webgl1_cit
from gpu_tests import webgl2_conformance_integration_test as webgl2_cit
from gpu_tests import webgpu_compat_cts_integration_test as webgpu_compat_cit
import run_gpu_integration_test

# Unittest test cases are defined as public methods, so ignore complaints about
# having too many.

VENDOR_NVIDIA = 0x10DE
VENDOR_AMD = 0x1002
VENDOR_INTEL = 0x8086

VENDOR_STRING_IMAGINATION = 'Imagination Technologies'
DEVICE_STRING_SGX = 'PowerVR SGX 554'

GpuTestClass = gpu_integration_test.GpuIntegrationTest
GpuTestClassType = Type[GpuTestClass]


def _GetSystemInfo(
  gpu: int = 0,
  device: int = 0,
  vendor_string: str = '',
  device_string: str = '',
  passthrough: bool = False,
  gl_renderer: str = '',
  is_asan: bool = False,
  is_clang_coverage: bool = False,
  target_cpu_bits: int = 64,
) -> system_info.SystemInfo:
  sys_info = {
    'model_name': '',
    'gpu': {
      'devices': [
        {
          'vendor_id': gpu,
          'device_id': device,
          'vendor_string': vendor_string,
          'device_string': device_string,
        },
      ],
      'aux_attributes': {
        'passthrough_cmd_decoder': passthrough,
        'is_asan': is_asan,
        'is_clang_coverage': is_clang_coverage,
        'target_cpu_bits': target_cpu_bits,
        'skia_backend_type': 'GaneshGL',
      },
      'feature_status': {'gpu_compositing': 'enabled', 'opengl': 'enabled_on'},
    },
  }
  if gl_renderer:
    sys_info['gpu']['aux_attributes']['gl_renderer'] = gl_renderer
  return system_info.SystemInfo.FromDict(sys_info)


def _GetTagsToTest(
  browser: fakes.FakeBrowser, test_class: GpuTestClassType | None = None
) -> set[str]:
  browser = typing.cast(ct.Browser, browser)
  test_class = test_class or gpu_integration_test.GpuIntegrationTest
  tags = None
  with mock.patch.object(
    test_class, 'ExpectationsFiles', return_value=['exp.txt']
  ):
    tags = set(test_class.GetPlatformTags(browser))
  return tags


def _GenerateNvidiaExampleTagsForTestClassAndArgs(
  test_class: GpuTestClassType,
  args: mock.MagicMock,
  is_asan: bool = False,
  is_clang_coverage: bool = False,
  target_cpu_bits: int = 64,
) -> set[str]:
  tags = None
  with mock.patch.object(
    test_class, 'ExpectationsFiles', return_value=['exp.txt']
  ):
    _ = list(test_class.GenerateTestCases__RunGpuTest(args))
    platform = fakes.FakePlatform('win', 'win10')
    browser = fakes.FakeBrowser(platform, 'release')
    browser._returned_system_info = _GetSystemInfo(
      gpu=VENDOR_NVIDIA,
      device=0x1CB3,
      gl_renderer='ANGLE Direct3D9',
      is_asan=is_asan,
      is_clang_coverage=is_clang_coverage,
      target_cpu_bits=target_cpu_bits,
    )
    tags = _GetTagsToTest(browser, test_class)
  return tags


@dataclasses.dataclass
class _IntegrationTestArgs:
  """Struct-like object for defining an integration test."""

  test_name: str
  failures: list[str] = ct.EmptyList()
  successes: list[str] = ct.EmptyList()
  skips: list[str] = ct.EmptyList()
  additional_args: list[str] = ct.EmptyList()


class GpuIntegrationTestUnittest(unittest.TestCase):
  def setUp(self) -> None:
    self._test_state = {}
    self._test_result = {}

  def _RunGpuIntegrationTests(
    self, test_name: str, extra_args: list[str] | None = None
  ) -> None:
    extra_args = extra_args or []
    unittest_config = chromium_config.ChromiumConfig(
      top_level_dir=gpu_path_util.GPU_DIR,
      benchmark_dirs=[os.path.join(gpu_path_util.GPU_DIR, 'unittest_data')],
    )
    with (
      binary_manager.TemporarilyReplaceBinaryManager(None),
      mock.patch.object(gpu_project_config, 'CONFIG', unittest_config),
    ):
      # TODO(crbug.com/40139419): Using NamedTemporaryFile() as a generator is
      # causing windows bots to fail. When the issue is fixed with
      # tempfile_ext.NamedTemporaryFile(), put it in the list of generators
      # starting this with block. Also remove the try finally statement
      # below.
      with tempfile.NamedTemporaryFile(delete=False) as temp_file:
        temp_file_name = temp_file.name
      try:
        test_argv = [
          test_name,
          f'--write-full-results-to={temp_file_name}',
          # We don't want the underlying typ-based tests to report their
          # results to ResultDB.
          '--disable-resultsink',
          # These tests currently rely on some information sticking around
          # between tests, so we need to use the older global process pool
          # approach instead of having different pools scoped for
          # parallel/serial execution.
          '--use-global-pool',
        ] + extra_args
        processed_args = run_gpu_integration_test.ProcessArgs(test_argv)
        telemetry_args = browser_test_runner.ProcessConfig(
          unittest_config, processed_args
        )
        run_browser_tests.RunTests(telemetry_args)
        with open(temp_file_name, encoding='utf-8') as f:
          self._test_result = json.load(f)
      finally:
        os.remove(temp_file_name)

  def testOverrideDefaultRetryArgumentsinRunGpuIntegrationTests(self) -> None:
    self._RunGpuIntegrationTests(
      'run_tests_with_expectations_files', ['--retry-limit=1']
    )
    self.assertEqual(
      self._test_result['tests']['a']['b']['unexpected-fail.html']['actual'],
      'FAIL FAIL',
    )

  def testDefaultRetryArgumentsinRunGpuIntegrationTests(self) -> None:
    self._RunGpuIntegrationTests('run_tests_with_expectations_files')
    self.assertEqual(
      self._test_result['tests']['a']['b']['expected-flaky.html']['actual'],
      'FAIL FAIL FAIL',
    )

  def testTestNamePrefixGenerationInRunGpuIntegrationTests(self) -> None:
    self._RunGpuIntegrationTests('simple_integration_unittest')
    self.assertIn('expected_failure', self._test_result['tests'])

  def _TestTagGenerationForMockPlatform(
    self,
    test_class: GpuTestClassType,
    args: mock.MagicMock,
    is_asan: bool = False,
    is_clang_coverage: bool = False,
    target_cpu_bits: int = 64,
  ) -> set[str]:
    tag_set = _GenerateNvidiaExampleTagsForTestClassAndArgs(
      test_class, args, is_asan, is_clang_coverage, target_cpu_bits
    )
    self.assertTrue(
      set(
        [
          'win',
          'win10',
          'angle-d3d9',
          'release',
          'nvidia',
          'nvidia-0x1cb3',
          'no-passthrough',
        ]
      ).issubset(tag_set)
    )
    return tag_set

  def testGenerateContextLostExampleTagsForAsan(self) -> None:
    args = gpu_helper.GetMockArgs()
    tag_set = self._TestTagGenerationForMockPlatform(
      context_lost_integration_test.ContextLostIntegrationTest,
      args,
      is_asan=True,
    )
    self.assertIn('asan', tag_set)
    self.assertNotIn('no-asan', tag_set)

  def testGenerateContextLostExampleTagsForNoAsan(self) -> None:
    args = gpu_helper.GetMockArgs()
    tag_set = self._TestTagGenerationForMockPlatform(
      context_lost_integration_test.ContextLostIntegrationTest,
      args,
      is_asan=False,
    )
    self.assertIn('no-asan', tag_set)
    self.assertNotIn('asan', tag_set)

  def testGenerateContextLostExampleTagsForClangCoverage(self) -> None:
    args = gpu_helper.GetMockArgs()
    tag_set = self._TestTagGenerationForMockPlatform(
      context_lost_integration_test.ContextLostIntegrationTest,
      args,
      is_clang_coverage=True,
    )
    self.assertIn('clang-coverage', tag_set)
    self.assertNotIn('no-clang-coverage', tag_set)

  def testGenerateContextLostExampleTagsForNoClangCoverage(self) -> None:
    args = gpu_helper.GetMockArgs()
    tag_set = self._TestTagGenerationForMockPlatform(
      context_lost_integration_test.ContextLostIntegrationTest,
      args,
      is_clang_coverage=False,
    )
    self.assertIn('no-clang-coverage', tag_set)
    self.assertNotIn('clang-coverage', tag_set)

  def testGenerateContextLostExampleTagsForTargetCpu(self) -> None:
    args = gpu_helper.GetMockArgs()
    self.assertIn(
      'target-cpu-64',
      self._TestTagGenerationForMockPlatform(
        context_lost_integration_test.ContextLostIntegrationTest,
        args,
        target_cpu_bits=64,
      ),
    )
    self.assertIn(
      'target-cpu-32',
      self._TestTagGenerationForMockPlatform(
        context_lost_integration_test.ContextLostIntegrationTest,
        args,
        target_cpu_bits=32,
      ),
    )
    self.assertIn(
      'target-cpu-31',
      self._TestTagGenerationForMockPlatform(
        context_lost_integration_test.ContextLostIntegrationTest,
        args,
        target_cpu_bits=31,
      ),
    )

  def testGenerateWebglConformanceExampleTagsForAsan(self) -> None:
    args = gpu_helper.GetMockArgs(webgl_version='1.0.0')
    tag_set = self._TestTagGenerationForMockPlatform(
      webgl1_cit.WebGL1ConformanceIntegrationTest, args, is_asan=True
    )
    self.assertTrue(set(['asan']).issubset(tag_set))
    self.assertFalse(set(['no-asan']) & tag_set)

  def testGenerateWebglConformanceExampleTagsForNoAsan(self) -> None:
    args = gpu_helper.GetMockArgs(webgl_version='2.0.0')
    tag_set = self._TestTagGenerationForMockPlatform(
      webgl2_cit.WebGL2ConformanceIntegrationTest, args
    )
    self.assertTrue(set(['no-asan']).issubset(tag_set))
    self.assertFalse(set(['asan']) & tag_set)

  def testWebGlConformanceTimeoutNoAsan(self) -> None:
    instance = webgl1_cit.WebGL1ConformanceIntegrationTest(
      '_RunConformanceTest'
    )
    instance._is_asan = False
    with mock.patch.object(instance, '_IsSlowTest', return_value=False):
      self.assertEqual(instance._GetTestTimeout(), 300)
    with mock.patch.object(instance, '_IsSlowTest', return_value=True):
      self.assertEqual(instance._GetTestTimeout(), 1200)

  def testWebGlConformanceTimeoutAsan(self) -> None:
    instance = webgl1_cit.WebGL1ConformanceIntegrationTest(
      '_RunConformanceTest'
    )
    instance._is_asan = True
    with mock.patch.object(instance, '_IsSlowTest', return_value=False):
      self.assertEqual(instance._GetTestTimeout(), 600)
    with mock.patch.object(instance, '_IsSlowTest', return_value=True):
      self.assertEqual(instance._GetTestTimeout(), 2400)

  def testAsanClassMemberSetCorrectly(self):
    test_class = gpu_integration_test.GpuIntegrationTest
    platform = fakes.FakePlatform('win', 'win10')
    browser = fakes.FakeBrowser(platform, 'release')
    browser = typing.cast(ct.Browser, browser)

    browser._returned_system_info = _GetSystemInfo(is_asan=True)
    with mock.patch.object(
      test_class, 'ExpectationsFiles', return_value=['exp.txt']
    ):
      test_class.GetPlatformTags(browser)
    self.assertTrue(test_class._is_asan)

    browser._returned_system_info = _GetSystemInfo(is_asan=False)
    with mock.patch.object(
      test_class, 'ExpectationsFiles', return_value=['exp.txt']
    ):
      test_class.GetPlatformTags(browser)
    self.assertFalse(test_class._is_asan)

  @mock.patch('gpu_tests.util.host_information.IsLinux', return_value=False)
  @mock.patch(
    'gpu_tests.util.host_information.GetSystemMemoryBytes',
    return_value=32_000_000_000,
  )
  @mock.patch('gpu_tests.util.host_information.IsArmCpu', return_value=False)
  def testGenerateNvidiaExampleTags(self, _, __, ___) -> None:
    platform = fakes.FakePlatform('win', 'win10')
    browser = fakes.FakeBrowser(platform, 'release')
    browser._returned_system_info = _GetSystemInfo(
      gpu=VENDOR_NVIDIA, device=0x1CB3, gl_renderer='ANGLE Direct3D9'
    )
    self.assertEqual(
      _GetTagsToTest(browser),
      set(
        [
          'win',
          'win10',
          'release',
          'nvidia',
          'nvidia-0x1cb3',
          'angle-d3d9',
          'no-passthrough',
          'renderer-skia-gl',
          'no-asan',
          'arch-x86_64',
          'target-cpu-64',
          'no-clang-coverage',
          'memory_ge_16gb',
        ]
      ),
    )

  @mock.patch('gpu_tests.util.host_information.IsLinux', return_value=False)
  @mock.patch(
    'gpu_tests.util.host_information.GetSystemMemoryBytes',
    return_value=32_000_000_000,
  )
  @mock.patch('gpu_tests.util.host_information.IsArmCpu', return_value=False)
  def testGenerateVendorTagUsingVendorString(self, _, __, ___) -> None:
    platform = fakes.FakePlatform('mac', 'mojave')
    browser = fakes.FakeBrowser(platform, 'release')
    browser._returned_system_info = _GetSystemInfo(
      vendor_string=VENDOR_STRING_IMAGINATION,
      device_string=DEVICE_STRING_SGX,
      passthrough=True,
      gl_renderer='ANGLE OpenGL ES',
    )
    self.assertEqual(
      _GetTagsToTest(browser),
      set(
        [
          'mac',
          'mojave',
          'release',
          'imagination',
          'no-asan',
          'arch-x86_64',
          'target-cpu-64',
          'imagination-PowerVR-SGX-554',
          'angle-opengles',
          'passthrough',
          'renderer-skia-gl',
          'no-clang-coverage',
          'memory_ge_16gb',
        ]
      ),
    )

  @mock.patch('gpu_tests.util.host_information.IsLinux', return_value=False)
  @mock.patch(
    'gpu_tests.util.host_information.GetSystemMemoryBytes',
    return_value=32_000_000_000,
  )
  @mock.patch('gpu_tests.util.host_information.IsArmCpu', return_value=False)
  def testGenerateVendorTagUsingDeviceString(self, _, __, ___) -> None:
    platform = fakes.FakePlatform('mac', 'mojave')
    browser = fakes.FakeBrowser(platform, 'release')
    browser._returned_system_info = _GetSystemInfo(
      vendor_string='illegal vendor string',
      device_string='ANGLE (Imagination, Triangle Monster 3000, 1.0)',
    )
    self.assertEqual(
      _GetTagsToTest(browser),
      set(
        [
          'mac',
          'mojave',
          'release',
          'imagination',
          'no-asan',
          'arch-x86_64',
          'target-cpu-64',
          'imagination-Triangle-Monster-3000',
          'angle-disabled',
          'no-passthrough',
          'renderer-skia-gl',
          'no-clang-coverage',
          'memory_ge_16gb',
        ]
      ),
    )

  @mock.patch('gpu_tests.util.host_information.IsLinux', return_value=False)
  def testGenerateMemoryTags(self, _):
    platform = fakes.FakePlatform('win', 'win10')
    browser = fakes.FakeBrowser(platform, 'release')
    browser._returned_system_info = _GetSystemInfo(
      gpu=VENDOR_NVIDIA, device=0x1CB3, gl_renderer='ANGLE Direct3D9'
    )

    with mock.patch(
      'gpu_tests.util.host_information.GetSystemMemoryBytes',
      return_value=8_000_000_000,
    ):
      tags = _GetTagsToTest(browser)
      self.assertIn('memory_lt_16gb', tags)
      self.assertNotIn('memory_ge_16gb', tags)

    with mock.patch(
      'gpu_tests.util.host_information.GetSystemMemoryBytes',
      return_value=16_000_000_000,
    ):
      tags = _GetTagsToTest(browser)
      self.assertNotIn('memory_lt_16gb', tags)
      self.assertIn('memory_ge_16gb', tags)

    # Ensure that tags aren't generated on remote platforms.
    platform = fakes.FakePlatform('android', 'android-15')
    browser = fakes.FakeBrowser(platform, 'release')
    browser._returned_system_info = _GetSystemInfo(
      gpu=VENDOR_NVIDIA, device=0x0000, gl_renderer='ANGLE OpenGL ES'
    )
    tags = _GetTagsToTest(browser)
    for t in tags:
      self.assertFalse(t.startswith('memory_'))

  @mock.patch('gpu_tests.util.host_information.IsLinux', return_value=False)
  def testGenerateArchitectureTags(self, _):
    platform = fakes.FakePlatform('win', 'win10')
    browser = fakes.FakeBrowser(platform, 'release')
    browser._returned_system_info = _GetSystemInfo(
      gpu=VENDOR_NVIDIA, device=0x1CB3, gl_renderer='ANGLE Direct3D9'
    )

    with mock.patch(
      'gpu_tests.util.host_information.IsArmCpu', return_value=True
    ):
      tags = _GetTagsToTest(browser)
      self.assertIn('arch-arm64', tags)
      self.assertNotIn('arch-x86_64', tags)

    with mock.patch(
      'gpu_tests.util.host_information.IsArmCpu', return_value=False
    ):
      tags = _GetTagsToTest(browser)
      self.assertNotIn('arch-arm64', tags)
      self.assertIn('arch-x86_64', tags)

    # Ensure that tags aren't generated on remote platforms.
    platform = fakes.FakePlatform('android', 'android-15')
    browser = fakes.FakeBrowser(platform, 'release')
    browser._returned_system_info = _GetSystemInfo(
      gpu=VENDOR_NVIDIA, device=0x0000, gl_renderer='ANGLE OpenGL ES'
    )
    tags = _GetTagsToTest(browser)
    for t in tags:
      self.assertFalse(t.startswith('arch-'))

  @mock.patch.dict(os.environ, clear=True)
  def testGenerateDisplayServer(self) -> None:
    platform = fakes.FakePlatform('mac', 'mojave')
    browser = fakes.FakeBrowser(platform, 'release')
    browser = typing.cast(ct.Browser, browser)

    with mock.patch(
      'gpu_tests.util.host_information.IsLinux', return_value=False
    ):
      tags = gpu_integration_test.GpuIntegrationTest.GetPlatformTags(browser)
      for t in tags:
        self.assertFalse(t.startswith('display-server'))

    with mock.patch(
      'gpu_tests.util.host_information.IsLinux', return_value=True
    ):
      tags = gpu_integration_test.GpuIntegrationTest.GetPlatformTags(browser)
      self.assertIn('display-server-x', tags)

      os.environ['WAYLAND_DISPLAY'] = 'wayland-0'
      tags = gpu_integration_test.GpuIntegrationTest.GetPlatformTags(browser)
      self.assertIn('display-server-wayland', tags)

  def testTraceTestPrefixesInSync(self):
    """Verifies that the trace test known prefix list is in sync."""
    test_cases = list(
      trace_it.TraceIntegrationTest.GenerateTestCases__RunGpuTest(
        mock.MagicMock()
      )
    )
    valid_prefixes = tuple(trace_it.TraceIntegrationTest.known_test_prefixes)
    for test_name, _ in test_cases:
      self.assertTrue(test_name.startswith(valid_prefixes))

  def testSimpleIntegrationTest(self) -> None:
    test_args = _IntegrationTestArgs('simple_integration_unittest')
    test_args.failures = [
      'unexpected_error',
      'unexpected_failure',
    ]
    test_args.successes = [
      'expected_flaky',
      'expected_failure',
    ]
    test_args.skips = ['expected_skip']
    test_args.additional_args = [
      '--retry-only-retry-on-failure',
      '--retry-limit=3',
      '--test-name-prefix=unittest_data.integration_tests.SimpleTest.',
    ]

    self._RunIntegrationTest(test_args)
    # The number of browser starts include the one call to StartBrowser at the
    # beginning of the run of the test suite and for each RestartBrowser call
    # which happens after every failure
    self.assertEqual(self._test_state['num_browser_starts'], 6)

  def testIntegrationTesttWithBrowserFailure(self) -> None:
    test_args = _IntegrationTestArgs(
      'browser_start_failure_integration_unittest'
    )
    test_args.successes = [
      'unittest_data.integration_tests.BrowserStartFailureTest.restart'
    ]

    self._RunIntegrationTest(test_args)
    self.assertEqual(self._test_state['num_browser_crashes'], 2)
    self.assertEqual(self._test_state['num_browser_starts'], 3)

  def testIntegrationTestWithBrowserCrashUponStart(self) -> None:
    test_args = _IntegrationTestArgs(
      'browser_crash_after_start_integration_unittest'
    )
    test_args.successes = [
      'unittest_data.integration_tests.BrowserCrashAfterStartTest.restart'
    ]

    self._RunIntegrationTest(test_args)
    self.assertEqual(self._test_state['num_browser_crashes'], 2)
    self.assertEqual(self._test_state['num_browser_starts'], 3)

  def testRetryLimit(self) -> None:
    test_args = _IntegrationTestArgs('test_retry_limit')
    test_args.failures = [
      'unittest_data.integration_tests.TestRetryLimit.unexpected_failure'
    ]
    test_args.additional_args = ['--retry-limit=2']

    self._RunIntegrationTest(test_args)
    # The number of attempted runs is 1 + the retry limit.
    self.assertEqual(self._test_state['num_test_runs'], 3)

  def _RunTestsWithExpectationsFiles(self) -> None:
    test_args = _IntegrationTestArgs('run_tests_with_expectations_files')
    test_args.failures = ['a/b/unexpected-fail.html']
    test_args.successes = [
      'a/b/expected-fail.html',
      'a/b/expected-flaky.html',
    ]
    test_args.skips = ['should_skip']
    test_args.additional_args = [
      '--retry-limit=3',
      '--retry-only-retry-on-failure-tests',
      (
        '--test-name-prefix=unittest_data.integration_tests.'
        'RunTestsWithExpectationsFiles.'
      ),
    ]

    self._RunIntegrationTest(test_args)

  def testTestFilterCommandLineArg(self) -> None:
    test_args = _IntegrationTestArgs('run_tests_with_expectations_files')
    test_args.failures = ['a/b/unexpected-fail.html']
    test_args.successes = ['a/b/expected-fail.html']
    test_args.skips = ['should_skip']
    test_args.additional_args = [
      '--retry-limit=3',
      '--retry-only-retry-on-failure-tests',
      (
        '--test-filter=a/b/unexpected-fail.html::a/b/expected-fail.html::'
        'should_skip'
      ),
      (
        '--test-name-prefix=unittest_data.integration_tests.'
        'RunTestsWithExpectationsFiles.'
      ),
    ]

    self._RunIntegrationTest(test_args)

  def testUseTestExpectationsFileToHandleExpectedSkip(self) -> None:
    self._RunTestsWithExpectationsFiles()
    results = self._test_result['tests']['should_skip']
    self.assertEqual(results['expected'], 'SKIP')
    self.assertEqual(results['actual'], 'SKIP')
    self.assertNotIn('is_regression', results)

  def testUseTestExpectationsFileToHandleUnexpectedTestFailure(self) -> None:
    self._RunTestsWithExpectationsFiles()
    results = self._test_result['tests']['a']['b']['unexpected-fail.html']
    self.assertEqual(results['expected'], 'PASS')
    self.assertEqual(results['actual'], 'FAIL')
    self.assertIn('is_regression', results)

  def testUseTestExpectationsFileToHandleExpectedFailure(self) -> None:
    self._RunTestsWithExpectationsFiles()
    results = self._test_result['tests']['a']['b']['expected-fail.html']
    self.assertEqual(results['expected'], 'FAIL')
    self.assertEqual(results['actual'], 'FAIL')
    self.assertNotIn('is_regression', results)

  def testUseTestExpectationsFileToHandleExpectedFlakyTest(self) -> None:
    self._RunTestsWithExpectationsFiles()
    results = self._test_result['tests']['a']['b']['expected-flaky.html']
    self.assertEqual(results['expected'], 'PASS')
    self.assertEqual(results['actual'], 'FAIL FAIL FAIL PASS')
    self.assertNotIn('is_regression', results)

  def testRepeat(self) -> None:
    test_args = _IntegrationTestArgs('test_repeat')
    test_args.successes = ['unittest_data.integration_tests.TestRepeat.success']
    test_args.additional_args = ['--repeat=3']

    self._RunIntegrationTest(test_args)
    self.assertEqual(self._test_state['num_test_runs'], 3)

  def testAlsoRunDisabledTests(self) -> None:
    test_args = _IntegrationTestArgs('test_also_run_disabled_tests')
    test_args.failures = [
      'skip',
      'flaky',
    ]
    # Tests that are expected to fail and do fail are treated as test passes
    test_args.successes = ['expected_failure']
    test_args.additional_args = [
      '--all',
      '--test-name-prefix',
      'unittest_data.integration_tests.TestAlsoRunDisabledTests.',
      '--retry-limit=3',
      '--retry-only-retry-on-failure',
    ]

    self._RunIntegrationTest(test_args)
    self.assertEqual(self._test_state['num_flaky_test_runs'], 4)
    self.assertEqual(self._test_state['num_test_runs'], 6)

  def testStartBrowser_Retries(self) -> None:
    class TestException(Exception):
      pass

    def SetBrowserAndRaiseTestException() -> None:
      gpu_integration_test.GpuIntegrationTest.browser = mock.MagicMock()
      raise TestException

    gpu_integration_test.GpuIntegrationTest.browser = None
    gpu_integration_test.GpuIntegrationTest.platform = None
    gpu_integration_test.GpuIntegrationTest._finder_options = mock.MagicMock()
    with mock.patch.object(
      serially_executed_browser_test_case.SeriallyExecutedBrowserTestCase,
      'StartBrowser',
      side_effect=SetBrowserAndRaiseTestException,
    ) as mock_start_browser:
      with mock.patch.object(
        gpu_integration_test.GpuIntegrationTest, 'StopBrowser'
      ) as mock_stop_browser:
        with self.assertRaises(TestException):
          gpu_integration_test.GpuIntegrationTest.StartBrowser()
        self.assertEqual(
          mock_start_browser.call_count,
          gpu_integration_test._START_BROWSER_RETRIES,
        )
        self.assertEqual(
          mock_stop_browser.call_count,
          gpu_integration_test._START_BROWSER_RETRIES,
        )

  def _RunIntegrationTest(self, test_args: _IntegrationTestArgs) -> None:
    """Runs an integration and asserts fail/success/skip expectations.

    Args:
      test_args: A _IntegrationTestArgs instance to use.
    """
    config = chromium_config.ChromiumConfig(
      top_level_dir=gpu_path_util.GPU_DIR,
      benchmark_dirs=[os.path.join(gpu_path_util.GPU_DIR, 'unittest_data')],
    )

    with (
      binary_manager.TemporarilyReplaceBinaryManager(None),
      tempfile_ext.NamedTemporaryDirectory() as temp_dir,
    ):
      test_results_path = os.path.join(temp_dir, 'test_results.json')
      test_state_path = os.path.join(temp_dir, 'test_state.json')
      # We are processing ChromiumConfig instance and getting the argument
      # list. Then we pass it directly to run_browser_tests.RunTests. If
      # we called browser_test_runner.Run, then it would spawn another
      # subprocess which is less efficient.
      args = browser_test_runner.ProcessConfig(
        config,
        [
          test_args.test_name,
          f'--write-full-results-to={test_results_path}',
          f'--test-state-json-path={test_state_path}',
          # We don't want the underlying typ-based tests to report their
          # results to ResultDB.
          '--disable-resultsink',
          # These tests currently rely on some information sticking around
          # between tests, so we need to use the older global process pool
          # approach instead of having different pools scoped for
          # parallel/serial execution.
          '--use-global-pool',
        ]
        + test_args.additional_args,
      )
      run_browser_tests.RunTests(args)
      with open(test_results_path, encoding='utf-8') as f:
        self._test_result = json.load(f)
      with open(test_state_path, encoding='utf-8') as f:
        self._test_state = json.load(f)
      actual_successes, actual_failures, actual_skips = _ExtractTestResults(
        self._test_result
      )
      self.assertEqual(set(actual_failures), set(test_args.failures))
      self.assertEqual(set(actual_successes), set(test_args.successes))
      self.assertEqual(set(actual_skips), set(test_args.skips))


def RunFakeBrowserStartWithArgsAndGpuInfo(
  additional_args: list[str],
  gpu_info: Any,
  gpu_test_class: GpuTestClassType = gpu_integration_test.GpuIntegrationTest,
) -> None:
  cls = gpu_test_class

  def FakeStartBrowser():
    cls.browser = mock.Mock()
    cls.browser.tabs = [mock.Mock()]
    mock_system_info = mock.Mock()
    mock_system_info.gpu = gpu_info
    cls.browser.GetSystemInfo = mock.Mock(return_value=mock_system_info)

  with mock.patch(
    'telemetry.testing.serially_executed_browser_test_case.'
    'SeriallyExecutedBrowserTestCase.StartBrowser',
    side_effect=FakeStartBrowser,
  ):
    options = fakes.CreateBrowserFinderOptions()
    cls._finder_options = options
    cls._original_finder_options = options
    cls.platform = None
    cls.CustomizeBrowserArgs(additional_args)
    cls.StartBrowser()


def CreateGpuInfo(
  aux_attributes: dict | None = None, feature_statuses: dict | None = None
) -> mock.Mock:
  aux_attributes = aux_attributes or {}
  feature_statuses = feature_statuses or {}

  gpu_info = mock.Mock()
  gpu_info.aux_attributes = aux_attributes
  gpu_info.feature_status = feature_statuses
  device = mock.Mock()
  device.device_string = 'device_string'
  gpu_info.devices = [device]
  return gpu_info


# TODO(crbug.com/372740546): Find a way to properly unittest the cases
# where --gpu-disabled is passed in as well. Currently, we run into
# problems due to cls.platform being None, which causes problems with
# GPU code in _GenerateAndSanitizeBrowserArgs. Setting cls.platform to
# non-None values causes Telemetry code to fail due to the platform
# changing when it expects it to stay constant throughout the entire
# suite.
class FeatureVerificationUnittest(unittest.TestCase):
  def testVerifyGLBackendSuccessUnspecified(self):
    """Tests GL backend verification that passes w/o a backend specified."""
    gpu_info = CreateGpuInfo(
      aux_attributes={
        'gl_renderer': 'ANGLE OpenGL',
      }
    )
    RunFakeBrowserStartWithArgsAndGpuInfo([], gpu_info)

  def testVerifyGLBackendSuccessSpecified(self):
    """Tests GL backend verification that passes w/ a backend specified."""
    gpu_info = CreateGpuInfo(
      aux_attributes={
        'gl_renderer': 'ANGLE OpenGL',
      }
    )
    RunFakeBrowserStartWithArgsAndGpuInfo(['--use-gl=angle'], gpu_info)

  def testVerifyGLBackendFailure(self):
    """Tests GL backend verification that fails."""
    gpu_info = CreateGpuInfo(aux_attributes={})
    with self.assertRaisesRegex(
      RuntimeError,
      'Requested GL backend \\(angle\\) had no effect on the browser:.*',
    ):
      RunFakeBrowserStartWithArgsAndGpuInfo(['--use-gl=angle'], gpu_info)

  def testVerifyANGLEBackendSuccessUnspecified(self):
    """Tests ANGLE backend verification that passes w/o a backend specified."""
    gpu_info = CreateGpuInfo(
      aux_attributes={
        'gl_renderer': 'ANGLE OpenGL',
      }
    )
    RunFakeBrowserStartWithArgsAndGpuInfo([], gpu_info)

  def testVerifyANGLEBackendSuccessSpecified(self):
    """Tests ANGLE backend verification that passes w/ a backend specified."""
    gpu_info = CreateGpuInfo(
      aux_attributes={
        'gl_renderer': 'ANGLE OpenGL',
      }
    )
    RunFakeBrowserStartWithArgsAndGpuInfo(['--use-angle=gl'], gpu_info)

  def testVerifyANGLEBackendFailureUnknownBackend(self):
    """Tests ANGLE backend verification failure due to an unknown backend."""
    gpu_info = CreateGpuInfo(
      aux_attributes={
        'gl_renderer': 'ANGLE foo',
      }
    )
    with self.assertRaisesRegex(
      RuntimeError,
      'Requested ANGLE backend \\(foo\\) had no effect on the browser:.*',
    ):
      RunFakeBrowserStartWithArgsAndGpuInfo(['--use-angle=foo'], gpu_info)

  def testVerifyANGLEBackendFailureMismatchedBackend(self):
    """Tests ANGLE backend verification failure due to mismatched backends."""
    gpu_info = CreateGpuInfo(
      aux_attributes={
        'gl_renderer': 'ANGLE Vulkan',
      }
    )
    with self.assertRaisesRegex(
      RuntimeError,
      'Requested ANGLE backend \\(gl\\) had no effect on the browser:.*',
    ):
      RunFakeBrowserStartWithArgsAndGpuInfo(['--use-angle=gl'], gpu_info)

  def testVerifyCommandDecoderSuccessUnspecified(self):
    """Tests cmd decoder verification that passes w/o a decoder specified."""
    gpu_info = CreateGpuInfo(
      aux_attributes={
        'passthrough_cmd_decoder': True,
      }
    )
    RunFakeBrowserStartWithArgsAndGpuInfo([], gpu_info)

  def testVerifyCommandDecoderSuccessSpecified(self):
    """Tests cmd decoder verification that passes w/ a decoder specified."""
    gpu_info = CreateGpuInfo(
      aux_attributes={
        'passthrough_cmd_decoder': True,
      }
    )
    RunFakeBrowserStartWithArgsAndGpuInfo(
      ['--use-cmd-decoder=passthrough'], gpu_info
    )

  def testVerifyCommandDecoderFailureUnknownDecoder(self):
    """Tests cmd decoder verification that fails due to an unknown decoder."""
    gpu_info = CreateGpuInfo(
      aux_attributes={
        'passthrough_cmd_decoder': True,
      }
    )
    with self.assertRaisesRegex(
      RuntimeError,
      'Requested command decoder \\(foo\\) had no effect on the browser:.*',
    ):
      RunFakeBrowserStartWithArgsAndGpuInfo(['--use-cmd-decoder=foo'], gpu_info)

  def testVerifyCommandDecoderFailureMismatchedDecoder(self):
    """Tests cmd decoder verification that fails due to a mismatched decoder."""
    gpu_info = CreateGpuInfo(
      aux_attributes={
        'passthrough_cmd_decoder': False,
      }
    )
    with self.assertRaisesRegex(
      RuntimeError,
      'Requested command decoder \\(passthrough\\) had no effect on the '
      'browser:.*',
    ):
      RunFakeBrowserStartWithArgsAndGpuInfo(
        ['--use-cmd-decoder=passthrough'], gpu_info
      )

  def testVerifySkiaGraphiteSuccessUnspecified(self):
    """Tests Skia Graphite verification that passes w/o specification."""
    gpu_info = CreateGpuInfo(
      feature_statuses={
        'skia_graphite': 'enabled_on',
      }
    )
    RunFakeBrowserStartWithArgsAndGpuInfo([], gpu_info)

  def testVerifySkiaGraphiteSuccessSpecified(self):
    """Tests Skia Graphite verification that passes w/ specification."""
    gpu_info = CreateGpuInfo(
      feature_statuses={
        'skia_graphite': 'enabled_on',
      }
    )
    RunFakeBrowserStartWithArgsAndGpuInfo(['--enable-skia-graphite'], gpu_info)

    gpu_info = CreateGpuInfo(feature_statuses={})
    RunFakeBrowserStartWithArgsAndGpuInfo(['--disable-skia-graphite'], gpu_info)

  def testVerifySkiaGraphiteFailureMismatchedStatus(self):
    """Tests Skia Graphite verification that fails due to mismatched status."""
    gpu_info = CreateGpuInfo(feature_statuses={})
    with self.assertRaisesRegex(
      RuntimeError,
      'Requested Skia Graphite status \\(graphite-enabled\\) had no effect '
      'on the browser:.*',
    ):
      RunFakeBrowserStartWithArgsAndGpuInfo(
        ['--enable-skia-graphite'], gpu_info
      )

    gpu_info = CreateGpuInfo(
      feature_statuses={
        'skia_graphite': 'enabled_on',
      }
    )
    with self.assertRaisesRegex(
      RuntimeError,
      'Requested Skia Graphite status \\(graphite-disabled\\) had no effect '
      'on the browser:.*',
    ):
      RunFakeBrowserStartWithArgsAndGpuInfo(
        ['--disable-skia-graphite'], gpu_info
      )


class FeatureVerificationWebGPUCompatUnittest(unittest.TestCase):
  def testVerifyCompatContextSuccessUnspecified(self):
    """Tests WebGPU compat verification that passes w/o the es31 flag."""
    gpu_info = CreateGpuInfo(
      aux_attributes={
        'gl_renderer': 'ANGLE OpenGL ES 3.1',
      }
    )
    RunFakeBrowserStartWithArgsAndGpuInfo(
      [], gpu_info, webgpu_compat_cit.WebGpuCompatCtsIntegrationTest
    )

  def testVerifyCompatContextSuccessSpecified(self):
    """Tests WebGPU compat verification that passes w/ the es31 flag."""
    gpu_info = CreateGpuInfo(
      aux_attributes={
        'gl_renderer': 'ANGLE OpenGL ES 3.1',
      }
    )
    RunFakeBrowserStartWithArgsAndGpuInfo(
      ['--use-dawn-features=gl_force_es_31_and_no_extensions'],
      gpu_info,
      webgpu_compat_cit.WebGpuCompatCtsIntegrationTest,
    )

  # TODO(crbug.com/388318201): Uncomment the following test
  # def testVerifyCompatContextFailure(self):
  #   """Tests WebGPU compat verification that fails."""
  #   gpu_info = CreateGpuInfo(aux_attributes={
  #       'gl_renderer': 'ANGLE OpenGL ES 3.2',
  #   })
  #   with self.assertRaisesRegex(RuntimeError,
  #                             'Requested WebGPU compat context min ES31 .*'):
  #     RunFakeBrowserStartWithArgsAndGpuInfo(
  #         ['--use-dawn-features=gl_force_es_31_and_no_extensions'], gpu_info,
  #         webgpu_compat_cit.WebGpuCompatCtsIntegrationTest)


class PreemptArgsUnittest(unittest.TestCase):
  def testNoConflictIsNoOp(self):
    """Tests that no conflict arguments results in a no-op."""
    options = bo.BrowserOptions()
    options.AppendExtraBrowserArgs(['--use-angle=gl', '--another-arg'])
    expected_browser_args = copy.deepcopy(options.extra_browser_args)
    gpu_integration_test._PreemptArguments(
      options, ['--use-webgpu-adapter=swiftshader']
    )
    self.assertEqual(options.extra_browser_args, expected_browser_args)

  def testConflictingArgsRemoved(self):
    for arg in gpu_integration_test._ARGS_TO_PREEMPT:
      options = bo.BrowserOptions()
      options.AppendExtraBrowserArgs([f'{arg}=a', '--another-arg'])
      gpu_integration_test._PreemptArguments(
        options, [f'{arg}=b', '--yet-another-arg']
      )
      self.assertEqual(options.extra_browser_args, set(['--another-arg']))


class IgnoreGpuBlocklistArgsUnittest(unittest.TestCase):
  def _SetUpTestClass(
    self,
    initial_args: list[str] | None = None,
    browser_type: str | None = 'android-chromium',
    platform: Any = None,
  ) -> Type[gpu_integration_test.GpuIntegrationTest]:
    for attr in (
      '_finder_options',
      '_original_finder_options',
      'platform',
      '_last_launched_browser_info',
    ):
      had_own_attr = attr in GpuTestClass.__dict__
      orig_val = GpuTestClass.__dict__.get(attr)

      def _Restore(
        name: str = attr, had: bool = had_own_attr, val: Any = orig_val
      ) -> None:
        if had:
          setattr(GpuTestClass, name, val)
        elif name in GpuTestClass.__dict__:
          delattr(GpuTestClass, name)

      self.addCleanup(_Restore)

    options = fakes.CreateBrowserFinderOptions(browser_type=browser_type)
    if initial_args:
      options.browser_options.AppendExtraBrowserArgs(initial_args)
    GpuTestClass._finder_options = options
    GpuTestClass._original_finder_options = options
    GpuTestClass.platform = platform
    return GpuTestClass

  def testOmittedOnNonAndroidPlatform(self):
    for browser_type in (None, 'release', 'debug', 'cros-chrome'):
      with self.subTest(browser_type=browser_type):
        cls = self._SetUpTestClass(browser_type=browser_type, platform=None)
        args = cls._GenerateAndSanitizeBrowserArgs([])
        self.assertNotIn(cba.IGNORE_POWERVR_WEBGL_BLOCKLIST, args)

    cls = self._SetUpTestClass(
      browser_type='android-chromium',
      platform=fakes.FakePlatform('linux', 'ubuntu'),
    )
    args = cls._GenerateAndSanitizeBrowserArgs([])
    self.assertNotIn(cba.IGNORE_POWERVR_WEBGL_BLOCKLIST, args)

  def testIncludedOnAndroidTarget(self):
    # Before platform is initialized, determined from browser_type.
    cls = self._SetUpTestClass(browser_type='android-chromium', platform=None)
    args = cls._GenerateAndSanitizeBrowserArgs([])
    self.assertIn(cba.IGNORE_POWERVR_WEBGL_BLOCKLIST, args)

    # Once platform is initialized, determined from platform.GetOSName().
    cls = self._SetUpTestClass(
      browser_type=None,
      platform=fakes.FakePlatform('android', 'android-16'),
    )
    args = cls._GenerateAndSanitizeBrowserArgs([])
    self.assertIn(cba.IGNORE_POWERVR_WEBGL_BLOCKLIST, args)

  def testBareIgnoreGpuBlocklistTakesPrecedence(self):
    for flag in ('--ignore-gpu-blocklist', '--ignore-gpu-blocklist='):
      with self.subTest(flag=flag):
        cls = self._SetUpTestClass(
          initial_args=[flag], browser_type='android-chromium', platform=None
        )
        cls.CustomizeBrowserArgs([])
        extra_args = cls._finder_options.browser_options.extra_browser_args
        self.assertIn('--ignore-gpu-blocklist', extra_args)
        self.assertFalse(
          any(arg.startswith('--ignore-gpu-blocklist=') for arg in extra_args)
        )

  def testTargetedIgnoreGpuBlocklistConsolidatesIds(self):
    cls = self._SetUpTestClass(
      initial_args=['--ignore-gpu-blocklist=42'],
      browser_type='android-chromium',
      platform=None,
    )
    cls.CustomizeBrowserArgs([])
    extra_args = cls._finder_options.browser_options.extra_browser_args
    matching = [
      arg for arg in extra_args if arg.startswith('--ignore-gpu-blocklist=')
    ]
    self.assertEqual(len(matching), 1)
    ids = set(matching[0].split('=', 1)[1].split(','))
    self.assertEqual(ids, {'42', '191'})


class GetGPUInfoErrorStringUnittest(unittest.TestCase):
  def testMinimalInformation(self):
    """Tests error string generation w/ the minimum possible information."""
    gpu_info = CreateGpuInfo()
    expected_error = 'primary gpu=device_string'
    self.assertEqual(
      gpu_integration_test._GetGPUInfoErrorString(gpu_info), expected_error
    )

  def testGLRenderer(self):
    """Tests error string generation w/ the GL renderer specified."""
    gpu_info = CreateGpuInfo(
      aux_attributes={
        'gl_renderer': 'foo',
      }
    )
    expected_error = 'primary gpu=device_string, gl_renderer=foo'
    self.assertEqual(
      gpu_integration_test._GetGPUInfoErrorString(gpu_info), expected_error
    )

  def testFeatureStatuses(self):
    """Tests error string generation w/ feature statuses specified."""
    gpu_info = CreateGpuInfo(
      feature_statuses={
        'featureA': 'on',
        'featureB': 'off',
      }
    )
    expected_error = (
      'primary gpu=device_string, feature_statuses=featureA=on,featureB=off'
    )
    self.assertEqual(
      gpu_integration_test._GetGPUInfoErrorString(gpu_info), expected_error
    )

  def testGLRendererAndFeatureStatuses(self):
    """Tests error string generation w/ GL renderer/feature status specified."""
    gpu_info = CreateGpuInfo(
      aux_attributes={
        'gl_renderer': 'foo',
      },
      feature_statuses={'featureA': 'on', 'featureB': 'off'},
    )
    expected_error = (
      'primary gpu=device_string, '
      'gl_renderer=foo, '
      'feature_statuses=featureA=on,featureB=off'
    )
    self.assertEqual(
      gpu_integration_test._GetGPUInfoErrorString(gpu_info), expected_error
    )


class IsolatedWaylandDisplaysUnittest(unittest.TestCase):
  def setUp(self):
    self._orig_env = os.environ.copy()
    GpuTestClass._wayland_server = None
    GpuTestClass._use_isolated_wayland_displays = None

  def tearDown(self):
    if GpuTestClass._wayland_server:
      GpuTestClass._wayland_server.Stop()
      GpuTestClass._wayland_server = None
    GpuTestClass._use_isolated_wayland_displays = None
    os.environ.clear()
    os.environ.update(self._orig_env)

  def testShouldUseIsolatedWaylandDisplaysExplicitTrue(self):
    GpuTestClass._use_isolated_wayland_displays = True
    self.assertTrue(GpuTestClass._ShouldUseIsolatedWaylandDisplays())

  def testShouldUseIsolatedWaylandDisplaysExplicitFalse(self):
    GpuTestClass._use_isolated_wayland_displays = False
    self.assertFalse(GpuTestClass._ShouldUseIsolatedWaylandDisplays())

  def testCommandLineArgs(self):

    def parse(args):
      parser = bo.BrowserFinderOptions().CreateParser()
      GpuTestClass.AddCommandlineArgs(parser)
      return parser.parse_args(args)[0]

    self.assertIsNone(parse([]).use_isolated_wayland_displays)
    self.assertTrue(
      parse(['--use-isolated-wayland-displays']).use_isolated_wayland_displays
    )
    self.assertFalse(
      parse(
        ['--no-use-isolated-wayland-displays']
      ).use_isolated_wayland_displays
    )

  def testShouldUseIsolatedWaylandDisplaysDefaultLinuxWayland(self):
    GpuTestClass._use_isolated_wayland_displays = None
    options = mock.MagicMock()
    options.browser_type = 'exact'
    GpuTestClass._finder_options = options

    with (
      mock.patch('gpu_tests.util.host_information.IsLinux', return_value=True),
      mock.patch(
        'gpu_tests.util.host_information.IsWayland', return_value=True
      ),
    ):
      self.assertTrue(GpuTestClass._ShouldUseIsolatedWaylandDisplays())

  def testShouldUseIsolatedWaylandDisplaysDefaultNonLinux(self):
    GpuTestClass._use_isolated_wayland_displays = None
    with (
      mock.patch('gpu_tests.util.host_information.IsLinux', return_value=False),
      mock.patch(
        'gpu_tests.util.host_information.IsWayland', return_value=True
      ),
    ):
      self.assertFalse(GpuTestClass._ShouldUseIsolatedWaylandDisplays())

  def testShouldUseIsolatedWaylandDisplaysDefaultRemoteBrowser(self):
    GpuTestClass._use_isolated_wayland_displays = None
    options = mock.MagicMock()
    options.browser_type = 'android-chromium'
    GpuTestClass._finder_options = options

    with (
      mock.patch('gpu_tests.util.host_information.IsLinux', return_value=True),
      mock.patch(
        'gpu_tests.util.host_information.IsWayland', return_value=True
      ),
    ):
      self.assertFalse(GpuTestClass._ShouldUseIsolatedWaylandDisplays())

  @mock.patch('gpu_tests.util.wayland_server.WaylandServer')
  def testSetUpAndTearDownProcessSuccess(self, mock_server_class):
    mock_server = mock.MagicMock()
    mock_server_class.return_value = mock_server

    options = mock.MagicMock()
    options.use_isolated_wayland_displays = True
    options.extra_overlay_config_json = None
    options.browser_type = 'exact'
    options.skip_post_test_cleanup_and_debug_info = False
    options.no_browser_restart_on_failure = False
    options.disable_log_uploads = False
    options.enforce_browser_version = False
    options.clear_system_shader_cache = False
    options.Copy.return_value = options

    with (
      mock.patch.object(
        gpu_integration_test.serially_executed_browser_test_case.SeriallyExecutedBrowserTestCase,
        'SetUpProcess',
      ),
      mock.patch.object(
        gpu_integration_test.serially_executed_browser_test_case.SeriallyExecutedBrowserTestCase,
        'TearDownProcess',
      ),
    ):
      GpuTestClass._finder_options = options
      GpuTestClass.child = mock.MagicMock(worker_num=4)

      GpuTestClass.SetUpProcess()

      mock_server_class.assert_called_once_with(worker_num=4)
      mock_server.Start.assert_called_once()
      self.assertIs(GpuTestClass._wayland_server, mock_server)

      GpuTestClass.TearDownProcess()

      mock_server.Stop.assert_called_once()
      self.assertIsNone(GpuTestClass._wayland_server)


class RetrieveAboutGpuUnittest(unittest.TestCase):
  def setUp(self):
    GpuTestClass._args_changed_this_browser_start = True
    GpuTestClass._about_gpu_content = None
    GpuTestClass._test_that_started_browser = None
    GpuTestClass._about_gpu_cache = {}
    GpuTestClass._last_launched_browser_info = (
      gpu_integration_test._BrowserLaunchInfo()
    )
    GpuTestClass.browser = mock.MagicMock()
    GpuTestClass.browser.browser_type = 'release'
    GpuTestClass.tab = mock.MagicMock()

  def testRetrieveAboutGpuSkipsDawnInfoByDefault(self):
    expected_content = 'a' * 2000
    action_runner = GpuTestClass.tab.action_runner
    action_runner.EvaluateJavaScript.return_value = expected_content

    with mock.patch.object(py_utils, 'WaitFor') as mock_wait_for:
      GpuTestClass._RetrieveAboutGpu()

    GpuTestClass.tab.Navigate.assert_called_once_with(
      'chrome://gpu?skip-dawn-info'
    )
    action_runner.WaitForElement.assert_called_once_with(selector='info-view')
    action_runner.WaitForJavaScriptCondition.assert_called_once_with(
      'document.getElementsByTagName("info-view")[0].getSelectionText '
      '!= undefined'
    )
    mock_wait_for.assert_not_called()
    action_runner.EvaluateJavaScript.assert_called_once_with(
      'document.getElementsByTagName("info-view")[0].getSelectionText(true)'
    )
    self.assertEqual(GpuTestClass._about_gpu_content, expected_content)

  def testRetrieveAboutGpuWaitsForDawnInfoWhenOptedIn(self):
    expected_content = 'a' * 2000
    action_runner = GpuTestClass.tab.action_runner
    action_runner.EvaluateJavaScript.side_effect = [
      True,
      expected_content,
    ]

    with mock.patch.object(
      GpuTestClass, '_ShouldCollectDawnInfoInAboutGpu', return_value=True
    ):
      GpuTestClass._RetrieveAboutGpu()

    GpuTestClass.tab.Navigate.assert_called_once_with('chrome://gpu')
    action_runner.WaitForElement.assert_called_once_with(selector='info-view')
    action_runner.WaitForJavaScriptCondition.assert_called_once_with(
      'document.getElementsByTagName("info-view")[0].getSelectionText '
      '!= undefined'
    )
    self.assertEqual(
      action_runner.EvaluateJavaScript.call_args_list,
      [
        mock.call(
          'document.getElementsByTagName("info-view")[0]'
          '.getSelectionText(true).includes("Dawn Info")'
        ),
        mock.call(
          'document.getElementsByTagName("info-view")[0].getSelectionText(true)'
        ),
      ],
    )
    self.assertEqual(GpuTestClass._about_gpu_content, expected_content)

  def testRetrieveAboutGpuDawnInfoTimeoutStillCapturesContent(self):
    expected_content = 'a' * 2000
    GpuTestClass.tab.action_runner.EvaluateJavaScript.return_value = (
      expected_content
    )

    with (
      mock.patch.object(
        GpuTestClass, '_ShouldCollectDawnInfoInAboutGpu', return_value=True
      ),
      mock.patch.object(
        py_utils, 'WaitFor', side_effect=py_utils.TimeoutException('Timed out')
      ) as mock_wait_for,
    ):
      GpuTestClass._RetrieveAboutGpu()

    mock_wait_for.assert_called_once_with(mock.ANY, timeout=15)
    self.assertEqual(GpuTestClass._about_gpu_content, expected_content)

  def testRetrieveAboutGpuSkipsDawnInfoWaitWhenGpuDisabled(self):
    expected_content = 'a' * 2000
    GpuTestClass._last_launched_browser_info = (
      gpu_integration_test._BrowserLaunchInfo(browser_args={cba.DISABLE_GPU})
    )
    GpuTestClass.tab.action_runner.EvaluateJavaScript.return_value = (
      expected_content
    )

    with (
      mock.patch.object(
        GpuTestClass, '_ShouldCollectDawnInfoInAboutGpu', return_value=True
      ),
      mock.patch.object(py_utils, 'WaitFor') as mock_wait_for,
    ):
      GpuTestClass._RetrieveAboutGpu()

    GpuTestClass.tab.Navigate.assert_called_once_with(
      'chrome://gpu?skip-dawn-info'
    )
    mock_wait_for.assert_not_called()
    GpuTestClass.tab.action_runner.EvaluateJavaScript.assert_called_once_with(
      'document.getElementsByTagName("info-view")[0].getSelectionText(true)'
    )
    self.assertEqual(GpuTestClass._about_gpu_content, expected_content)

  def testRetrieveAboutGpuCachesByBrowserArgs(self):
    content_a = 'a' * 2000
    content_b = 'b' * 2000
    GpuTestClass.tab.action_runner.EvaluateJavaScript.side_effect = [
      content_a,
      content_b,
    ]
    instance = GpuTestClass('runTest')
    instance.artifacts = mock.MagicMock()

    # First launch with --arg-a.
    GpuTestClass._last_launched_browser_info = (
      gpu_integration_test._BrowserLaunchInfo(browser_args={'--arg-a'})
    )
    GpuTestClass._args_changed_this_browser_start = True
    GpuTestClass._RetrieveAboutGpu()
    instance._ReportAboutGpu('test_a1')
    self.assertEqual(GpuTestClass._about_gpu_content, content_a)
    self.assertEqual(GpuTestClass._test_that_started_browser, 'test_a1')
    self.assertEqual(GpuTestClass.tab.Navigate.call_count, 1)

    # Switch to --arg-b.
    GpuTestClass._last_launched_browser_info = (
      gpu_integration_test._BrowserLaunchInfo(browser_args={'--arg-b'})
    )
    GpuTestClass._args_changed_this_browser_start = True
    GpuTestClass._RetrieveAboutGpu()
    instance._ReportAboutGpu('test_b1')
    self.assertEqual(GpuTestClass._about_gpu_content, content_b)
    self.assertEqual(GpuTestClass._test_that_started_browser, 'test_b1')
    self.assertEqual(GpuTestClass.tab.Navigate.call_count, 2)

    # Switch back to --arg-a: should use cache without navigating to
    # chrome://gpu.
    GpuTestClass._last_launched_browser_info = (
      gpu_integration_test._BrowserLaunchInfo(browser_args={'--arg-a'})
    )
    GpuTestClass._args_changed_this_browser_start = True
    GpuTestClass._RetrieveAboutGpu()
    self.assertEqual(GpuTestClass.tab.Navigate.call_count, 2)
    self.assertEqual(GpuTestClass._about_gpu_content, content_a)
    self.assertEqual(GpuTestClass._test_that_started_browser, 'test_a1')

    instance._ReportAboutGpu('test_a2')
    instance.artifacts.CreateInMemoryTextArtifact.assert_called_once_with(
      'about_gpu', 'See artifacts for test_a1'
    )

  def testRetrieveAboutGpuCachesSeparatelyForCollectDawnInfo(self):
    content_no_dawn = 'a' * 2000
    content_with_dawn = 'b' * 2000
    GpuTestClass.tab.action_runner.EvaluateJavaScript.side_effect = [
      content_no_dawn,
      True,
      content_with_dawn,
    ]
    instance = GpuTestClass('runTest')
    instance.artifacts = mock.MagicMock()

    # Launch with --arg-a and collect_dawn_info=False.
    GpuTestClass._last_launched_browser_info = (
      gpu_integration_test._BrowserLaunchInfo(
        browser_args={'--arg-a'}, collect_dawn_info=False
      )
    )
    GpuTestClass._args_changed_this_browser_start = True
    GpuTestClass._RetrieveAboutGpu()
    instance._ReportAboutGpu('test_no_dawn')
    self.assertEqual(GpuTestClass._about_gpu_content, content_no_dawn)
    self.assertEqual(GpuTestClass._test_that_started_browser, 'test_no_dawn')
    GpuTestClass.tab.Navigate.assert_called_once_with(
      'chrome://gpu?skip-dawn-info'
    )

    # Same --arg-a, but collect_dawn_info=True: should re-fetch chrome://gpu
    # with Dawn Info instead of reusing the skip-dawn-info cache entry.
    GpuTestClass._last_launched_browser_info = (
      gpu_integration_test._BrowserLaunchInfo(
        browser_args={'--arg-a'}, collect_dawn_info=True
      )
    )
    GpuTestClass._args_changed_this_browser_start = True
    GpuTestClass._RetrieveAboutGpu()
    instance._ReportAboutGpu('test_with_dawn')
    self.assertEqual(GpuTestClass._about_gpu_content, content_with_dawn)
    self.assertEqual(GpuTestClass._test_that_started_browser, 'test_with_dawn')
    self.assertEqual(
      GpuTestClass.tab.Navigate.call_args_list,
      [
        mock.call('chrome://gpu?skip-dawn-info'),
        mock.call('chrome://gpu'),
      ],
    )

  def testRestartBrowserClearsArgsChangedFlag(self):
    GpuTestClass._args_changed_this_browser_start = True
    GpuTestClass.platform = mock.MagicMock()
    GpuTestClass._finder_options = mock.MagicMock()
    with (
      mock.patch.object(GpuTestClass, 'StopBrowser'),
      mock.patch.object(GpuTestClass, 'SetBrowserOptions'),
      mock.patch.object(GpuTestClass, 'StartBrowser'),
    ):
      GpuTestClass._RestartBrowser('test failure')

    self.assertFalse(GpuTestClass._args_changed_this_browser_start)


class ClearSystemShaderCacheUnittest(fake_filesystem_unittest.TestCase):
  def setUp(self):
    self.setUpPyfakefs()
    self.fs.CreateDirectory(tempfile.gettempdir())
    GpuTestClass.child = None
    mock_process = mock.MagicMock()
    mock_process.pid = 1234
    mock_process.create_time.return_value = 5678.9
    process_patcher = mock.patch.object(
      gpu_integration_test.psutil, 'Process', return_value=mock_process
    )
    process_patcher.start()
    self.addCleanup(process_patcher.stop)

  def tearDown(self):
    GpuTestClass.child = None

  def _CreateMockFinderOptions(
    self, clear_system_shader_cache: bool
  ) -> mock.MagicMock:
    options = mock.MagicMock()
    options.use_isolated_wayland_displays = False
    options.extra_overlay_config_json = None
    options.browser_type = 'exact'
    options.skip_post_test_cleanup_and_debug_info = False
    options.no_browser_restart_on_failure = False
    options.disable_log_uploads = False
    options.enforce_browser_version = False
    options.clear_system_shader_cache = clear_system_shader_cache
    options.Copy.return_value = options
    return options

  def testSetUpProcessSkipsShaderCacheClearByDefault(self):
    GpuTestClass._finder_options = self._CreateMockFinderOptions(False)
    with (
      mock.patch.object(
        gpu_integration_test.serially_executed_browser_test_case.SeriallyExecutedBrowserTestCase,
        'SetUpProcess',
      ),
      mock.patch.object(GpuTestClass, '_ClearSystemShaderCache') as mock_clear,
    ):
      GpuTestClass.SetUpProcess()
    mock_clear.assert_not_called()

  def testSetUpProcessCallsShaderCacheClearWhenEnabled(self):
    GpuTestClass._finder_options = self._CreateMockFinderOptions(True)
    with (
      mock.patch.object(
        gpu_integration_test.serially_executed_browser_test_case.SeriallyExecutedBrowserTestCase,
        'SetUpProcess',
      ),
      mock.patch.object(GpuTestClass, '_ClearSystemShaderCache') as mock_clear,
    ):
      GpuTestClass.SetUpProcess()
    mock_clear.assert_called_once_with()

  def testClearSystemShaderCacheWorker1RemovesDirsOnWindows(self):
    home_dir = os.path.join(os.path.sep, 'Users', 'chrome-bot')
    local_dir = os.path.join(home_dir, 'AppData', 'Local')
    locallow_dxcache = os.path.join(
      home_dir, 'AppData', 'LocalLow', 'NVIDIA', 'DXCache'
    )
    local_dxcache = os.path.join(local_dir, 'NVIDIA', 'DXCache')
    cache_file_1 = os.path.join(locallow_dxcache, 'test1.nvph')
    cache_file_2 = os.path.join(local_dxcache, 'test2.nvph')
    self.fs.CreateFile(cache_file_1, contents='1234')
    self.fs.CreateFile(cache_file_2, contents='5678')

    GpuTestClass.child = mock.MagicMock(worker_num=1)
    with (
      mock.patch.object(
        gpu_integration_test.host_information,
        'IsWindows',
        return_value=True,
      ),
      mock.patch.object(os.path, 'expanduser', return_value=home_dir),
      mock.patch.dict(os.environ, {'LOCALAPPDATA': local_dir}),
    ):
      GpuTestClass._ClearSystemShaderCache()

    self.assertFalse(os.path.exists(cache_file_1))
    self.assertFalse(os.path.exists(cache_file_2))
    self.assertFalse(os.path.exists(locallow_dxcache))
    self.assertFalse(os.path.exists(local_dxcache))
    sentinel_file = os.path.join(
      tempfile.gettempdir(), 'cleared_shader_cache_1234_5678'
    )
    self.assertTrue(os.path.exists(sentinel_file))

  def testClearSystemShaderCacheOtherWorkersWaitForRemoval(self):
    sentinel_file = os.path.join(
      tempfile.gettempdir(), 'cleared_shader_cache_1234_5678'
    )

    def _simulate_worker1_sentinel(condition, timeout):
      del timeout
      self.assertFalse(condition())
      self.fs.CreateFile(sentinel_file)
      self.assertTrue(condition())

    GpuTestClass.child = mock.MagicMock(worker_num=2)
    with (
      mock.patch.object(
        gpu_integration_test.host_information,
        'IsWindows',
        return_value=True,
      ),
      mock.patch.object(
        py_utils, 'WaitFor', side_effect=_simulate_worker1_sentinel
      ) as mock_wait_for,
    ):
      GpuTestClass._ClearSystemShaderCache()

    mock_wait_for.assert_called_once()
    self.assertTrue(os.path.exists(sentinel_file))


def _ExtractTestResults(
  test_result: dict[str, dict],
) -> tuple[list[str], list[str], list[str]]:
  delimiter = test_result['path_delimiter']
  failures = []
  successes = []
  skips = []

  def _IsLeafNode(node):
    test_dict = node[1]
    return 'expected' in test_dict and isinstance(test_dict['expected'], str)

  node_queues = []
  for t in test_result['tests']:
    node_queues.append((t, test_result['tests'][t]))
  while node_queues:
    node = node_queues.pop()
    full_test_name, test_dict = node
    if _IsLeafNode(node):
      if all(
        res not in test_dict['expected'].split()
        for res in test_dict['actual'].split()
      ):
        failures.append(full_test_name)
      elif test_dict['expected'] == test_dict['actual'] == 'SKIP':
        skips.append(full_test_name)
      else:
        successes.append(full_test_name)
    else:
      for k in test_dict:
        node_queues.append((f'{full_test_name}{delimiter}{k}', test_dict[k]))
  return successes, failures, skips


if __name__ == '__main__':
  unittest.main(verbosity=2)
