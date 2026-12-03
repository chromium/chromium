(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests connection and security fields for a shared worker main script ` +
      `and subresource, a service worker subresource, and a redirected ` +
      `dedicated worker main script.`);

  const base = 'https://127.0.0.1:8443/inspector-protocol/network/resources/';

  function describe(label, response) {
    testRunner.log(`--- ${label}`);
    testRunner.log(`status: ${response.status}`);
    testRunner.log(`securityState: ${response.securityState}`);
    testRunner.log(`has securityDetails: ${!!response.securityDetails}`);
    testRunner.log(`remoteIPAddress: ${response.remoteIPAddress}`);
    testRunner.log(`remotePort: ${response.remotePort}`);
    testRunner.log(`protocol: ${response.protocol}`);
  }

  await dp.Page.enable();
  await session.navigate(base + 'hello-world.html');

  // 1. Shared worker main script (page Network disabled) and subresource.
  const bp = testRunner.browserP();
  await bp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: true, flatten: true});

  const sharedAttached = bp.Target.onceAttachedToTarget(
      e => e.params.targetInfo.type === 'shared_worker');
  session.evaluate(`
    window.sharedWorker = new SharedWorker('${base}shared-worker-fetch.js');
    window.sharedWorker.port.start();
    undefined;
  `);
  const sharedDp =
      session.createChild((await sharedAttached).params.sessionId).protocol;
  const sharedMainResponse = sharedDp.Network.onceResponseReceived(
      e => e.params.response.url.endsWith('shared-worker-fetch.js'));
  await Promise.all([
    sharedDp.Network.enable(),
    sharedDp.Runtime.runIfWaitingForDebugger(),
  ]);
  describe('shared worker main script (page Network disabled)',
           (await sharedMainResponse).params.response);

  const sharedSubUrl = base + 'hello-world.html?shared-worker-sub';
  let sharedSubId;
  const sharedSubResponse = sharedDp.Network.onceResponseReceived(e => {
    if (e.params.response.url !== sharedSubUrl) {
      return false;
    }
    sharedSubId = e.params.requestId;
    return true;
  });
  const sharedSubFinished = sharedDp.Network.onceLoadingFinished(
      e => e.params.requestId === sharedSubId);
  await session.evaluateAsync(`new Promise(resolve => {
    window.sharedWorker.port.onmessage = e => resolve(e.data);
    window.sharedWorker.port.postMessage('${sharedSubUrl}');
  })`);
  describe('shared worker subresource',
           (await sharedSubResponse).params.response);
  await sharedSubFinished;
  await session.evaluate('window.sharedWorker.port.close()');

  // 2. Service worker subresource HTTPS fetch.
  const swSubUrl = base + 'hello-world.html?service-worker-sub';
  let resolveSwSubResponse;
  let resolveSwSubFinished;
  const swSubResponse = new Promise(r => resolveSwSubResponse = r);
  const swSubFinished = new Promise(r => resolveSwSubFinished = r);
  const onSwAttach = async e => {
    if (e.params.targetInfo.type !== 'service_worker') {
      return;
    }
    const swdp = session.createChild(e.params.sessionId).protocol;
    let subRequestId;
    swdp.Network.onResponseReceived(ev => {
      if (ev.params.response.url === swSubUrl) {
        subRequestId = ev.params.requestId;
        resolveSwSubResponse(ev.params.response);
      }
    });
    swdp.Network.onLoadingFinished(ev => {
      if (ev.params.requestId === subRequestId) {
        resolveSwSubFinished();
      }
    });
    await Promise.all([
      swdp.Network.enable(),
      swdp.Runtime.runIfWaitingForDebugger(),
    ]);
  };
  bp.Target.onAttachedToTarget(onSwAttach);
  await session.evaluateAsync(`(async () => {
    await navigator.serviceWorker.register('service-worker-fetch.js');
    const reg = await navigator.serviceWorker.ready;
    await new Promise(resolve => {
      navigator.serviceWorker.addEventListener(
          'message', e => resolve(e.data), {once: true});
      reg.active.postMessage('${swSubUrl}');
    });
  })()`);
  describe('service worker subresource', await swSubResponse);
  await swSubFinished;
  await session.evaluateAsync(`navigator.serviceWorker.getRegistration().then(
      reg => reg && reg.unregister())`);
  bp.Target.offAttachedToTarget(onSwAttach);
  await bp.Target.setAutoAttach(
      {autoAttach: false, waitForDebuggerOnStart: false, flatten: true});

  // 3. Redirected dedicated worker main script (page Network disabled). The
  // script URL redirects three times: 307, 302, 301.
  await dp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: true, flatten: true});
  const redirectWorkerAttached = dp.Target.onceAttachedToTarget(
      e => e.params.targetInfo.type === 'worker');
  session.evaluate(
      `window.redirectWorker = new Worker('${base}redirect1.pl'); undefined;`);
  const redirectDp =
      session.createChild((await redirectWorkerAttached).params.sessionId)
          .protocol;
  const redirectRequests = [];
  redirectDp.Network.onRequestWillBeSent(e => redirectRequests.push(e.params));
  const redirectMainResponse = redirectDp.Network.onceResponseReceived(
      e => e.params.response.url.endsWith('final.js'));
  await Promise.all([
    redirectDp.Network.enable(),
    redirectDp.Runtime.runIfWaitingForDebugger(),
  ]);
  const redirectMain = (await redirectMainResponse).params;
  describe('redirected dedicated worker main script (page Network disabled)',
           redirectMain.response);
  // All requestWillBeSent events that the worker target gets, with any
  // request ID. The worker makes no other request.
  testRunner.log(`requestWillBeSent events on the worker target: ${
      redirectRequests.length}`);
  for (const hop of redirectRequests) {
    const name = hop.request.url.split('/').pop();
    const sameId = hop.requestId === redirectMain.requestId;
    testRunner.log(
        `requestWillBeSent ${name}: has the id of the response: ${sameId}`);
    if (!hop.redirectResponse) {
      testRunner.log(`requestWillBeSent ${name}: no redirectResponse`);
      continue;
    }
    describe(`requestWillBeSent ${name}: redirectResponse`,
             hop.redirectResponse);
  }
  await session.evaluate('window.redirectWorker.terminate()');

  testRunner.completeTest();
})
