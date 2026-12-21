// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests side-effect checks for Runtime.evaluate and Debugger.evaluateOnCallFrame.');

  await Promise.all([
    dp.Runtime.enable(),
    dp.Debugger.enable(),
  ]);

  const expressionWithSideEffect = '(async function(){ await 1; })()';
  const expressionWithoutSideEffect = '1 + 1';

  // Matches REPL/console evaluate options from
  // ConsoleModel.evaluateCommandInConsole and JavaScriptREPL.evaluate (without
  // wall-clock timeout to avoid bot flakes).
  const replOptions = {
    objectGroup: 'console',
    includeCommandLineAPI: true,
    silent: false,
    returnByValue: false,
    generatePreview: true,
    userGesture: false,
    awaitPromise: false,
    disableBreaks: true,
    replMode: true,
  };
  // Matches console-style CallFrame.evaluate options from
  // ConsoleModel.evaluateCommandInConsole and JavaScriptREPL.evaluate.
  const callFrameConsoleOptions = {
    objectGroup: 'console',
    includeCommandLineAPI: true,
    silent: false,
    returnByValue: false,
    generatePreview: true,
  };
  // Matches DebuggerPlugin popover evaluation options.
  const callFramePopoverOptions = {
    objectGroup: 'popover',
    includeCommandLineAPI: false,
    silent: true,
    returnByValue: false,
    generatePreview: false,
  };

  await runtimeTestCase(expressionWithSideEffect, true);
  await runtimeTestCase(expressionWithSideEffect, false);
  await runtimeTestCase(expressionWithoutSideEffect, true);
  await runtimeTestCase(expressionWithoutSideEffect, false);

  await runtimeTestCase(expressionWithSideEffect, true, 'replMode',
                        replOptions);
  await runtimeTestCase(expressionWithSideEffect, false, 'replMode',
                        replOptions);
  await runtimeTestCase(expressionWithoutSideEffect, true, 'replMode',
                        replOptions);
  await runtimeTestCase(expressionWithoutSideEffect, false, 'replMode',
                        replOptions);

  await session.evaluate(`
    function testFunction() {
      debugger;
    }
  `);

  const pausedPromise = dp.Debugger.oncePaused();
  const evalPromise = session.evaluate('testFunction();');
  const {params: {callFrames: [{callFrameId}]}} = await pausedPromise;
  testRunner.log('Script execution paused.');

  await debuggerTestCase(callFrameId, expressionWithSideEffect, true);
  await debuggerTestCase(callFrameId, expressionWithSideEffect, false);
  await debuggerTestCase(callFrameId, expressionWithoutSideEffect, true);
  await debuggerTestCase(callFrameId, expressionWithoutSideEffect, false);

  await debuggerTestCase(callFrameId, expressionWithSideEffect, true,
                         'console options', callFrameConsoleOptions);
  await debuggerTestCase(callFrameId, expressionWithSideEffect, false,
                         'console options', callFrameConsoleOptions);
  await debuggerTestCase(callFrameId, expressionWithoutSideEffect, true,
                         'console options', callFrameConsoleOptions);
  await debuggerTestCase(callFrameId, expressionWithoutSideEffect, false,
                         'console options', callFrameConsoleOptions);
  await debuggerTestCase(callFrameId, expressionWithSideEffect, true,
                         'popover options', callFramePopoverOptions);
  await debuggerTestCase(callFrameId, expressionWithoutSideEffect, true,
                         'popover options', callFramePopoverOptions);

  const resumedPromise = dp.Debugger.onceResumed();
  await dp.Debugger.resume({terminateOnResume: false});
  await resumedPromise;
  await evalPromise;
  testRunner.log('Script execution resumed.');

  testRunner.completeTest();

  async function runtimeTestCase(expression, throwOnSideEffect, label = '',
                                 extraOptions = {}) {
    const suffix = label ? ` (${label})` : '';
    testRunner.log(`\nTesting Runtime.evaluate for ${
        expression} with throwOnSideEffect ${throwOnSideEffect}${suffix}`);
    const response = await dp.Runtime.evaluate(
        {expression, throwOnSideEffect, ...extraOptions});
    printDetails(response);
  }

  async function debuggerTestCase(callFrameId, expression, throwOnSideEffect,
                                  label = '', extraOptions = {}) {
    const suffix = label ? ` (${label})` : '';
    testRunner.log(`\nTesting Debugger.evaluateOnCallFrame for ${
        expression} with throwOnSideEffect ${throwOnSideEffect}${suffix}`);
    const response = await dp.Debugger.evaluateOnCallFrame(
        {callFrameId, expression, throwOnSideEffect, ...extraOptions});
    printDetails(response);
  }

  function printDetails(response) {
    if (response.error) {
      testRunner.fail(`Error: ${JSON.stringify(response.error)}`);
      return;
    }
    const {result, exceptionDetails} = response.result;
    if (exceptionDetails) {
      const exceptionDescription = exceptionDetails.exception.description;
      testRunner.log(`Exception: ${exceptionDescription.split('\n')[0]}`);
    } else if (result) {
      testRunner.log(`Result: ${result.description ?? result.value}`);
    } else {
      testRunner.fail(`Unexpected response: ${JSON.stringify(response)}`);
    }
  }
});
