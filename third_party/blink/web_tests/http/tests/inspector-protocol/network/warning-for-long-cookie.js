// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Checks that Set-Cookie headers exceeding 4096 characters are blocked with NameValuePairExceedsMaxSize.');

  const logEntries = [];
  dp.Log.onEntryAdded(event => {
    logEntries.push(event.params.entry);
  });

  await dp.Network.enable();
  await dp.Network.setCacheDisabled({cacheDisabled: true});
  await dp.Log.enable();

  async function fetchAndInspect(url) {
    await dp.Network.clearBrowserCookies();

    let targetRequestId = null;
    const extraInfoByRequestId = new Map();
    const finishedRequestIds = new Set();
    const failedErrorByRequestId = new Map();

    let resolveDone;
    const donePromise = new Promise(resolve => {
      resolveDone = resolve;
    });

    const maybeResolve = () => {
      if (!targetRequestId) {
        return;
      }
      if (failedErrorByRequestId.has(targetRequestId)) {
        resolveDone(null);
        testRunner.fail(
            `Request failed: ${failedErrorByRequestId.get(targetRequestId)}`);
        return;
      }
      const extraInfo = extraInfoByRequestId.get(targetRequestId);
      if (extraInfo && finishedRequestIds.has(targetRequestId)) {
        resolveDone(extraInfo);
      }
    };

    const onRequest = event => {
      if (event.params.request.url === url) {
        targetRequestId = event.params.requestId;
        maybeResolve();
      }
    };
    const onExtraInfo = event => {
      extraInfoByRequestId.set(event.params.requestId, event.params);
      maybeResolve();
    };
    const onFinished = event => {
      finishedRequestIds.add(event.params.requestId);
      maybeResolve();
    };
    const onFailed = event => {
      failedErrorByRequestId.set(event.params.requestId,
                                 event.params.errorText);
      maybeResolve();
    };

    dp.Network.onRequestWillBeSent(onRequest);
    dp.Network.onResponseReceivedExtraInfo(onExtraInfo);
    dp.Network.onLoadingFinished(onFinished);
    dp.Network.onLoadingFailed(onFailed);
    let extraInfo;
    try {
      [, extraInfo] = await Promise.all([
        session.evaluateAsync(
            `fetch('${url}').then(response => response.text())`),
        donePromise,
      ]);
    } finally {
      dp.Network.offRequestWillBeSent(onRequest);
      dp.Network.offResponseReceivedExtraInfo(onExtraInfo);
      dp.Network.offLoadingFinished(onFinished);
      dp.Network.offLoadingFailed(onFailed);
    }
    if (!extraInfo) {
      return;
    }
    const cookiesResponse = await dp.Network.getCookies({urls: [url]});
    if (!cookiesResponse.result) {
      testRunner.fail(`Network.getCookies failed: ${
          JSON.stringify(cookiesResponse.error)}`);
      return;
    }
    testRunner.log({
      url,
      blockedCookies: extraInfo.blockedCookies
                          .map(entry => ({
                                 blockedReasons: entry.blockedReasons,
                                 cookieLineLength: entry.cookieLine.length,
                                 prefix: entry.cookieLine.slice(0, 2),
                               }))
                          .sort((a, b) => a.prefix.localeCompare(b.prefix)),
      storedCookies:
          cookiesResponse.result.cookies
              .map(cookie => ({
                     name: cookie.name,
                     length: cookie.name.length + cookie.value.length,
                   }))
              .sort((a, b) => a.name.localeCompare(b.name)),
    });
  }

  try {
    await fetchAndInspect(
        'http://127.0.0.1:8000/inspector-protocol/network/resources/set-long-cookie.php?length=4096');
    await fetchAndInspect(
        'http://127.0.0.1:8000/inspector-protocol/network/resources/set-long-cookie.php?length=4097');
    // set-two-cookies.php sends two distinct named Set-Cookie headers (a=...,
    // b=...) with name.length + value.length == length (cookieLineLength
    // includes '=' so 4097 name+value bytes produces cookieLineLength 4098).
    await fetchAndInspect(
        'http://127.0.0.1:8000/inspector-protocol/network/resources/set-two-cookies.php?length=4097');
    await fetchAndInspect(
        'http://127.0.0.1:8000/inspector-protocol/network/resources/set-two-cookies.php?length=3072');
    // Oversized Set-Cookie warnings flow via Network.responseReceivedExtraInfo
    // blockedCookies rather than Log.entryAdded.
    testRunner.log({logEntriesCount: logEntries.length});
  } finally {
    await dp.Network.clearBrowserCookies();
    await dp.Network.setCacheDisabled({cacheDisabled: false});
  }
  testRunner.completeTest();
})
