// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests "Bypass for network" (Network.setBypassServiceWorker) works ' +
      'with CORS requests.');

  await dp.Storage.clearDataForOrigin(
      {origin: 'http://127.0.0.1:8000', storageTypes: 'all'});
  await dp.Storage.clearDataForOrigin(
      {origin: 'http://localhost:8000', storageTypes: 'all'});
  await session.navigate(
      'http://127.0.0.1:8000/inspector-protocol/resources/empty.html');

  // NetworkManager.ts calls Network.enable() before setBypassServiceWorker().
  await dp.Network.enable();

  const swHelper =
      (await testRunner.loadScript('resources/service-worker-helper.js'))(
          dp, session);

  const scriptURL =
      'http://127.0.0.1:8000/inspector-protocol/service-worker/resources/' +
      'service-workers-bypass-for-network-cors-worker.js';
  const scope =
      'http://127.0.0.1:8000/inspector-protocol/service-worker/resources/' +
      'service-workers-bypass-for-network-cors-iframe.html';
  const target =
      'http://localhost:8000/inspector-protocol/service-worker/resources/' +
      'service-workers-bypass-for-network-cors-target.php';
  const frameId = 'frame_id';

  async function testCorsRequests(index) {
    testRunner.log('CORS fetch(): ' + index);
    const fetchData = await session.evaluateAsync(
        (url, id) => document.getElementById(id)
                         .contentWindow.fetch(url, {mode: 'cors'})
                         .then(r => r.text()),
        target + '?type=txt&fetch' + index, frameId);
    if (fetchData !== 'hello') {
      testRunner.fail('fetch response mismatch: ' + fetchData);
    }

    testRunner.log('CORS XHR: ' + index);
    const xhrData = await session.evaluateAsync(
        (url, id) => document.getElementById(id).contentWindow.xhr(url),
        target + '?type=txt&xhr' + index, frameId);
    if (xhrData !== 'hello') {
      testRunner.fail('XHR response mismatch: ' + xhrData);
    }

    testRunner.log('CORS image: ' + index);
    const imgOk = await session.evaluateAsync(
        (url, id) =>
            document.getElementById(id).contentWindow.load_cors_image(url).then(
                () => true, () => false),
        target + '?type=img&img' + index, frameId);
    if (!imgOk) {
      testRunner.fail('CORS image failed: ' + index);
    }
  }

  async function setBypassServiceWorker(bypass) {
    const result = await dp.Network.setBypassServiceWorker({bypass});
    if (result.error) {
      testRunner.fail(`setBypassServiceWorker(${bypass}) failed: ` +
          `${JSON.stringify(result.error)}`);
    }
  }

  async function dumpInterceptedRequests() {
    const data = await session.evaluateAsync(async registrationScope => {
      const reg =
          await navigator.serviceWorker.getRegistration(registrationScope);
      if (!reg || !reg.active) {
        throw new Error('Missing active service worker registration');
      }
      return await new Promise(resolve => {
        const channel = new MessageChannel();
        channel.port1.onmessage = msg => resolve(JSON.stringify(msg.data));
        reg.active.postMessage({port: channel.port2}, [channel.port2]);
      });
    }, scope);

    testRunner.log('Intercepted requests:');
    for (const request of JSON.parse(data)) {
      testRunner.log(' url: ' + request.url);
      testRunner.log(' mode: ' + request.mode);
    }
  }

  await swHelper.installSWAndWaitForActivated(scriptURL, {scope});

  testRunner.log('Loading an iframe.');
  await session.evaluateAsync((url, id) => new Promise((resolve, reject) => {
                                const iframe = document.createElement('iframe');
                                iframe.id = id;
                                iframe.onload = () => resolve();
                                iframe.onerror = () =>
                                    reject(new Error('Failed to load iframe'));
                                iframe.src = url;
                                document.body.appendChild(iframe);
                              }),
                              scope, frameId);
  testRunner.log('The iframe loaded.');

  await testCorsRequests('1');

  testRunner.log('Enable bypassServiceWorker');
  await setBypassServiceWorker(true);
  await testCorsRequests('2');

  testRunner.log('Disable bypassServiceWorker');
  await setBypassServiceWorker(false);
  await testCorsRequests('3');

  // The worker has no respondWith(), so its fetch log directly verifies
  // that phase 2 CORS requests bypassed the service worker.
  await dumpInterceptedRequests();

  await dp.Storage.clearDataForOrigin(
      {origin: 'http://127.0.0.1:8000', storageTypes: 'all'});
  await dp.Storage.clearDataForOrigin(
      {origin: 'http://localhost:8000', storageTypes: 'all'});
  testRunner.completeTest();
})
