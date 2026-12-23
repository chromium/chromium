// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests the signed exchange information are available when the prefetch failed.\n');

  const requests = [];
  const requestsById = new Map();
  const pendingSxgByUrl = new Map();
  let resolveTargetDone;
  const targetDone = new Promise(resolve => {
    resolveTargetDone = resolve;
  });

  function maybeResolve(request) {
    if (request && /sxg-invalid-validity-url\.sxg/.test(request.url) &&
        request.failed && request.signedExchangeInfo) {
      resolveTargetDone();
    }
  }

  const onRequestWillBeSent = ({params}) => {
    const request = {
      url: params.request.url,
      failed: false,
      resourceType: '',
      signedExchangeInfo: pendingSxgByUrl.get(params.request.url) ?? null,
    };
    pendingSxgByUrl.delete(params.request.url);
    requests.push(request);
    requestsById.set(params.requestId, request);
    maybeResolve(request);
  };
  const onSignedExchangeReceived = ({params}) => {
    // Prefetches omit devtools_navigation_token, so
    // SignedExchangePrefetchHandler emits an empty requestId. Gate the
    // outerResponse.url fallback strictly on !params.requestId so an unexpected
    // non-empty requestId does not mask bugs, and buffer early arrivals until
    // the renderer's requestWillBeSent event arrives.
    const request = params.requestId ?
        requestsById.get(params.requestId) :
        requests.findLast(r => r.url === params.info.outerResponse?.url &&
                              !r.signedExchangeInfo);
    if (request) {
      request.signedExchangeInfo = params.info;
      maybeResolve(request);
      return;
    }
    if (!params.requestId && params.info.outerResponse?.url) {
      pendingSxgByUrl.set(params.info.outerResponse.url, params.info);
    }
  };
  const onLoadingFailed = ({params}) => {
    const request = requestsById.get(params.requestId);
    if (!request) {
      return;
    }
    request.failed = true;
    request.resourceType = (params.type || 'Other').toLowerCase();
    maybeResolve(request);
  };

  dp.Network.onRequestWillBeSent(onRequestWillBeSent);
  dp.Network.onSignedExchangeReceived(onSignedExchangeReceived);
  dp.Network.onLoadingFailed(onLoadingFailed);

  try {
    await dp.Network.enable();
    await session.evaluate(() => {
      const link = document.createElement('link');
      link.rel = 'prefetch';
      link.href = '/loading/sxg/resources/sxg-invalid-validity-url.sxg';
      document.body.appendChild(link);
    });
    await targetDone;
  } finally {
    dp.Network.offRequestWillBeSent(onRequestWillBeSent);
    dp.Network.offSignedExchangeReceived(onSignedExchangeReceived);
    dp.Network.offLoadingFailed(onLoadingFailed);
  }

  for (const request of requests) {
    testRunner.log(`* ${request.url}`);
    testRunner.log(`  failed: ${request.failed}`);
    testRunner.log(`  statusCode: ${
        request.signedExchangeInfo?.outerResponse.status ?? 0}`);
    testRunner.log(`  resourceType: ${request.resourceType}`);
    if (!request.signedExchangeInfo) {
      continue;
    }
    testRunner.log('  SignedExchangeInfo');
    for (const error of request.signedExchangeInfo.errors || []) {
      testRunner.log(`    Error: ${JSON.stringify(error)}`);
    }
  }
  testRunner.completeTest();
});
