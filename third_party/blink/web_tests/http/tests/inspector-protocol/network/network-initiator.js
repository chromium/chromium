// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startBlank(
      'Tests resources initiator for images initiated by IMG tag, static CSS, CSS rules, fonts, modules, and XHR.');

  await dp.Page.enable();
  await dp.Network.enable();
  await dp.Network.setCacheDisabled({cacheDisabled: true});
  await dp.Network.clearBrowserCache();

  const pageUrl = testRunner.url('resources/network-initiator-frame.html');
  const expectedResources = [
    testRunner.url('resources/network-initiator.css'),
    testRunner.url('resources/abe.png?size=100'),
    testRunner.url('resources/abe.png?size=200'),
    testRunner.url('resources/abe.png?size=300'),
    testRunner.url('resources/abe.png?size=400'),
    testRunner.url('resources/test.css'),
    testRunner.url('resources/empty.html'),
    testRunner.url('resources/network-initiator-module1.js'),
    testRunner.url('resources/network-initiator-module2.js'),
    testRunner.url('resources/example.ttf'),
    testRunner.url('resources/example2.ttf'),
  ];
  const expectedSet = new Set(expectedResources);
  const expectedFailedUrls = new Set([
    testRunner.url('resources/example.ttf'),
    testRunner.url('resources/example2.ttf'),
  ]);
  const sentByUrl = new Map();
  const urlByRequestId = new Map();
  const terminalIds = new Set();
  const unexpectedFailures = [];

  let resolveAllDone;
  const allDonePromise = new Promise(resolve => {
    resolveAllDone = resolve;
  });

  function maybeResolve() {
    if (unexpectedFailures.length > 0) {
      resolveAllDone();
      return;
    }
    if (sentByUrl.size !== expectedSet.size) {
      return;
    }
    for (const url of expectedResources) {
      const entry = sentByUrl.get(url);
      if (!entry || !terminalIds.has(entry.requestId)) {
        return;
      }
    }
    resolveAllDone();
  }

  function onRequestWillBeSent(event) {
    const {requestId, request} = event.params;
    const url = request.url;
    urlByRequestId.set(requestId, url);
    if (expectedSet.has(url)) {
      if (sentByUrl.has(url)) {
        unexpectedFailures.push(`Duplicate request for ${url}`);
      } else {
        sentByUrl.set(url, event.params);
      }
      maybeResolve();
    } else if (url !== pageUrl) {
      unexpectedFailures.push(`Unexpected request URL: ${url}`);
      maybeResolve();
    }
  }

  function onLoadingFinished(event) {
    terminalIds.add(event.params.requestId);
    maybeResolve();
  }

  function onLoadingFailed(event) {
    const {requestId, errorText} = event.params;
    terminalIds.add(requestId);
    const url = urlByRequestId.get(requestId) ?? requestId;
    if (!expectedFailedUrls.has(url)) {
      unexpectedFailures.push(`Request failed for ${url}: ${errorText}`);
    }
    maybeResolve();
  }

  dp.Network.onRequestWillBeSent(onRequestWillBeSent);
  dp.Network.onLoadingFinished(onLoadingFinished);
  dp.Network.onLoadingFailed(onLoadingFailed);

  try {
    const loadPromise = dp.Page.onceLoadEventFired();
    const navResult = await dp.Page.navigate({url: pageUrl});
    if (navResult.error || navResult.result?.errorText) {
      testRunner.fail(`Navigation failed: ${
          JSON.stringify(navResult.error ?? navResult.result.errorText)}`);
      return;
    }
    await Promise.all([loadPromise, allDonePromise]);
  } finally {
    dp.Network.offRequestWillBeSent(onRequestWillBeSent);
    dp.Network.offLoadingFinished(onLoadingFinished);
    dp.Network.offLoadingFailed(onLoadingFailed);
  }

  if (unexpectedFailures.length > 0) {
    testRunner.fail(unexpectedFailures.join('\n'));
    return;
  }

  for (const url of expectedResources) {
    const entry = sentByUrl.get(url);
    if (!entry) {
      testRunner.fail(`Missing request for ${url}`);
      return;
    }
    const {request, initiator} = entry;
    testRunner.log(`${request.url}: ${initiator.type}`);
    if (initiator.url) {
      testRunner.log(`    ${initiator.url} ${initiator.lineNumber} ${
          initiator.columnNumber}`);
    }
    const frame =
        (initiator.stack?.callFrames ?? []).find(frame => frame.lineNumber);
    if (frame) {
      testRunner.log(`    ${frame.functionName} ${frame.url} ${
          frame.lineNumber} ${frame.columnNumber}`);
    }
  }

  testRunner.completeTest();
});
