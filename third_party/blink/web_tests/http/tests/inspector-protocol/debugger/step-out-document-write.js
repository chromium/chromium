// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that debugger StepOut will skip inlined scripts created by document.write().\n');

  await dp.Page.enable();
  await dp.Runtime.enable();
  await dp.Debugger.enable();

  dp.Runtime.onConsoleAPICalled(({params}) => {
    if (params.type === 'assert' || params.type === 'error') {
      testRunner.log(`Unexpected console.${params.type}: ${
          params.args.map(arg => arg.value ?? arg.description).join(' ')}`);
    }
  });
  dp.Runtime.onExceptionThrown(({params}) => {
    testRunner.log(`Unexpected exception: ${params.exceptionDetails.text}`);
  });

  const scripts = new Map();
  dp.Debugger.onScriptParsed(({params}) => {
    scripts.set(params.scriptId, params.url);
  });

  const targetUrl = testRunner.url('resources/step-out-document-write.html');
  await session.navigate(targetUrl);

  const bp1 = await dp.Debugger.setBreakpointByUrl({
    url: targetUrl,
    lineNumber: 3,
  });
  const bp2 = await dp.Debugger.setBreakpointByUrl({
    url: targetUrl,
    lineNumber: 11,
  });
  if (!bp1.result.locations.length || !bp2.result.locations.length) {
    testRunner.fail(`Expected breakpoints to resolve: bp1=${
        JSON.stringify(bp1.result)}, bp2=${JSON.stringify(bp2.result)}`);
    return;
  }
  testRunner.log('Breakpoints set.');

  function printCallFrames(callFrames) {
    testRunner.log('Call stack:');
    for (let i = 0; i < callFrames.length; ++i) {
      const frame = callFrames[i];
      const rawUrl = scripts.get(frame.location.scriptId) || frame.url;
      const fileName = rawUrl.split('/').pop();
      testRunner.log(`    ${i}) ${frame.functionName} (${fileName}:${
          frame.location.lineNumber + 1})`);
    }
    testRunner.log('');
  }

  const numberOfStepOut = 5;
  let pausedPromise = dp.Debugger.oncePaused();
  const loadEventPromise = dp.Page.onceLoadEventFired();
  const reloadPromise = dp.Page.reload();

  const firstPause = await pausedPromise;
  printCallFrames(firstPause.params.callFrames);

  for (let i = 0; i < numberOfStepOut; ++i) {
    testRunner.log('Executing StepOut...');
    const resumedPromise = dp.Debugger.onceResumed();
    pausedPromise = dp.Debugger.oncePaused();
    await dp.Debugger.stepOut();
    await resumedPromise;
    const pause = await pausedPromise;
    printCallFrames(pause.params.callFrames);
  }

  testRunner.log('Executing Resume...');
  const resumedPromise = dp.Debugger.onceResumed();
  await dp.Debugger.resume();
  await resumedPromise;
  await reloadPromise;
  await loadEventPromise;
  testRunner.log('Page reloaded.');

  const fooFlags =
      await session.evaluate(() => ({foo1: window.foo1, foo2: window.foo2}));
  testRunner.log(`window.foo1=${fooFlags.foo1}, window.foo2=${fooFlags.foo2}`);

  testRunner.completeTest();
});
