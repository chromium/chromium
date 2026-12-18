// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that image largestContentfulPaint::Candidate events emit the ' +
      'backing network requestId.');

  const TracingHelper =
      await testRunner.loadScript('../resources/tracing-test.js');
  const tracingHelper = new TracingHelper(testRunner, session);

  await dp.Page.enable();

  async function runCase(label, htmlFile, imageQuery) {
    testRunner.log(label);
    await tracingHelper.startTracing('devtools.timeline');

    const loadEvent = dp.Page.onceLoadEventFired();
    await dp.Page.navigate({
      url: `http://127.0.0.1:8000/inspector-protocol/resources/${htmlFile}`,
    });
    await loadEvent;

    await session.evaluateAsync(`
      new Promise(resolve => {
        const observer = new PerformanceObserver(list => {
          if (list.getEntries().some(
                  entry => entry.url.includes(${JSON.stringify(imageQuery)}))) {
            observer.disconnect();
            resolve();
          }
        });
        observer.observe({type: 'largest-contentful-paint', buffered: true});
      })
    `);

    const events = await tracingHelper.stopTracing();
    const imageRequests =
        events.filter(e => e.name === 'ResourceSendRequest' &&
                          e.args.data.url.includes(imageQuery));
    const lcpCandidate =
        events.findLast(e => e.name === 'largestContentfulPaint::Candidate' &&
                            e.args.data.type === 'image');
    const lcpRequestId = lcpCandidate?.args?.data?.requestId;
    const matchedRequests =
        typeof lcpRequestId === 'string' && lcpRequestId.length > 0 ?
        imageRequests.filter(e => e.args.data.requestId === lcpRequestId) :
        [];

    const isLinkPreload = e => e.args.data.isLinkPreload;
    testRunner.log(`Image requests (isLinkPreload): ${
        JSON.stringify(imageRequests.map(isLinkPreload))}`);
    testRunner.log(`LCP matched requests (isLinkPreload): ${
        JSON.stringify(matchedRequests.map(isLinkPreload))}`);
  }

  await runCase('Case 1: Reused preload', 'image-lcp-preload-reused.html',
                'square200.png?reused');
  await runCase('Case 2: Mismatched preload', 'image-lcp-preload-mismatch.html',
                'square200.png?mismatch');

  testRunner.completeTest();
});
