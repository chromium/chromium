// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests requests loaded from disk cache have correct timing\n');

  await dp.Runtime.enable();
  await dp.Network.enable();

  const scriptUrl = testRunner.url('resources/cached-script.php');
  await session.evaluate(`
    var scriptElement;
    function loadScript() {
      scriptElement = document.createElement('script');
      scriptElement.src = ${JSON.stringify(scriptUrl)};
      document.head.appendChild(scriptElement);
    }

    function unloadScript() {
      scriptElement.remove();
    }
  `);

  // CDP reports Blink MemoryCache hits via a separate requestServedFromCache
  // event (keyed only by requestId) rather than a field on Network.Response.
  const servedFromCacheRequestIds = new Set();
  dp.Network.onRequestServedFromCache(event => {
    servedFromCacheRequestIds.add(event.params.requestId);
  });
  dp.Network.onLoadingFailed(event => {
    testRunner.fail(
        `Unexpected Network.loadingFailed: ${event.params.errorText}`);
  });

  // Unlike legacy DevTools tests (where NetworkManager aggregated network
  // events automatically), correlate CDP events directly by requestId.
  async function loadScriptAndCapture() {
    let scriptRequestId = null;
    // Capture requestId on responseReceived so loadingFinished matches the
    // same request; responseReceived always precedes loadingFinished in CDP.
    const responseReceived = dp.Network.onceResponseReceived(event => {
      if (event.params.response.url === scriptUrl) {
        scriptRequestId = event.params.requestId;
        return true;
      }
      return false;
    });
    const loadingFinished = dp.Network.onceLoadingFinished(
        event => event.params.requestId === scriptRequestId);
    // Wait for both network completion and console output ('Done.') so script
    // execution finishes before the caller detaches <script> and forces GC.
    const scriptExecuted = dp.Runtime.onceConsoleAPICalled(
        event => event.params.args[0]?.value === 'Done.');

    await session.evaluate('loadScript()');
    const [{params: {response}}] = await Promise.all([
      responseReceived,
      loadingFinished,
      scriptExecuted,
    ]);
    return {
      fromMemoryCache: servedFromCacheRequestIds.has(scriptRequestId),
      response,
    };
  }

  function logResponseInfo({fromMemoryCache, response}) {
    testRunner.log('URL:' + response.url);
    testRunner.log('from memory cache: ' + fromMemoryCache);
    testRunner.log('from disk cache: ' + Boolean(response.fromDiskCache));
    testRunner.log('has timing: ' + Boolean(response.timing));
    testRunner.log('');
  }

  // First load with cache disabled so cached-script.php is fetched from the
  // network and populates the HTTP disk cache.
  await dp.Network.setCacheDisabled({cacheDisabled: true});
  const firstLoad = await loadScriptAndCapture();
  logResponseInfo(firstLoad);

  // Detach the <script>, run GC, and call setCacheDisabled(true) (which evicts
  // Blink's MemoryCache) so the reload hits the HTTP disk cache rather than
  // MemoryCache.
  await session.evaluate('unloadScript()');
  await dp.HeapProfiler.collectGarbage();
  await dp.Network.setCacheDisabled({cacheDisabled: true});

  await dp.Network.setCacheDisabled({cacheDisabled: false});
  const secondLoad = await loadScriptAndCapture();
  logResponseInfo(secondLoad);

  testRunner.log('Second request starts later than first: ' +
                 (secondLoad.response.timing.requestTime >
                  firstLoad.response.timing.requestTime));
  testRunner.completeTest();
});
