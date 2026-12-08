// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests "Bypass for network" (Network.setBypassServiceWorker) works ' +
      'with navigations.');

  const origin = 'http://127.0.0.1:8000';
  const resources = `${origin}/inspector-protocol/service-worker/resources/`;
  const scriptURL =
      resources + 'service-workers-bypass-for-network-navigation-worker.js';
  const scope =
      resources + 'service-workers-bypass-for-network-navigation-iframe.html';

  await dp.Storage.clearDataForOrigin({origin, storageTypes: 'all'});
  await session.navigate(`${origin}/inspector-protocol/resources/empty.html`);
  await dp.Network.enable();

  const swHelper =
      (await testRunner.loadScript('resources/service-worker-helper.js'))(
          dp, session);
  await swHelper.installSWAndWaitForActivated(scriptURL, {scope});

  async function setBypassServiceWorker(bypass) {
    const result = await dp.Network.setBypassServiceWorker({bypass});
    if (result.error) {
      testRunner.fail(`setBypassServiceWorker(${bypass}) failed: ` +
          `${JSON.stringify(result.error)}`);
      return false;
    }
    return true;
  }

  async function loadIframe(frameId) {
    testRunner.log('Loading an iframe.');
    const responsePromise = dp.Network.onceResponseReceived(
        event => event.params.type === 'Document' &&
            event.params.response.url === scope);
    const [responseEvent, bodyText] = await Promise.all([
      responsePromise,
      session.evaluateAsync(
          (url, id) => {
            return new Promise((resolve, reject) => {
              const iframe = document.createElement('iframe');
              iframe.id = id;
              iframe.onload = () => {
                resolve(iframe.contentWindow.document.body.innerText);
              };
              iframe.onerror = () => {
                reject(new Error(`Failed to load iframe ${id}`));
              };
              iframe.src = url;
              document.body.appendChild(iframe);
            });
          },
          scope, frameId),
    ]);
    testRunner.log('The iframe loaded.');
    testRunner.log(` fromServiceWorker: ${
        responseEvent.params.response.fromServiceWorker}`);
    testRunner.log(` body: ${bodyText}`);
  }

  await loadIframe('frame_id1');

  testRunner.log('Enable BypassServiceWorker.');
  if (!(await setBypassServiceWorker(true))) {
    return;
  }
  await loadIframe('frame_id2');

  testRunner.log('Disable BypassServiceWorker.');
  if (!(await setBypassServiceWorker(false))) {
    return;
  }
  await loadIframe('frame_id3');

  await dp.Storage.clearDataForOrigin({origin, storageTypes: 'all'});
  testRunner.completeTest();
})
