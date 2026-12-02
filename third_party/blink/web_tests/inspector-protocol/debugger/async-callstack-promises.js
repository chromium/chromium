// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests asynchronous call stacks for Promises.\n');

  const scripts = new Map();
  dp.Debugger.onScriptParsed(({params}) => {
    scripts.set(params.scriptId, params.url);
  });
  await dp.Debugger.enable();
  await dp.Debugger.setAsyncCallStackDepth({maxDepth: 32});

  await session.evaluate(`${'\n'.repeat(10)}
      function timeoutPromise(value, ms)
      {
          return new Promise(function promiseCallback(resolve, reject) {
              function resolvePromise()
              {
                  resolve(value);
              }
              function rejectPromise()
              {
                  reject(value);
              }
              if (value instanceof Error)
                  setTimeout(rejectPromise, ms || 0);
              else
                  setTimeout(resolvePromise, ms || 0);
          });
      }

      function settledPromise(value)
      {
          function resolveCallback(resolve, reject)
          {
              resolve(value);
          }
          function rejectCallback(resolve, reject)
          {
              reject(value);
          }
          if (value instanceof Error)
              return new Promise(rejectCallback);
          else
              return new Promise(resolveCallback);
      }

      function testFunction()
      {
          setTimeout(testFunctionTimeout, 0);
      }

      function testFunctionTimeout()
      {
          var functions = [doTestPromiseConstructor, doTestSettledPromises, doTestChainedPromises, doTestPromiseAll, doTestThrowFromChain, doTestPromiseResolveAndReject];
          for (var i = 0; i < functions.length; ++i)
              functions[i]();
      }

      function thenCallback(value)
      {
          debugger;
      }

      function errorCallback(error)
      {
          debugger;
      }

      function doTestPromiseConstructor()
      {
          new Promise(function promiseCallback(resolve, reject) {
              resolve(1);
              debugger;
          });
      }

      function doTestSettledPromises()
      {
          settledPromise("resolved").then(thenCallback, errorCallback);
          settledPromise(Error("rejected")).then(thenCallback, errorCallback);
      }

      function doTestChainedPromises()
      {
          timeoutPromise(1).then(function chained1() {
              debugger;
              return timeoutPromise(2);
          }).then(function chained2() {
              debugger;
              return 3;
          }).then(function chained3() {
              debugger;
              return settledPromise(4);
          }).then(function chained4() {
              debugger;
              return timeoutPromise(5);
          }).then(thenCallback, errorCallback);

          timeoutPromise(1)
              .then(JSON.stringify)
              .then(JSON.parse)
              .then(function afterJSONStringifyAndParse() {
                  debugger;
              });
      }

      function doTestPromiseAll()
      {
          Promise.all([11, 22, 33, 44, 55].map(timeoutPromise))
              .then(thenCallback, errorCallback);
      }

      function doTestThrowFromChain()
      {
          timeoutPromise(1).then(function chained1() {
              return timeoutPromise(2);
          }).then(function chained2() {
              return settledPromise(3);
          }).then(function chained3() {
              throw Error("thrown from chained3");
          }).then(function chained4() {
              return timeoutPromise(5);
          }).catch(function catchCallback() {
              debugger;
          });

          timeoutPromise(1).then(function chained1() {
              return timeoutPromise(2);
          }).then(function chained2() {
              return timeoutPromise(3);
          }).then(function chained3() {
              return timeoutPromise(Error(4));
          }).then(function chained4() {
              return timeoutPromise(5);
          }).catch(function catchCallback() {
              debugger;
          });
      }

      function doTestPromiseResolveAndReject()
      {
          Promise.resolve(1).then(thenCallback, errorCallback);
          Promise.reject(Error("2")).then(thenCallback, errorCallback);
      }
      //# sourceURL=async-callstack-promises.js
  `);

  function formatStackTrace(callFrames, asyncStackTrace) {
    const lines = ['Call stack:'];
    function appendFrames(frames) {
      frames.forEach((f, i) => {
        const {scriptId, lineNumber} = f.location || f;
        const url = (scripts.get(scriptId) || '').split('/').pop();
        lines.push(`    ${i}) ${f.functionName || '(anonymous)'} (${url}:${
            lineNumber + 1})`);
      });
    }
    appendFrames(callFrames);
    for (let st = asyncStackTrace; st; st = st.parent) {
      if (!st.callFrames.length) {
        continue;
      }
      lines.push(`    [${st.description || 'Async Call'}]`);
      appendFrames(st.callFrames);
    }
    return lines.join('\n') + '\n';
  }

  const totalDebuggerStatements = 14;
  const callStacksOutput = [];
  let pausedPromise = dp.Debugger.oncePaused();
  testRunner.log('Set timer for test function.');
  await session.evaluate(`
    setTimeout(testFunction, 0);
    //# sourceURL=schedule-test-function.js
  `);

  for (let step = 0; step < totalDebuggerStatements; ++step) {
    const {params: {callFrames, asyncStackTrace}} = await pausedPromise;
    callStacksOutput.push(formatStackTrace(callFrames, asyncStackTrace));
    pausedPromise =
        step + 1 < totalDebuggerStatements ? dp.Debugger.oncePaused() : null;
    if (pausedPromise) {
      await dp.Debugger.resume();
    }
  }

  let extraPause = false;
  dp.Debugger.onPaused(() => {
    extraPause = true;
  });
  const resumedPromise = dp.Debugger.onceResumed();
  await dp.Debugger.resume();
  await resumedPromise;
  await session.evaluateAsync('new Promise(resolve => setTimeout(resolve, 0))');
  if (extraPause) {
    testRunner.fail('Unexpected extra pause.');
    return;
  }

  testRunner.log('Captured call stacks in no particular order:');
  callStacksOutput.sort();
  for (const output of callStacksOutput) {
    testRunner.log(output);
  }
  testRunner.completeTest();
});
