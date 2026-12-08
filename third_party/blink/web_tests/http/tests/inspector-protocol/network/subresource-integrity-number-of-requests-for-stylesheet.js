// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startURL(
      '../resources/test-page.html',
      'Verify that only one request is made for basic stylesheet requests with integrity attribute.\n');

  await dp.Network.enable();
  await dp.Runtime.enable();

  const stylesheetRequests = [];
  dp.Network.onRequestWillBeSent(event => {
    if (/sri-style\.css/.test(event.params.request.url)) {
      stylesheetRequests.push(event.params.request.url);
    }
  });

  await dp.Runtime.evaluate({
    expression: `
      // Regression test for https://crbug.com/573269.
      function loadIFrame() {
        var iframe = document.createElement('iframe');
        iframe.src = '${
        testRunner.url('resources/style-with-integrity-frame.html')}';
        document.body.appendChild(iframe);
      }
    `,
    objectGroup: 'console',
  });

  const consoleMessage = dp.Runtime.onceConsoleAPICalled();
  await dp.Runtime.evaluate(
      {expression: 'loadIFrame()', objectGroup: 'console'});
  const {args, stackTrace} = (await consoleMessage).params;

  if (stylesheetRequests.length !== 1) {
    testRunner.fail(`expected 1 request for sri-style.css, got ${
        stylesheetRequests.length}: ${stylesheetRequests.join(', ')}`);
    return;
  }
  const {url, lineNumber} = stackTrace.callFrames[0];
  testRunner.log(`${url.substring(url.lastIndexOf('/') + 1)}:${
      lineNumber + 1} ${args.map(arg => arg.value).join(' ')}`);
  testRunner.completeTest();
});
