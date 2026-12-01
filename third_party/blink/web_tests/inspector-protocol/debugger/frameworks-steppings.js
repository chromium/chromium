// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests stepping into/over/out with framework black-boxing.');

  const scripts = new Map();
  dp.Debugger.onScriptParsed(({params}) => {
    scripts.set(params.scriptId, params.url);
  });
  await dp.Debugger.enable();

  await session.evaluate(`
    var Framework = {};

    Framework.safeRun = function(callback, onSuccess, onException, breakOnUncaught)
    {
        try {
            callback();
            if (onSuccess)
                Framework.safeRun(onSuccess, undefined, onException, breakOnUncaught);
        } catch (e) {
            if (onException)
                Framework.safeRun(onException, undefined, breakOnUncaught ? Framework.breakInFramework : undefined);
            else if (breakOnUncaught)
                Framework.breakInFramework();
        }
    }

    Framework.throwFrameworkException = function(msg)
    {
        throw Error("FrameworkException" + (msg ? ": " + msg : ""));
    }

    Framework.breakInFramework = function()
    {
        debugger;
    }

    Framework.empty = function()
    {
    }

    Framework.doSomeWork = function()
    {
        const numberOfSteps = 50;
        for (var i = 0; i < numberOfSteps; ++i) {
            if (window["dummy property should not exist!" + i]) // Prevent optimizations.
                return i;
            Framework.safeRun(Framework.empty, Framework.empty, Framework.empty, true);
        }
    }

    Framework.bind = function(func, thisObject, var_args)
    {
        var args = Array.prototype.slice.call(arguments, 2);

        function Framework_bound(var_args)
        {
            return func.apply(thisObject, args.concat(Array.prototype.slice.call(arguments)));
        }
        Framework_bound.toString = function()
        {
            return "Framework_bound: " + func;
        };
        return Framework_bound;
    }
    //# sourceURL=framework.js
  `);

  await session.evaluate(`
    function testFunction()
    {
        debugger;
        Framework.safeRun(function callback1() {
            Framework.safeRun(Framework.empty, callback2);
        });
    }

    function callback2()
    {
        Framework.safeRun(Framework.empty, Framework.empty); // Should be skipped: all callbacks are inside frameworks.
        Framework.safeRun(Framework.empty, Framework.throwFrameworkException, callback3); // Should be enough to step into callback3
    }

    function callback3()
    {
        var func = Framework.bind(callback4, null, 1);
        func = Framework.bind(func, null, 2);
        func = Framework.bind(func, null, 3);
        Framework.safeRun(func, Framework.empty);
    }

    function callback4()
    {
        Framework.safeRun(Framework.doSomeWork, function() {
            return 0;
        });
        try {
            Framework.throwFrameworkException("message");
        } catch (e) {
            window.ex = e;
        }
    }
    //# sourceURL=frameworks-steppings.js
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

  function assertNotInFramework(params) {
    const topFrame = params.callFrames[0];
    const url = scripts.get(topFrame.location.scriptId) || '';
    if (frameworkRegex.test(url)) {
      testRunner.log(`FAIL: unexpectedly paused in ${url}:${
          topFrame.location.lineNumber + 1}`);
    }
  }

  function logPaused(params) {
    testRunner.log(formatStackTrace(params.callFrames, params.asyncStackTrace));
    testRunner.log('');
  }

  let pausedPromise = dp.Debugger.oncePaused();
  testRunner.log('Set timer for test function.');
  await session.evaluate('setTimeout(testFunction, 0);');
  let pausedParams = (await pausedPromise).params;
  assertNotInFramework(pausedParams);

  const actions = [
    'Print',                          // debugger;
    'StepInto', 'StepInto', 'Print',  // callback1
    'StepInto', 'Print',              // callback2
    'StepInto', 'Print',              // callback2, skipped
    'StepInto', 'Print',              // callback3
    'StepInto', 'StepInto', 'StepInto', 'StepInto', 'Print',  // callback4
    'StepInto', 'Print',              // anonymous callback
    'StepInto', 'StepInto', 'Print',  // callback4, skipped
    'StepInto', 'Print',              // callback4, inside catch
    'StepOut',  'Print',              // return to callback3
    'StepOver', 'Print',              // return to callback2
    'StepInto', 'Print',              // return to callback1
  ];

  for (const action of actions) {
    if (action === 'Print') {
      logPaused(pausedParams);
      continue;
    }
    testRunner.log(`Executing ${action}...`);
    pausedPromise = dp.Debugger.oncePaused();
    if (action === 'StepOut') {
      await dp.Debugger.stepOut();
    } else if (action === 'StepOver') {
      await dp.Debugger.stepOver();
    } else {
      await dp.Debugger.stepInto();
    }
    pausedParams = (await pausedPromise).params;
    assertNotInFramework(pausedParams);
  }

  await dp.Debugger.resume();
  const exceptionMessage =
      await session.evaluate('window.ex && window.ex.message');
  testRunner.log(`Caught exception: ${exceptionMessage}`);

  testRunner.completeTest();
});
