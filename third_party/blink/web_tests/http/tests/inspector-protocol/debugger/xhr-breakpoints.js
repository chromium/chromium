// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank('Tests XHR breakpoints.');

  const scripts = new Map();
  dp.Debugger.onScriptParsed(({params}) => {
    scripts.set(params.scriptId, params.url);
  });

  await dp.Debugger.enable();
  await session.evaluate(`
      function sendRequest(url)
      {
          var request = new XMLHttpRequest();
          request.open("GET", url, true);
          request.send();
      }
//# sourceURL=xhr-breakpoints.js`);

  let pausedUnexpectedly = true;
  dp.Debugger.onPaused(async ({params}) => {
    if (pausedUnexpectedly) {
      testRunner.log(`Fail, paused unexpectedly (${params.reason}).`);
      await dp.Debugger.resume();
    }
  });

  async function triggerAndWaitForPause(expression, dumpStack = false) {
    pausedUnexpectedly = false;
    const pausedPromise = dp.Debugger.oncePaused();
    const evalPromise = session.evaluate(expression);
    const {params} = await pausedPromise;
    testRunner.log('Script execution paused.');
    if (params.reason !== 'XHR') {
      testRunner.fail(`Expected pause reason 'XHR', got '${params.reason}'.`);
    }
    if (dumpStack) {
      testRunner.log('Call stack:');
      params.callFrames.forEach((frame, i) => {
        const rawUrl = frame.url || scripts.get(frame.location.scriptId) || '';
        const url = rawUrl ? rawUrl.split('/').pop() : '';
        testRunner.log(`    ${i}) ${frame.functionName} (${url}:${
            frame.location.lineNumber + 1})`);
      });
    }
    await dp.Debugger.resume();
    await evalPromise;
    testRunner.log('Script execution resumed.');
    pausedUnexpectedly = true;
  }

  await testRunner.runTestSuite([
    async function testXHRBreakpoint() {
      await dp.DOMDebugger.setXHRBreakpoint({url: 'foo'});
      await triggerAndWaitForPause('sendRequest(\'/foo?a=b\')', true);
      await session.evaluate('sendRequest(\'/bar?a=b\')');
      await dp.DOMDebugger.removeXHRBreakpoint({url: 'foo'});
      await session.evaluate('sendRequest(\'/foo?a=b\')');
    },

    async function testPauseOnAnyXHR() {
      await dp.DOMDebugger.setXHRBreakpoint({url: ''});
      await triggerAndWaitForPause('sendRequest(\'/foo?a=b\')');
      await triggerAndWaitForPause('sendRequest(\'/bar?a=b\')');
      await dp.DOMDebugger.removeXHRBreakpoint({url: ''});
      await session.evaluate('sendRequest(\'/baz?a=b\')');
    },
  ]);
});
