// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that if an image is cached and the server responds with 304, the image MIME type is shown correctly.');

  const pageUrl =
      'http://127.0.0.1:8000/devtools/network/resources/cached-image.html';
  const imageUrl =
      'http://127.0.0.1:8000/devtools/network/resources/resource.php?type=image&cached=1';

  await dp.Page.enable();
  await dp.Network.enable();
  await dp.Network.setCacheDisabled({cacheDisabled: false});
  await dp.Network.clearBrowserCache();

  async function runAndCaptureImageRequest(action) {
    let targetRequestId = null;
    const requestUrls = new Map();
    const responseById = new Map();
    const extraInfoById = new Map();
    const finishedIds = new Set();
    const failures = [];
    let resolveImage;
    const imagePromise = new Promise(resolve => {
      resolveImage = resolve;
    });

    function maybeResolve() {
      if (!targetRequestId || !responseById.has(targetRequestId) ||
          !finishedIds.has(targetRequestId)) {
        return;
      }
      const responseParams = responseById.get(targetRequestId);
      if (responseParams.hasExtraInfo && !extraInfoById.has(targetRequestId)) {
        return;
      }
      resolveImage({
        responseParams,
        extraInfoParams: extraInfoById.get(targetRequestId),
      });
    }

    function onRequestWillBeSent(event) {
      requestUrls.set(event.params.requestId, event.params.request.url);
      if (event.params.request.url === imageUrl) {
        targetRequestId = event.params.requestId;
        maybeResolve();
      }
    }
    function onResponseReceived(event) {
      responseById.set(event.params.requestId, event.params);
      maybeResolve();
    }
    function onResponseReceivedExtraInfo(event) {
      extraInfoById.set(event.params.requestId, event.params);
      maybeResolve();
    }
    function onLoadingFinished(event) {
      finishedIds.add(event.params.requestId);
      maybeResolve();
    }
    function onLoadingFailed(event) {
      const url = requestUrls.get(event.params.requestId);
      if (url === pageUrl || url === imageUrl) {
        failures.push(`Request failed (${url}): ${event.params.errorText}`);
        resolveImage(null);
      }
    }

    dp.Network.onRequestWillBeSent(onRequestWillBeSent);
    dp.Network.onResponseReceived(onResponseReceived);
    dp.Network.onResponseReceivedExtraInfo(onResponseReceivedExtraInfo);
    dp.Network.onLoadingFinished(onLoadingFinished);
    dp.Network.onLoadingFailed(onLoadingFailed);
    const loadPromise = dp.Page.onceLoadEventFired();

    try {
      await action();
      const [captured] = await Promise.all([imagePromise, loadPromise]);
      if (failures.length > 0 || !captured) {
        testRunner.fail(failures.join('\n') ||
                        'Failed to capture image request.');
        return null;
      }
      return captured;
    } finally {
      dp.Network.offRequestWillBeSent(onRequestWillBeSent);
      dp.Network.offResponseReceived(onResponseReceived);
      dp.Network.offResponseReceivedExtraInfo(onResponseReceivedExtraInfo);
      dp.Network.offLoadingFinished(onLoadingFinished);
      dp.Network.offLoadingFailed(onLoadingFailed);
    }
  }

  function hasHeader(headers, headerName) {
    const target = headerName.toLowerCase();
    return Object.keys(headers || {})
        .some(name => name.toLowerCase() === target);
  }

  function logRequestResult(captured) {
    const {response} = captured.responseParams;
    const status = captured.extraInfoParams?.statusCode ?? response.status;
    const wireHasContentType =
        hasHeader(captured.extraInfoParams?.headers, 'content-type');
    testRunner.log(`${response.url} ${status} ${
        response.mimeType} (wireHasContentType=${wireHasContentType})`);
  }

  const first =
      await runAndCaptureImageRequest(() => session.navigate(pageUrl));
  if (first) {
    logRequestResult(first);
  }

  const reload = await runAndCaptureImageRequest(() => dp.Page.reload());
  testRunner.log('Page reloaded.');
  if (reload) {
    logRequestResult(reload);
  }

  testRunner.completeTest();
});
