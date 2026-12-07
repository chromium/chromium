// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that stepping into blackboxed framework will not pause on ' +
      'setTimeout() inside the framework.');

  const scripts = new Map();
  dp.Debugger.onScriptParsed(({params}) => {
    scripts.set(params.scriptId, params.url);
  });
  await dp.Debugger.enable();

  await session.evaluate(`
    var Framework = {};

    Framework.schedule = function(callback, delay)
    {
        setTimeout(callback, delay || 0);
    }

    Framework.scheduleUntilDone = function(callback, delay)
    {
        Framework.schedule(Framework_scheduleUntilDone, delay);

        function Framework_scheduleUntilDone()
        {
            if (callback && callback())
                return;
            Framework.schedule(Framework_scheduleUntilDone, delay);
        }
    }
    //# sourceURL=framework.js
  `);

  await session.evaluate(`
    var counter = 0;

    function testFunction()
    {
        Framework.scheduleUntilDone(callback, 0);
    }

    function callback()
    {
        ++counter;
        if (counter === 1)
            stop();
        return counter === 2;
    }

    function stop()
    {
        debugger;
    }
    //# sourceURL=frameworks-step-into-skips-setTimeout.js
  `);

  const frameworkRegex = /framework\.js$/;
  await dp.Debugger.setBlackboxPatterns({patterns: [frameworkRegex.source]});
  await dp.Debugger.setAsyncCallStackDepth({maxDepth: 8});

  function formatStackTrace(callFrames, asyncStackTrace) {
    const results = ['Call stack:'];
    function printFrames(frames) {
      let printed = 0;
      for (const frame of frames) {
        const {scriptId, lineNumber} = frame.location || frame;
        const url = scripts.get(scriptId) || '';
        const isFramework = frameworkRegex.test(url);
        const prefix = isFramework ? '  * ' : '    ';
        const fileName = url ? url.split('/').pop() : '(anonymous)';
        results.push(`${prefix}${printed++}) ${
            frame.functionName ||
            '(anonymous)'} (${fileName}:${lineNumber + 1})`);
      }
      return printed;
    }

    printFrames(callFrames);
    for (let st = asyncStackTrace; st; st = st.parent) {
      results.push(`    [${st.description || 'Async Call'}]`);
      if (!printFrames(st.callFrames)) {
        results.pop();
      }
    }
    return results.join('\n');
  }

  function logPaused(params) {
    testRunner.log(formatStackTrace(params.callFrames, params.asyncStackTrace));
  }

  let pausedPromise = dp.Debugger.oncePaused();
  testRunner.log('Set timer for test function.');
  await session.evaluate('setTimeout(testFunction, 0);');
  logPaused((await pausedPromise).params);

  const actions = ['StepOut', 'StepInto', 'StepInto'];
  for (const action of actions) {
    testRunner.log(`\nExecuting ${action}...`);
    pausedPromise = dp.Debugger.oncePaused();
    if (action === 'StepOut') {
      await dp.Debugger.stepOut();
    } else {
      await dp.Debugger.stepInto();
    }
    logPaused((await pausedPromise).params);
  }

  await dp.Debugger.resume();
  const finalCounter = await session.evaluate('counter');
  testRunner.log(`Final counter: ${finalCounter}`);

  testRunner.completeTest();
});
