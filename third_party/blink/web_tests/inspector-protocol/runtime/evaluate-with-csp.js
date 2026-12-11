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
try {
  window.pageEvalResult = String(eval('1+2'));
} catch (e) {
  window.pageEvalResult = e.name + ': ' + e.message;
}
</script>
</head>
<body></body>
</html>`,
      'Tests that Runtime.evaluate works even if eval is prohibited by Content-Security-Policy.');

  await dp.Runtime.enable();

  const pageEval = await dp.Runtime.evaluate({
    expression: 'window.pageEvalResult',
    returnByValue: true,
  });
  testRunner.log(`Page eval('1+2'): ${pageEval.result.result.value}`);

  const evalExpr = await dp.Runtime.evaluate({expression: '1+2'});
  testRunner.log(evalExpr.result, 'Runtime.evaluate("1+2"):');

  const evalExprDisallowUnsafeEval = await dp.Runtime.evaluate({
    expression: '1+2',
    objectGroup: 'console',
    includeCommandLineAPI: true,
    silent: false,
    returnByValue: false,
    generatePreview: true,
    userGesture: true,
    awaitPromise: false,
    replMode: true,
    allowUnsafeEvalBlockedByCSP: false,
  });
  testRunner.log(
      evalExprDisallowUnsafeEval.result,
      'Runtime.evaluate("1+2", allowUnsafeEvalBlockedByCSP: false, replMode: true):');

  const evalNested = await dp.Runtime.evaluate({expression: 'eval("1+2")'});
  testRunner.log(evalNested.result, 'Runtime.evaluate("eval(\\"1+2\\")"):');

  const evalBlocked = await dp.Runtime.evaluate({
    expression: 'eval("1+2")',
    allowUnsafeEvalBlockedByCSP: false,
  });
  testRunner.log(
      {
        text: evalBlocked.result.exceptionDetails.text,
        className: evalBlocked.result.exceptionDetails.exception.className,
        message:
            evalBlocked.result.exceptionDetails.exception.description.split(
                '\n')[0],
      },
      'Runtime.evaluate("eval(\\"1+2\\")", allowUnsafeEvalBlockedByCSP: false):');

  testRunner.completeTest();
})
