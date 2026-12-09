// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests "Bypass for network" (Network.setBypassServiceWorker) shouldn't be served by ServiceWorker-controlled speculation rules prefetches.\n`);

  await dp.Storage.clearDataForOrigin(
      {origin: 'http://127.0.0.1:8000', storageTypes: 'all'});

  await dp.Network.enable();
  await dp.Page.enable();
  await dp.Preload.enable();

  const resources = '/inspector-protocol/prefetch/resources/';
  const scriptURL = resources + 'bypass-service-worker-worker.js';
  const scope = resources + 'bypass-service-worker-target.html';
  const targetURL = 'http://127.0.0.1:8000' + scope;

  const swHelper = (await testRunner.loadScript(
      '../service-worker/resources/service-worker-helper.js'))(dp, session);
  await swHelper.installSWAndWaitForActivated(scriptURL, {scope});

  // Prefetch the URL (served by the ServiceWorker).
  const initialBypassResult =
      await dp.Network.setBypassServiceWorker({bypass: false});
  if (initialBypassResult.error) {
    testRunner.fail(`setBypassServiceWorker failed: ${
        JSON.stringify(initialBypassResult.error)}`);
    return;
  }

  const prefetchResponsePromise = dp.Network.onceResponseReceived(
      event => event.params.type === 'Prefetch' &&
          event.params.response.url === targetURL);
  const prefetchReadyPromise = dp.Preload.oncePrefetchStatusUpdated(event => {
    if (event.params.prefetchUrl !== targetURL) {
      return false;
    }
    if (event.params.status === 'Failure') {
      testRunner.fail(`Prefetch failed: ${event.params.prefetchStatus}`);
    }
    return event.params.status === 'Ready';
  });

  await session.evaluate(url => {
    const script = document.createElement('script');
    script.type = 'speculationrules';
    script.textContent = JSON.stringify({
      prefetch: [
        {
          source: 'list',
          urls: [url],
        },
      ],
    });
    document.body.appendChild(script);
  }, scope);

  const [prefetchResponse] =
      await Promise.all([prefetchResponsePromise, prefetchReadyPromise]);
  testRunner.log(`Prefetch fromServiceWorker: ${
      prefetchResponse.params.response.fromServiceWorker}`);

  // Navigate to the URL (served by the network), i.e. the prefetched result
  // shouldn't be used.
  const bypassResult = await dp.Network.setBypassServiceWorker({bypass: true});
  if (bypassResult.error) {
    testRunner.fail(
        `setBypassServiceWorker failed: ${JSON.stringify(bypassResult.error)}`);
    return;
  }

  const loadPromise = dp.Page.onceLoadEventFired();
  const navigationResponsePromise = dp.Network.onceResponseReceived(
      event => event.params.type === 'Document' &&
          event.params.response.url === targetURL);
  await session.evaluate(url => {
    location.href = url;
  }, scope);
  const [, navigationResponse] =
      await Promise.all([loadPromise, navigationResponsePromise]);
  testRunner.log(`Navigation fromServiceWorker: ${
      navigationResponse.params.response.fromServiceWorker}`);
  testRunner.log(`Navigation fromPrefetchCache: ${
      navigationResponse.params.response.fromPrefetchCache}`);

  const bodyText =
      await session.evaluate(() => document.body.textContent.trim());
  testRunner.log(bodyText);

  await dp.Storage.clearDataForOrigin(
      {origin: 'http://127.0.0.1:8000', storageTypes: 'all'});
  testRunner.completeTest();
});
