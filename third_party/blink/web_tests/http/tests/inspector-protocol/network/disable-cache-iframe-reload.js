// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests that Network.setCacheDisabled bypasses MemoryCache across repeated iframe reloads.`);

  await dp.Page.enable();
  await dp.Network.enable();
  await dp.Network.setCacheDisabled({cacheDisabled: true});

  async function loadIframe(label, script) {
    let targetRequestId = null;
    let servedFromCache = false;
    let fromDiskCache = false;
    let status = null;
    let finished = false;
    let resolveDone;
    const donePromise = new Promise(resolve => {
      resolveDone = resolve;
    });

    function maybeResolve() {
      if (targetRequestId && status !== null && finished) {
        resolveDone();
      }
    }

    function onRequestWillBeSent(event) {
      if (event.params.request.url.endsWith('/one-script.php')) {
        targetRequestId = event.params.requestId;
        maybeResolve();
      }
    }
    function onRequestServedFromCache(event) {
      if (event.params.requestId === targetRequestId) {
        servedFromCache = true;
      }
    }
    function onResponseReceived(event) {
      if (event.params.requestId === targetRequestId) {
        status = event.params.response.status;
        fromDiskCache = Boolean(event.params.response.fromDiskCache);
        maybeResolve();
      }
    }
    function onLoadingFinished(event) {
      if (event.params.requestId === targetRequestId) {
        finished = true;
        maybeResolve();
      }
    }

    dp.Network.onRequestWillBeSent(onRequestWillBeSent);
    dp.Network.onRequestServedFromCache(onRequestServedFromCache);
    dp.Network.onResponseReceived(onResponseReceived);
    dp.Network.onLoadingFinished(onLoadingFinished);

    try {
      await session.evaluateAsync(script);
      await donePromise;
    } finally {
      dp.Network.offRequestWillBeSent(onRequestWillBeSent);
      dp.Network.offRequestServedFromCache(onRequestServedFromCache);
      dp.Network.offResponseReceived(onResponseReceived);
      dp.Network.offLoadingFinished(onLoadingFinished);
    }

    testRunner.log(
        `${label}: status=${status}, servedFromCache=${servedFromCache}, ` +
        `fromDiskCache=${fromDiskCache}`);
  }

  const iframeUrl = testRunner.url('./resources/one-script.html');
  await loadIframe('Initial load (cache disabled)', `
    new Promise(resolve => {
      const iframe = document.createElement('iframe');
      iframe.id = 'test-iframe';
      iframe.onload = resolve;
      iframe.src = '${iframeUrl}';
      document.body.appendChild(iframe);
    })
  `);

  const reloadScript = `
    new Promise(resolve => {
      const iframe = document.getElementById('test-iframe');
      iframe.onload = resolve;
      iframe.contentWindow.location.reload();
    })
  `;

  await loadIframe('First iframe reload (cache disabled)', reloadScript);
  await loadIframe('Second iframe reload (cache disabled)', reloadScript);

  await dp.Network.setCacheDisabled({cacheDisabled: false});
  await loadIframe('Third iframe reload (cache re-enabled)', reloadScript);

  testRunner.completeTest();
});
