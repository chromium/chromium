(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests the connection and security fields of worker main scripts: a ` +
      `dedicated worker started without Network.enable on the page, and an ` +
      `installing service worker.`);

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
  await dp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: true, flatten: true});

  // 1. Dedicated worker started while the page does not have Network enabled.
  // The browser process does not ask for SSLInfo when it loads the main script
  // of a dedicated worker. Thus the response has no security details and its
  // securityState is unknown.
  const workerAttached = dp.Target.onceAttachedToTarget(
      event => event.params.targetInfo.type === 'worker');
  session.evaluate(
      `window.worker = new Worker('${base}dedicated-worker.js'); undefined;`);
  const wdp =
      session.createChild((await workerAttached).params.sessionId).protocol;
  const workerResponse = wdp.Network.onceResponseReceived(
      event => event.params.response.url.endsWith('dedicated-worker.js'));
  await wdp.Network.enable();
  await wdp.Runtime.runIfWaitingForDebugger();
  describe('dedicated worker main script (page Network disabled)',
           (await workerResponse).params.response);

  // 2. Installing service worker main script.
  let resolveSwResponse;
  const swResponse = new Promise(r => resolveSwResponse = r);
  dp.Target.onAttachedToTarget(async event => {
    if (event.params.targetInfo.type !== 'service_worker') {
      return;
    }
    const swdp = session.createChild(event.params.sessionId).protocol;
    swdp.Network.onResponseReceived(e => {
      if (e.params.response.url.endsWith('sw-fallback.js')) {
        resolveSwResponse(e.params.response);
      }
    });
    await Promise.all([
      swdp.Network.enable(),
      swdp.Runtime.runIfWaitingForDebugger(),
    ]);
  });
  await session.evaluateAsync(`(async () => {
    const reg = await navigator.serviceWorker.register('sw-fallback.js');
    await navigator.serviceWorker.ready;
    return reg;
  })()`);
  describe('installing service worker main script', await swResponse);
  await session.evaluateAsync(`navigator.serviceWorker.getRegistration().then(
      reg => reg && reg.unregister())`);

  testRunner.completeTest();
})
