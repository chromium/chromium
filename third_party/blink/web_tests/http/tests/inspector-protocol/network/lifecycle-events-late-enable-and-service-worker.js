(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests the connection and security fields of a memory cache hit of a ` +
      `response that loaded before Network.enable, of a service worker ` +
      `respondWith() response, and of a service worker network fallback.`);

  const base = 'https://127.0.0.1:8443/inspector-protocol/network/resources/';

  function describe(label, params) {
    const response = params.response;
    const hasSecurityDetails = !!response.securityDetails;
    testRunner.log(`--- ${label}`);
    testRunner.log(`status: ${response.status}, fromServiceWorker: ${
        response.fromServiceWorker}, serviceWorkerResponseSource: ${
        response.serviceWorkerResponseSource}`);
    testRunner.log(`securityState: ${response.securityState}`);
    testRunner.log(`has securityDetails: ${hasSecurityDetails}`);
    testRunner.log(`remoteIPAddress: ${response.remoteIPAddress}`);
    testRunner.log(`remotePort: ${response.remotePort}`);
    testRunner.log(`protocol: ${response.protocol}`);
  }

  // Returns the responseReceived params of the first request whose response
  // URL has `urlPart`, when the loadingFinished event of that request arrives.
  function finishedResponse(urlPart) {
    return new Promise(resolve => {
      let response;
      const onResponse = event => {
        if (!response && event.params.response.url.includes(urlPart)) {
          response = event.params;
        }
      };
      const onFinished = event => {
        if (response && event.params.requestId === response.requestId) {
          dp.Network.offResponseReceived(onResponse);
          dp.Network.offLoadingFinished(onFinished);
          resolve(response);
        }
      };
      dp.Network.onResponseReceived(onResponse);
      dp.Network.onLoadingFinished(onFinished);
    });
  }

  // The script of this page loads before Network.enable.
  await dp.Page.enable();
  await session.navigate(base + 'one-script.html');
  await dp.Network.enable();

  // The reload takes the script from the memory cache.
  let finished = finishedResponse('one-script.php');
  const servedFromCache = dp.Network.onceRequestServedFromCache();
  const loaded = dp.Page.onceLoadEventFired();
  dp.Page.reload();
  const servedFromCacheId = (await servedFromCache).params.requestId;
  const cached = await finished;
  describe('memory cache hit of a response that loaded before Network.enable',
           cached);
  testRunner.log(`requestServedFromCache has the id of the response: ${
      servedFromCacheId === cached.requestId}`);
  await loaded;

  await session.evaluateAsync(`(async () => {
      await navigator.serviceWorker.register('sw-fallback.js');
      await navigator.serviceWorker.ready;
      if (!navigator.serviceWorker.controller) {
        await new Promise(resolve => navigator.serviceWorker.addEventListener(
            'controllerchange', resolve, {once: true}));
      }
    })()`);

  finished = finishedResponse('sw-respond=1');
  session.evaluate(
      `fetch('${base}hello-world.html?sw-respond=1').then(r => r.text())`);
  describe('service worker respondWith()', await finished);

  finished = finishedResponse('sw-fallback=1');
  session.evaluate(
      `fetch('${base}hello-world.html?sw-fallback=1').then(r => r.text())`);
  describe('service worker network fallback', await finished);

  await session.evaluateAsync(`navigator.serviceWorker.getRegistration().then(
      registration => registration.unregister())`);
  testRunner.completeTest();
})
