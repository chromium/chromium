// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that evaluation in console that throws works fine when script is paused.');

  const scripts = new Map();
  dp.Debugger.onScriptParsed(({params}) => {
    scripts.set(params.scriptId, params.url);
  });

  await dp.Runtime.enable();
  await dp.Debugger.enable();
  await dp.Debugger.setAsyncCallStackDepth({maxDepth: 8});

  await session.evaluate(`
    var globalObj = {
      func: function() {
        throw new Error('globalObj.func');
      },
    };

    function testFunction() {
      var localObj = {
        func: function() {
          throw new Error('localObj.func');
        },
      };
      debugger;
    }

    function scheduleTestFunction() {
      setTimeout(testFunction, 0);
    }
    //# sourceURL=test.js
  `);

  function injectedFunction() {
    var injectedObj = {
      func: function() {
        throw new Error('injectedObj.func');
      },
    };
    return injectedObj.func();
  }

  function formatStackTrace(stackTrace) {
    const lines = [];
    for (let current = stackTrace; current; current = current.parent) {
      if (current.description) {
        lines.push(`  [${current.description}]`);
      }
      for (const frame of current.callFrames) {
        const url = frame.url || scripts.get(frame.scriptId) || '<eval>';
        const fn = frame.functionName || '(anonymous)';
        lines.push(`    ${fn} (${url}:${frame.lineNumber + 1}:${
            frame.columnNumber + 1})`);
      }
    }
    return lines.join('\n');
  }

  const pausedPromise = dp.Debugger.oncePaused();
  const scheduleResult =
      await dp.Runtime.evaluate({expression: 'scheduleTestFunction()'});
  if (scheduleResult.error || scheduleResult.result?.exceptionDetails) {
    testRunner.fail(
        `Failed to schedule testFunction: ${JSON.stringify(scheduleResult)}`);
    return;
  }
  const paused = await pausedPromise;
  const callFrameId = paused.params.callFrames[0].callFrameId;

  try {
    const injectResult = await dp.Runtime.evaluate({
      expression: `${injectedFunction}\n//# sourceURL=injected.js`,
      objectGroup: 'console',
    });
    if (injectResult.error || injectResult.result?.exceptionDetails) {
      testRunner.fail(
          `Failed to inject injectedFunction: ${JSON.stringify(injectResult)}`);
      return;
    }

    for (const expression of ['injectedFunction()',
                              'localObj.func()',
                              'globalObj.func()',
    ]) {
      testRunner.log(`\nEvaluating: ${expression}`);
      const response = await dp.Debugger.evaluateOnCallFrame({
        callFrameId,
        expression,
        objectGroup: 'console',
        includeCommandLineAPI: true,
        silent: false,
        returnByValue: false,
        generatePreview: true,
      });
      if (response.error) {
        testRunner.fail(`Protocol error: ${JSON.stringify(response.error)}`);
        return;
      }
      const {result, exceptionDetails} = response.result;
      if (!exceptionDetails) {
        testRunner.fail(`Expected exceptionDetails for ${expression}`);
        return;
      }
      testRunner.log(
          `Result: ${result.type}/${result.subtype} ${result.className}`);
      testRunner.log(`Exception text: ${exceptionDetails.text}`);
      testRunner.log(`Error.stack:\n${exceptionDetails.exception.description}`);
      testRunner.log(
          `StackTrace:\n${formatStackTrace(exceptionDetails.stackTrace)}`);
    }
  } finally {
    const resumedPromise = dp.Debugger.onceResumed();
    await dp.Debugger.resume({terminateOnResume: false});
    await resumedPromise;
  }

  testRunner.completeTest();
});
