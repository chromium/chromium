// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} =
      await testRunner.startBlank('Tests resource priorities.');

  await dp.Network.enable();
  await dp.Network.clearBrowserCache();
  await session.navigate(
      'http://127.0.0.1:8000/inspector-protocol/network/resources/empty.html');

  await session.evaluate(`
      function sendSyncScriptRequest() {
        const iframe = document.createElement('iframe');
        document.body.appendChild(iframe);
        iframe.contentDocument.write('<html><body><script src="http://localhost:8000/inspector-protocol/resources/empty.js?sync"></s' + 'cript>;</body></html>');
      }

      function sendAsyncScriptRequest() {
        const iframe = document.createElement('iframe');
        document.body.appendChild(iframe);
        iframe.contentDocument.write('<html><body><script src="http://localhost:8000/inspector-protocol/resources/empty.js?async" async></s' + 'cript>;</body></html>');
      }

      function sendModuleScriptRequest() {
        const iframe = document.createElement('iframe');
        document.body.appendChild(iframe);
        iframe.contentDocument.write('<html><body><script type="module" src="resource-priority-module1.js"></s' + 'cript>;</body></html>');
      }

      function sendXHRSync() {
        const xhr = new XMLHttpRequest();
        xhr.open('GET', 'empty.html?xhr-sync', false);
        xhr.send();
      }

      function sendXHRAsync() {
        const xhr = new XMLHttpRequest();
        xhr.open('GET', 'empty.html?xhr-async');
        xhr.send();
      }

      function sendImageRequest() {
        const img = document.createElement('img');
        img.src = 'abe.png?image';
        document.body.appendChild(img);
      }

      function sendStyleRequest() {
        const link = document.createElement('link');
        link.rel = 'stylesheet';
        link.href = 'test.css?style';
        document.head.appendChild(link);
      }

      function sendScriptRequestPrecededByImage() {
        const iframe = document.createElement('iframe');
        document.body.appendChild(iframe);
        // Pause the parsing-blocking script with dp.Fetch until the preload
        // scanner dispatches the following requests before the main <img>.
        iframe.srcdoc = '<html><body><script src="/inspector-protocol/resources/empty.js?blocking&sendScriptRequestPrecededByImage"></s'
            + 'cript><img src="abe.png?precedingScript">'
            + '<script src="http://localhost:8000/inspector-protocol/resources/empty.js?precededByImage"></s'
            + 'cript>;</body></html>';
      }

      function sendScriptRequestPrecededByPreloadedImage() {
        const iframe = document.createElement('iframe');
        document.body.appendChild(iframe);
        iframe.srcdoc = '<html><body><link href="abe.png?preloaded" rel=preload as=image>'
            + '<link rel="stylesheet" type="text/css" href="http://localhost:8000/inspector-protocol/network/resources/test.css?precededByPreloadedImage">'
            + '<img src="abe.png?preloaded"></body></html>';
      }

      function sendStyleRequestPrecededByImage() {
        const iframe = document.createElement('iframe');
        document.body.appendChild(iframe);
        iframe.srcdoc = '<html><body><script src="/inspector-protocol/resources/empty.js?blocking&sendStyleRequestPrecededByImage"></s'
            + 'cript><img src="abe.png?precedingStyle">'
            + '<link rel="stylesheet" type="text/css" href="http://localhost:8000/inspector-protocol/network/resources/test.css?precededByImage">'
            + '</body></html>';
      }

      function sendStyleRequestPrecededByPreloadedImage() {
        const iframe = document.createElement('iframe');
        document.body.appendChild(iframe);
        iframe.srcdoc = '<html><body><link href="abe.png?preloaded" rel=preload as=image>'
            + '<script src="http://localhost:8000/inspector-protocol/resources/empty.js?precededByPreloadedImage"></s'
            + 'cript><img src="abe.png?preloaded"></body></html>';
      }

      function sendScriptsFromDocumentWriteAfterImage() {
        const iframe = document.createElement('iframe');
        document.body.appendChild(iframe);
        iframe.srcdoc = '<html><body><script src="/inspector-protocol/resources/empty.js?blocking&sendScriptsFromDocumentWriteAfterImage"></s'
            + 'cript><img src="abe.png?precedingDocWrite">'
            + '<script src="resource-priority-docwrite.js"></s'
            + 'cript></body></html>';
      }

      function createIFrame() {
        const iframe = document.createElement('iframe');
        iframe.src = 'empty.html?iframe';
        document.head.appendChild(iframe);
      }
  `);

  const actions = [
    {fn: 'sendSyncScriptRequest', requests: 1},
    {fn: 'sendAsyncScriptRequest', requests: 1},
    {fn: 'sendModuleScriptRequest', requests: 2},
    {
      fn: 'sendScriptRequestPrecededByImage',
      requests: 3,
      blockingPreloadCount: 3
    },
    {
      fn: 'sendScriptRequestPrecededByPreloadedImage',
      requests: 2,
    },
    {
      fn: 'sendStyleRequestPrecededByImage',
      requests: 3,
      blockingPreloadCount: 3
    },
    {
      fn: 'sendStyleRequestPrecededByPreloadedImage',
      requests: 2,
    },
    {fn: 'sendXHRSync', requests: 1},
    {fn: 'sendXHRAsync', requests: 1},
    {fn: 'sendImageRequest', requests: 1},
    {fn: 'sendStyleRequest', requests: 1},
    {fn: 'createIFrame', requests: 1},
    {
      fn: 'sendScriptsFromDocumentWriteAfterImage',
      requests: 6,
      blockingPreloadCount: 3,
    },
  ];

  async function runAction({fn, requests, blockingPreloadCount = 0}) {
    const started = [];
    const terminalIds = new Set();
    let failedError = null;
    let pausedRequestId = null;
    let blockingContinued = false;
    let resolveDone;
    const donePromise = new Promise(resolve => {
      resolveDone = resolve;
    });

    const maybeContinueBlockingScript = async () => {
      if (!pausedRequestId || blockingContinued) {
        return;
      }
      if (started.length < blockingPreloadCount && !failedError) {
        return;
      }
      blockingContinued = true;
      const result =
          await dp.Fetch.continueRequest({requestId: pausedRequestId});
      if (result.error && !failedError) {
        failedError = `Fetch.continueRequest failed: ${result.error.message}`;
        resolveDone();
      }
    };

    const maybeResolve = () => {
      if (failedError) {
        void maybeContinueBlockingScript();
        resolveDone();
        return;
      }
      if (started.length > requests) {
        failedError = `Expected ${requests} requests for ${fn}, got ${
            started.length}: ${started.map(entry => entry.name).join(', ')}`;
        void maybeContinueBlockingScript();
        resolveDone();
        return;
      }
      if (started.length === requests &&
          started.every(entry => terminalIds.has(entry.requestId))) {
        resolveDone();
      }
    };

    const onRequest = event => {
      const {requestId, request} = event.params;
      started.push({
        requestId,
        name: request.url.split('/').pop(),
        initialPriority: request.initialPriority,
      });
      void maybeContinueBlockingScript();
      maybeResolve();
    };
    const onFinished = event => {
      terminalIds.add(event.params.requestId);
      maybeResolve();
    };
    const onFailed = event => {
      failedError = `${event.params.requestId}: ${event.params.errorText}`;
      terminalIds.add(event.params.requestId);
      maybeResolve();
    };
    const onRequestPaused = event => {
      if (pausedRequestId !== null) {
        if (!failedError) {
          failedError = `Unexpected extra paused request in ${fn}: ${
              event.params.request.url}`;
        }
        void dp.Fetch.continueRequest({requestId: event.params.requestId});
        resolveDone();
        return;
      }
      pausedRequestId = event.params.requestId;
      void maybeContinueBlockingScript();
    };

    dp.Network.onRequestWillBeSent(onRequest);
    dp.Network.onLoadingFinished(onFinished);
    dp.Network.onLoadingFailed(onFailed);
    if (blockingPreloadCount) {
      dp.Fetch.onRequestPaused(onRequestPaused);
      await dp.Fetch.enable({
        patterns: [{
          urlPattern: `*empty.js?blocking&${fn}*`,
          requestStage: 'Request',
        }],
      });
    }
    try {
      await Promise.all([
        session.evaluate(`${fn}()`),
        donePromise,
      ]);
    } finally {
      if (blockingPreloadCount) {
        await dp.Fetch.disable();
        dp.Fetch.offRequestPaused(onRequestPaused);
      }
      dp.Network.offRequestWillBeSent(onRequest);
      dp.Network.offLoadingFinished(onFinished);
      dp.Network.offLoadingFailed(onFailed);
    }
    if (failedError) {
      testRunner.fail(`Unexpected failure in ${fn}: ${failedError}`);
      return false;
    }

    testRunner.log(fn);
    for (const entry of started) {
      testRunner.log(
          `Request: ${entry.name} priority: ${entry.initialPriority}`);
    }
    return true;
  }

  for (const action of actions) {
    if (!(await runAction(action))) {
      return;
    }
  }

  testRunner.completeTest();
});
