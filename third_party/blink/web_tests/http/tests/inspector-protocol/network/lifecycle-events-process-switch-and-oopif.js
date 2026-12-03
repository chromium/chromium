(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, session, dp} = await testRunner.startBlank(
      `Tests connection and security fields across a cross-process ` +
      `navigation, an out-of-process iframe, multiple sessions on the same ` +
      `target, and Network.disable followed by Network.enable.`);

  const siteA = 'https://127.0.0.1:8443/inspector-protocol/network/resources/';
  const siteB =
      'https://devtools.oopif.test:8443/inspector-protocol/network/resources/';

  function describe(label, response) {
    testRunner.log(`--- ${label}`);
    testRunner.log(`status: ${response.status}`);
    testRunner.log(`securityState: ${response.securityState}`);
    testRunner.log(`has securityDetails: ${!!response.securityDetails}`);
    testRunner.log(`remoteIPAddress: ${response.remoteIPAddress}`);
    testRunner.log(`remotePort: ${response.remotePort}`);
    testRunner.log(`protocol: ${response.protocol}`);
  }

  // Returns the response of the first request on `targetDp` whose response URL
  // is `url`, when the loadingFinished event of that request arrives.
  function finishedResponse(targetDp, url) {
    return new Promise(resolve => {
      let response;
      const onResponse = event => {
        if (!response && event.params.response.url === url) {
          response = event.params;
        }
      };
      const onFinished = event => {
        if (response && event.params.requestId === response.requestId) {
          targetDp.Network.offResponseReceived(onResponse);
          targetDp.Network.offLoadingFinished(onFinished);
          resolve(response.response);
        }
      };
      targetDp.Network.onResponseReceived(onResponse);
      targetDp.Network.onLoadingFinished(onFinished);
    });
  }

  async function fetchAndDescribe(targetSession, targetDp, url, label) {
    const finished = finishedResponse(targetDp, url);
    await targetSession.evaluateAsync(`fetch('${url}').then(r => r.text())`);
    describe(label, await finished);
  }

  await dp.Page.enable();
  await dp.Network.enable();
  await dp.Network.setCacheDisabled({cacheDisabled: true});

  // 1. Cross-process navigation. The target moves to a new renderer process.
  await session.navigate(siteA + 'hello-world.html');
  await fetchAndDescribe(session, dp, siteA + 'hello-world.html?before-switch',
                         'subresource before cross-process navigation');

  await session.navigate(siteB + 'hello-world.html');
  await fetchAndDescribe(session, dp, siteB + 'hello-world.html?after-switch',
                         'subresource after cross-process navigation');

  // 2. Out-of-process iframe. Its renderer process is not the process of the
  // main frame.
  await session.navigate(siteA + 'hello-world.html');
  await dp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: true, flatten: true});
  const oopifAttached = dp.Target.onceAttachedToTarget(
      e => e.params.targetInfo.type === 'iframe');
  const iframeLoaded = session.evaluateAsync(`new Promise(resolve => {
    const f = document.createElement('iframe');
    f.onload = () => resolve();
    f.src = '${siteB}hello-world.html?oopif-doc';
    document.body.appendChild(f);
  })`);
  const oopifSession =
      session.createChild((await oopifAttached).params.sessionId);
  const oopifDp = oopifSession.protocol;
  await oopifDp.Network.enable();
  await oopifDp.Network.setCacheDisabled({cacheDisabled: true});
  await oopifDp.Runtime.runIfWaitingForDebugger();
  await iframeLoaded;
  await fetchAndDescribe(oopifSession, oopifDp,
                         siteB + 'hello-world.html?oopif-sub',
                         'OOPIF subresource');
  await dp.Target.setAutoAttach(
      {autoAttach: false, waitForDebuggerOnStart: false, flatten: true});

  // 3. Two sessions on the same target. The second session disables Network
  // and detaches. The first session must continue to get the fields.
  let session2 = await page.createSession();
  await session2.protocol.Network.enable();
  await session2.protocol.Network.disable();
  await session2.disconnect();
  await fetchAndDescribe(
      session, dp, siteA + 'hello-world.html?after-second-session-disable',
      'subresource after second session disabled Network and detached');

  // 4. The second session detaches and does not disable Network first.
  session2 = await page.createSession();
  await session2.protocol.Network.enable();
  await session2.disconnect();
  await fetchAndDescribe(
      session, dp, siteA + 'hello-world.html?after-second-session-detach',
      'subresource after second session detached without Network.disable');

  // 5. The first session disables Network while the second session has
  // Network enabled. The second session must continue to get the fields.
  session2 = await page.createSession();
  await session2.protocol.Network.enable();
  await session2.protocol.Network.setCacheDisabled({cacheDisabled: true});
  await dp.Network.disable();
  await fetchAndDescribe(
      session2, session2.protocol,
      siteA + 'hello-world.html?after-first-session-disable',
      'subresource on second session after first session disabled Network');
  await session2.disconnect();

  // 6. No session has Network enabled now. The first session enables Network
  // again.
  await dp.Network.enable();
  await dp.Network.setCacheDisabled({cacheDisabled: true});
  await fetchAndDescribe(session, dp, siteA + 'hello-world.html?after-reenable',
                         'subresource after Network.disable and re-enable');

  // 7. Two targets in one renderer process: the page and a dedicated worker.
  // The page session disables Network while the worker session has Network
  // enabled. The worker session must continue to get the fields.
  await dp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: true, flatten: true});
  const workerAttached = dp.Target.onceAttachedToTarget(
      e => e.params.targetInfo.type === 'worker');
  session.evaluate(`window.worker = new Worker('${
      siteA}fetch-parallel-worker.js'); undefined;`);
  const workerSessionId = (await workerAttached).params.sessionId;
  const workerDp = session.createChild(workerSessionId).protocol;
  await workerDp.Network.enable();
  await workerDp.Network.setCacheDisabled({cacheDisabled: true});
  await workerDp.Runtime.runIfWaitingForDebugger();
  await dp.Network.disable();
  const workerFetchUrl = siteA + 'hello-world.html?worker-after-page-disable';
  const workerFetch = finishedResponse(workerDp, workerFetchUrl);
  // The worker fetches each URL of the array and then posts a message.
  await session.evaluateAsync(`new Promise(resolve => {
    worker.onmessage = () => resolve();
    worker.postMessage(['${workerFetchUrl}']);
  })`);
  describe('worker subresource after page session disabled Network',
           await workerFetch);

  // 8. The worker session detaches. Then the page session enables Network
  // again.
  await dp.Target.detachFromTarget({sessionId: workerSessionId});
  await dp.Target.setAutoAttach(
      {autoAttach: false, waitForDebuggerOnStart: false, flatten: true});
  await dp.Network.enable();
  await dp.Network.setCacheDisabled({cacheDisabled: true});
  await fetchAndDescribe(
      session, dp, siteA + 'hello-world.html?after-worker-detach',
      'subresource after worker session detached and page enabled Network');

  testRunner.completeTest();
})
