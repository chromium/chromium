// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that debugger StepInto will step into inlined scripts created by document.write().');

  const scripts = new Map();
  dp.Debugger.onScriptParsed(event => {
    scripts.set(event.params.scriptId, event.params.url);
  });

  dp.Runtime.onConsoleAPICalled(event => {
    testRunner.log(`Console ${event.params.type}: ${
        event.params.args.map(arg => arg.value ?? arg.description).join(' ')}`);
  });
  dp.Runtime.onExceptionThrown(event => {
    testRunner.log(`Exception: ${event.params.exceptionDetails.text}`);
  });

  await dp.Page.enable();
  await dp.Runtime.enable();
  await dp.Debugger.enable();
  await dp.Debugger.setAsyncCallStackDepth({maxDepth: 32});

  const targetUrl = testRunner.url('resources/step-into-document-write.html');
  await session.navigate(targetUrl);

  const bp = await dp.Debugger.setBreakpointByUrl({
    url: targetUrl,
    lineNumber: 4,
    columnNumber: 0,
  });
  if (!bp.result.breakpointId || bp.result.locations.length === 0) {
    testRunner.fail(`Failed to set breakpoint: ${JSON.stringify(bp)}`);
    return;
  }
  testRunner.log('Breakpoint set.');

  function formatFrame(frame) {
    const location = frame.location || frame;
    const rawUrl = frame.url || scripts.get(location.scriptId) || '';
    const url = rawUrl ? rawUrl.split('/').pop() : '';
    return `${frame.functionName} (${url}:${location.lineNumber + 1})`;
  }

  function logPausedStack(params) {
    testRunner.log('Call stack:');
    params.callFrames.forEach((frame, index) => {
      testRunner.log(`    ${index}) ${formatFrame(frame)}`);
    });
    let asyncTrace = params.asyncStackTrace;
    while (asyncTrace) {
      if (asyncTrace.description) {
        testRunner.log(`    [${asyncTrace.description}]`);
      }
      asyncTrace.callFrames.forEach((frame, index) => {
        testRunner.log(`    ${index}) ${formatFrame(frame)}`);
      });
      asyncTrace = asyncTrace.parent;
    }
  }

  const numberOfStepInto = 7;
  let nextPaused = dp.Debugger.oncePaused();
  const loadEventPromise = dp.Page.onceLoadEventFired();
  const reloadPromise = dp.Page.reload();

  for (let i = 0; i <= numberOfStepInto; ++i) {
    const {params} = await nextPaused;
    if (i === 0 &&
        (!params.hitBreakpoints ||
         !params.hitBreakpoints.includes(bp.result.breakpointId))) {
      testRunner.fail(
          `Expected pause on breakpoint ${bp.result.breakpointId}, got ${
              JSON.stringify(params.hitBreakpoints)}`);
      return;
    }
    logPausedStack(params);
    if (i < numberOfStepInto) {
      nextPaused = dp.Debugger.oncePaused();
      testRunner.log('Executing StepInto...');
      await dp.Debugger.stepInto();
    } else {
      testRunner.log('Executing Resume...');
      await dp.Debugger.resume();
    }
  }

  await reloadPromise;
  await loadEventPromise;
  testRunner.log('Page reloaded.');

  const fooResult = await dp.Runtime.evaluate({expression: 'window.foo'});
  if (fooResult.result.result.value !== true) {
    testRunner.fail(`Expected window.foo to be true, got ${
        JSON.stringify(fooResult.result.result)}`);
    return;
  }

  testRunner.completeTest();
})
