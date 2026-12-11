// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startHTML(
      `<!DOCTYPE html>
      <html>
      <head>
      <meta http-equiv="Content-Security-Policy" content="script-src 'self' 'unsafe-inline'">
      <script>
      function testFunction() {
        var foo = 2012;
        debugger;
      }
      </script>
      </head>
      <body></body>
      </html>`,
      'Test that evaluation in the context of top frame will not be blocked by Content-Security-Policy.');

  await dp.Runtime.enable();
  await dp.Debugger.enable();

  const pausedPromise = dp.Debugger.oncePaused();
  const resumedPromise = dp.Debugger.onceResumed();

  await dp.Runtime.evaluate({expression: 'setTimeout(testFunction, 0)'});
  testRunner.log('Set timer for test function.');

  const {params: {callFrames}} = await pausedPromise;
  testRunner.log('Script execution paused.');

  const callFrameId = callFrames[0].callFrameId;

  const evalFoo = await dp.Debugger.evaluateOnCallFrame({
    callFrameId,
    expression: 'foo',
    objectGroup: 'console',
    includeCommandLineAPI: true,
    silent: false,
    returnByValue: false,
    generatePreview: true,
  });
  if (evalFoo.error || evalFoo.result.exceptionDetails) {
    testRunner.fail(
        `Unexpected evaluation failure: ${JSON.stringify(evalFoo)}`);
    return;
  }
  testRunner.log('Evaluated in top frame context: foo = ' +
                 evalFoo.result.result.description);

  const nestedEval = await dp.Debugger.evaluateOnCallFrame({
    callFrameId,
    expression: `eval('foo')`,
    objectGroup: 'console',
    includeCommandLineAPI: true,
    silent: true,
  });
  testRunner.log(
      'Nested eval() via Debugger.evaluateOnCallFrame: ' +
      (nestedEval.result.exceptionDetails?.exception?.description?.split(
           '\n')[0] ??
       nestedEval.result.result?.value));

  await dp.Debugger.resume({terminateOnResume: false});
  await resumedPromise;
  testRunner.log('Script execution resumed.');

  testRunner.completeTest();
});
