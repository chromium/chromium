// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Test that ping request response is recorded.');

  await dp.Network.enable();
  await dp.Runtime.enable();

  const beaconUrl = testRunner.url('resources/empty.html');
  const entries = new Map();
  let targetRequestId = null;

  function getEntry(requestId) {
    let entry = entries.get(requestId);
    if (!entry) {
      entry = {};
      entries.set(requestId, entry);
    }
    return entry;
  }

  let resolveNetworkDone;
  const networkDone = new Promise(resolve => {
    resolveNetworkDone = resolve;
  });

  function maybeResolve() {
    if (!targetRequestId) {
      return;
    }
    const entry = entries.get(targetRequestId);
    if (entry?.loadingFailed) {
      resolveNetworkDone(entry);
      return;
    }
    if (entry?.requestWillBeSent && entry.requestWillBeSentExtraInfo &&
        entry.responseReceived && entry.responseReceivedExtraInfo &&
        entry.loadingFinished) {
      resolveNetworkDone(entry);
    }
  }

  const onRequestWillBeSent = event => {
    const entry = getEntry(event.params.requestId);
    entry.requestWillBeSent = event.params;
    if (event.params.request.url === beaconUrl) {
      targetRequestId = event.params.requestId;
    }
    maybeResolve();
  };
  const onRequestWillBeSentExtraInfo = event => {
    getEntry(event.params.requestId).requestWillBeSentExtraInfo = event.params;
    maybeResolve();
  };
  const onRequestServedFromCache = event => {
    getEntry(event.params.requestId).requestServedFromCache = true;
    maybeResolve();
  };
  const onResponseReceived = event => {
    getEntry(event.params.requestId).responseReceived = event.params;
    maybeResolve();
  };
  const onResponseReceivedExtraInfo = event => {
    getEntry(event.params.requestId).responseReceivedExtraInfo = event.params;
    maybeResolve();
  };
  const onLoadingFinished = event => {
    getEntry(event.params.requestId).loadingFinished = event.params;
    maybeResolve();
  };
  const onLoadingFailed = event => {
    getEntry(event.params.requestId).loadingFailed = event.params;
    maybeResolve();
  };

  dp.Network.onRequestWillBeSent(onRequestWillBeSent);
  dp.Network.onRequestWillBeSentExtraInfo(onRequestWillBeSentExtraInfo);
  dp.Network.onRequestServedFromCache(onRequestServedFromCache);
  dp.Network.onResponseReceived(onResponseReceived);
  dp.Network.onResponseReceivedExtraInfo(onResponseReceivedExtraInfo);
  dp.Network.onLoadingFinished(onLoadingFinished);
  dp.Network.onLoadingFailed(onLoadingFailed);

  const consolePromise = dp.Runtime.onceConsoleAPICalled(
      event => String(event.params.args[0]?.value).startsWith('Beacon sent: '));

  let consoleEvent;
  let entry;
  try {
    await session.evaluate(
        `console.log('Beacon sent: ' + navigator.sendBeacon('${
            beaconUrl}', 'foo'))`);
    [consoleEvent, entry] = await Promise.all([consolePromise, networkDone]);
  } finally {
    dp.Network.offRequestWillBeSent(onRequestWillBeSent);
    dp.Network.offRequestWillBeSentExtraInfo(onRequestWillBeSentExtraInfo);
    dp.Network.offRequestServedFromCache(onRequestServedFromCache);
    dp.Network.offResponseReceived(onResponseReceived);
    dp.Network.offResponseReceivedExtraInfo(onResponseReceivedExtraInfo);
    dp.Network.offLoadingFinished(onLoadingFinished);
    dp.Network.offLoadingFailed(onLoadingFailed);
  }

  const {
    requestWillBeSent,
    requestWillBeSentExtraInfo,
    requestServedFromCache,
    responseReceived,
    responseReceivedExtraInfo,
    loadingFinished,
    loadingFailed
  } = entry;
  if (loadingFailed) {
    testRunner.log(`Loading failed: ${loadingFailed.errorText}`);
    testRunner.completeTest();
    return;
  }
  const response = responseReceived.response;
  const cached = Boolean(requestServedFromCache || response.fromDiskCache ||
                         response.fromPrefetchCache);
  const requestExtraHeaders = requestWillBeSentExtraInfo.headers;
  const responseHeadersText = responseReceivedExtraInfo.headersText;
  const body = await dp.Network.getResponseBody({requestId: targetRequestId});

  testRunner.log(`URL: ${requestWillBeSent.request.url}`);
  testRunner.log(`Type: ${requestWillBeSent.type}`);
  testRunner.log(`Finished: ${Boolean(loadingFinished && !loadingFailed)}`);
  testRunner.log(`Cached: ${cached}`);
  testRunner.log(`Method: ${requestWillBeSent.request.method}`);
  testRunner.log(`POST data: ${requestWillBeSent.request.postData}`);
  testRunner.log(`Status: ${response.status} ${response.statusText}`);
  testRunner.log(`Has extra info: ${Boolean(responseReceived.hasExtraInfo)}`);
  testRunner.log(`ExtraInfo status: ${responseReceivedExtraInfo.statusCode}`);
  testRunner.log(`Has raw request headers: ${
      Object.keys(requestExtraHeaders).length > 0 &&
      requestExtraHeaders['Content-Type'] === 'text/plain;charset=UTF-8' &&
      requestExtraHeaders['Content-Length'] === '3'}`);
  testRunner.log(`Has raw response headers: ${
      typeof responseHeadersText === 'string' &&
      responseHeadersText.startsWith('HTTP/1.1 200 OK\r\n')}`);
  testRunner.log(`Has response body: ${Boolean(body.result?.body)}`);
  testRunner.log(consoleEvent.params.args[0].value);
  testRunner.completeTest();
});
