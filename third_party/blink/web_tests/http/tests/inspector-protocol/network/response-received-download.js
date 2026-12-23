// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that Network.responseReceived is emitted for downloads.');

  await dp.Network.enable();

  const downloadUrl =
      'http://127.0.0.1:8000/devtools/network/resources/resource.php?download=1';

  let downloadRequestId = null;
  let responseParams = null;
  let terminalEventKind = null;

  let resolveDone;
  const donePromise = new Promise(resolve => {
    resolveDone = resolve;
  });

  const onRequestWillBeSent = event => {
    if (event.params.request.url === downloadUrl) {
      downloadRequestId = event.params.requestId;
    }
  };
  const onResponseReceived = event => {
    if (event.params.response.url === downloadUrl) {
      responseParams = event.params;
    }
  };
  const onLoadingFinished = event => {
    if (downloadRequestId && event.params.requestId === downloadRequestId) {
      terminalEventKind = 'loadingFinished';
      resolveDone();
    }
  };
  const onLoadingFailed = event => {
    if (downloadRequestId && event.params.requestId === downloadRequestId) {
      terminalEventKind = 'loadingFailed';
      resolveDone();
    }
  };

  dp.Network.onRequestWillBeSent(onRequestWillBeSent);
  dp.Network.onResponseReceived(onResponseReceived);
  dp.Network.onLoadingFinished(onLoadingFinished);
  dp.Network.onLoadingFailed(onLoadingFailed);

  try {
    await session.evaluate(`
      const iframe = document.createElement('iframe');
      iframe.src = ${JSON.stringify(downloadUrl)};
      document.body.appendChild(iframe);
    `);

    await donePromise;
  } finally {
    dp.Network.offRequestWillBeSent(onRequestWillBeSent);
    dp.Network.offResponseReceived(onResponseReceived);
    dp.Network.offLoadingFinished(onLoadingFinished);
    dp.Network.offLoadingFailed(onLoadingFailed);
  }

  if (!responseParams) {
    testRunner.fail(
        `Expected Network.responseReceived before ${terminalEventKind}`);
    return;
  }

  testRunner.log(`Received response for ${responseParams.response.url} ` +
      `(status ${responseParams.response.status}, type ${
                     responseParams.type})`);
  testRunner.completeTest();
});
