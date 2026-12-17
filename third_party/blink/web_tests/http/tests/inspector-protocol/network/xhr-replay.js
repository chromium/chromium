// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} =
      await testRunner.startBlank('Tests XHR replaying. Bug 95187\n');

  await dp.Network.enable();

  const finishedWaiters = new Map();
  const finishedIds = new Set();
  const responseStatuses = new Map();

  dp.Network.onResponseReceived(event => {
    responseStatuses.set(event.params.requestId, event.params.response.status);
  });

  dp.Network.onLoadingFinished(event => {
    const requestId = event.params.requestId;
    finishedIds.add(requestId);
    const waiter = finishedWaiters.get(requestId);
    if (waiter) {
      finishedWaiters.delete(requestId);
      waiter();
    }
  });

  dp.Network.onLoadingFailed(event => {
    testRunner.fail(
        `Request ${event.params.requestId} failed: ${event.params.errorText}`);
  });

  function waitForLoadingFinished(requestId) {
    if (finishedIds.has(requestId)) {
      return Promise.resolve();
    }
    return new Promise(resolve => {
      finishedWaiters.set(requestId, resolve);
    });
  }

  function getHeader(headers, targetName) {
    const target = targetName.toLowerCase();
    for (const [name, value] of Object.entries(headers || {})) {
      if (name.toLowerCase() === target) {
        return value;
      }
    }
    return undefined;
  }

  function dumpRequest(request) {
    testRunner.log('Dumping request:');
    testRunner.log('    url: ' + request.url);
    if (request.postData) {
      testRunner.log('    requestFormData: ' + request.postData);
    }
    testRunner.log('    requestMethod: ' + request.method);
    testRunner.log('    test request header value: ' +
                   getHeader(request.headers, 'headerName'));
  }

  function sortedHeadersJson(headers) {
    const sorted = {};
    for (const key of Object.keys(headers || {}).sort()) {
      sorted[key] = headers[key];
    }
    return JSON.stringify(sorted);
  }

  function assertRequestEqual(request1, request2) {
    if (request1.url !== request2.url) {
      testRunner.fail(
          `Requests have different url: ${request1.url} vs ${request2.url}`);
      return;
    }
    if (request1.postData !== request2.postData) {
      testRunner.fail(`Requests have different postData: ${
          request1.postData} vs ${request2.postData}`);
      return;
    }
    if (request1.method !== request2.method) {
      testRunner.fail(`Requests have different method: ${request1.method} vs ${
          request2.method}`);
      return;
    }
    if (sortedHeadersJson(request1.headers) !==
        sortedHeadersJson(request2.headers)) {
      testRunner.fail(`Requests have different headers: ${
          sortedHeadersJson(
              request1.headers)} vs ${sortedHeadersJson(request2.headers)}`);
      return;
    }
  }

  async function testXHRReplay(method, relativeUrl, async, user, password,
                               headers, withCredentials, payload,
                               expectedStatus) {
    const url = testRunner.url(relativeUrl);
    const originalSentPromise =
        dp.Network.onceRequestWillBeSent(event => event.params.type === 'XHR');
    const xhrStatus = await session.evaluateAsync(params => {
      return new Promise(resolve => {
        const xhr = new XMLHttpRequest();
        xhr.onreadystatechange = () => {
          if (xhr.readyState === XMLHttpRequest.DONE) {
            resolve(xhr.status);
          }
        };
        xhr.open(params.method, params.url, params.async, params.user,
                 params.password);
        xhr.withCredentials = params.withCredentials;
        for (const [name, value] of params.headers) {
          xhr.setRequestHeader(name, value);
        }
        xhr.send(params.payload);
      });
    }, {method, url, async, user, password, headers, withCredentials, payload});
    if (xhrStatus !== expectedStatus) {
      testRunner.fail(
          `Expected XHR status ${expectedStatus}, got ${xhrStatus}`);
      return;
    }

    const originalEvent = await originalSentPromise;
    const originalRequestId = originalEvent.params.requestId;
    await waitForLoadingFinished(originalRequestId);
    const originalRequest = originalEvent.params.request;
    dumpRequest(originalRequest);

    const replayedSentPromise =
        dp.Network.onceRequestWillBeSent(event => event.params.type === 'XHR');
    const replayResult =
        await dp.Network.replayXHR({requestId: originalRequestId});
    if (replayResult.error) {
      testRunner.fail(
          `Network.replayXHR failed: ${JSON.stringify(replayResult.error)}`);
      return;
    }

    const replayedEvent = await replayedSentPromise;
    const replayedRequestId = replayedEvent.params.requestId;
    if (replayedRequestId === originalRequestId) {
      testRunner.fail('Expected replayed request to get a new requestId');
      return;
    }
    await waitForLoadingFinished(replayedRequestId);
    const replayedStatus = responseStatuses.get(replayedRequestId);
    // Cached resources (e.g. random-cached.php) may revalidate with 304 Not
    // Modified on replay.
    const validReplayStatuses =
        expectedStatus === 200 ? [200, 304] : [expectedStatus];
    if (!validReplayStatuses.includes(replayedStatus)) {
      testRunner.fail(`Expected replayed status in ${
          JSON.stringify(validReplayStatuses)}, got ${replayedStatus}`);
      return;
    }
    const replayedRequest = replayedEvent.params.request;
    assertRequestEqual(originalRequest, replayedRequest);
  }

  // Non-existent resources/random.php returns HTTP 404 (matching the legacy
  // test) to verify Network.replayXHR preserves method, credentials, custom
  // headers, and POST payload even on 404 responses.
  await testRunner.runTestSuite([
    function testGetStaticAsync() {
      return testXHRReplay('GET', 'resources/empty.html', true, 'user',
                           'password', [['headerName', 'headerValueA']], false,
                           undefined, 200);
    },

    function testGetStaticSync() {
      return testXHRReplay('GET', 'resources/empty.html', false, 'user',
                           'password', [['headerName', 'headerValueB']], false,
                           undefined, 200);
    },

    function testGetCachedAsync() {
      return testXHRReplay('GET', 'resources/random-cached.php', true, 'user',
                           'password', [['headerName', 'headerValueC']], false,
                           undefined, 200);
    },

    function testGetCachedSync() {
      return testXHRReplay('GET', 'resources/random-cached.php', false, 'user',
                           'password', [['headerName', 'headerValueD']], false,
                           undefined, 200);
    },

    function testGetRandomAsync() {
      return testXHRReplay('GET', 'resources/random.php', true, 'user',
                           'password', [['headerName', 'headerValueE']], false,
                           undefined, 404);
    },

    function testGetRandomSync() {
      return testXHRReplay('GET', 'resources/random.php', false, 'user',
                           'password', [['headerName', 'headerValueF']], false,
                           undefined, 404);
    },

    function testPostAsync() {
      return testXHRReplay('POST', 'resources/random.php', true, 'user',
                           'password', [['headerName', 'headerValueG']], false,
                           'payload', 404);
    },

    function testPostSync() {
      return testXHRReplay('POST', 'resources/random.php', false, 'user',
                           'password', [['headerName', 'headerValueH']], false,
                           'payload', 404);
    },
  ]);
})
