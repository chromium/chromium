# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import unittest
from unittest import mock

from gpu_tests import context_lost_integration_test


class ContextLostIntegrationTestUnittest(unittest.TestCase):
  def setUp(self) -> None:
    self._test = context_lost_integration_test.ContextLostIntegrationTest(
      'runTest'
    )
    self._tab = mock.MagicMock()
    self._test.tab = self._tab

  def testKillGpuProcessCheckCrashCountSuccess(self) -> None:
    events: list[str] = []
    self._tab.EvaluateJavaScript.side_effect = lambda expr: (
      events.append(f'eval:{expr}') or True
    )
    with (
      mock.patch.object(
        self._test,
        '_WaitForPageToFinish',
        side_effect=lambda tab, timeout=None: events.append('wait') or True,
      ) as mock_wait,
      mock.patch.object(
        self._test,
        '_CheckCrashCount',
        side_effect=lambda tab, kills: events.append(f'check:{kills}'),
      ) as mock_check,
    ):
      self._test._KillGPUProcess(2, True, timeout=30)

    self.assertEqual(mock_wait.call_count, 2)
    self.assertEqual(mock_check.call_count, 2)
    self.assertEqual(
      events,
      [
        'eval:window.domAutomationController.reset()',
        'wait',
        'eval:window.domAutomationController._succeeded',
        'eval:chrome.gpuBenchmarking.crashGpuProcess()',
        'check:1',
        'eval:window.domAutomationController.reset()',
        'wait',
        'eval:window.domAutomationController._succeeded',
        'eval:chrome.gpuBenchmarking.crashGpuProcess()',
        'check:2',
      ],
    )

  def testKillGpuProcessCheckCrashCountPreCrashFailureAbortsBeforeCrash(
    self,
  ) -> None:
    def eval_side_effect(expr: str) -> bool:
      if expr == 'window.domAutomationController._succeeded':
        return False
      return True

    self._tab.EvaluateJavaScript.side_effect = eval_side_effect
    with (
      mock.patch.object(self._test, '_WaitForPageToFinish', return_value=True),
      mock.patch.object(self._test, '_CheckCrashCount') as mock_check,
    ):
      with self.assertRaisesRegex(
        AssertionError, 'Test failed during pre-crash setup'
      ):
        self._test._KillGPUProcess(2, True, timeout=30)

    evaluated = [
      call.args[0] for call in self._tab.EvaluateJavaScript.call_args_list
    ]
    self.assertNotIn('chrome.gpuBenchmarking.crashGpuProcess()', evaluated)
    mock_check.assert_not_called()

  def testKillGpuProcessCheckCrashCountPreCrashTimeoutAbortsBeforeCrash(
    self,
  ) -> None:
    with (
      mock.patch.object(self._test, '_WaitForPageToFinish', return_value=False),
      mock.patch.object(self._test, '_CheckCrashCount') as mock_check,
    ):
      with self.assertRaisesRegex(
        AssertionError, 'Timed out waiting for page reset'
      ):
        self._test._KillGPUProcess(1, True, timeout=30)

    evaluated = [
      call.args[0] for call in self._tab.EvaluateJavaScript.call_args_list
    ]
    self.assertEqual(evaluated, ['window.domAutomationController.reset()'])
    mock_check.assert_not_called()

  def testKillGpuProcessWithoutCheckCrashCountWaitsAfterCrash(self) -> None:
    events: list[str] = []
    self._tab.EvaluateJavaScript.side_effect = lambda expr: (
      events.append(f'eval:{expr}') or True
    )
    with (
      mock.patch.object(
        self._test,
        '_WaitForPageToFinish',
        side_effect=lambda tab, timeout=None: events.append('wait') or True,
      ) as mock_wait,
      mock.patch.object(self._test, '_CheckCrashCount') as mock_check,
    ):
      self._test._KillGPUProcess(1, False, timeout=30)

    mock_wait.assert_called_once_with(self._tab, timeout=30)
    mock_check.assert_not_called()
    self.assertEqual(
      events,
      [
        'eval:window.domAutomationController.reset()',
        'eval:chrome.gpuBenchmarking.crashGpuProcess()',
        'wait',
        'eval:window.domAutomationController._succeeded',
      ],
    )

  def testNavigateAndWaitForLoadWaitsForReadyStateAndLoadedFlag(self) -> None:
    events: list[str] = []
    self._tab.action_runner.Navigate.side_effect = lambda *args, **kwargs: (
      events.append('navigate')
    )
    self._tab.action_runner.WaitForJavaScriptCondition.side_effect = (
      lambda *args, **kwargs: events.append('loaded_flag')
    )
    with (
      mock.patch.object(
        self._test, 'UrlOfStaticFilePath', return_value='http://127.0.0.1/test'
      ),
      mock.patch.object(self._test, '_GetWaitTimeout', return_value=45),
    ):
      self._test._NavigateAndWaitForLoad('gpu_process_crash.html')

    self.assertEqual(events, ['navigate', 'loaded_flag'])
    self._tab.action_runner.Navigate.assert_called_once_with(
      'http://127.0.0.1/test',
      script_to_evaluate_on_commit=context_lost_integration_test.harness_script,
      timeout_in_seconds=45,
    )
    self._tab.action_runner.WaitForJavaScriptCondition.assert_called_once_with(
      'window.domAutomationController._loaded', timeout=45
    )


if __name__ == '__main__':
  unittest.main(verbosity=2)
