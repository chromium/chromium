(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests the connection and security fields of a response of a service ` +
      `worker static routing rule with race-network-and-fetch-handler: when ` +
      `the fetch handler wins before the network responds, when the network ` +
      `wins, and when the network returns 404 and the fetch handler returns ` +
      `a synthetic response.`);

  const base = 'https://127.0.0.1:8443/inspector-protocol/network/resources/';

  function describe(label, response) {
    const routerInfo = response.serviceWorkerRouterInfo;
    testRunner.log(`--- ${label}`);
    testRunner.log(`status: ${response.status}, fromServiceWorker: ${
        response.fromServiceWorker}, serviceWorkerResponseSource: ${
        response.serviceWorkerResponseSource}`);
    testRunner.log(`router matchedSourceType: ${
        routerInfo?.matchedSourceType}, actualSourceType: ${
        routerInfo?.actualSourceType}`);
    testRunner.log(`securityState: ${response.securityState}`);
    testRunner.log(`has securityDetails: ${!!response.securityDetails}`);
    testRunner.log(`remoteIPAddress: ${response.remoteIPAddress}`);
    testRunner.log(`remotePort: ${response.remotePort}`);
    testRunner.log(`protocol: ${response.protocol}`);
  }

  // Returns the response and optional loadingFailed errorText of the first
  // request for `url` when loadingFinished or loadingFailed arrives.
  function finishedResponse(url) {
    return new Promise(resolve => {
      let requestId;
      let response;
      const cleanup = () => {
        dp.Network.offRequestWillBeSent(onRequest);
        dp.Network.offResponseReceived(onResponse);
        dp.Network.offLoadingFinished(onFinished);
        dp.Network.offLoadingFailed(onFailed);
      };
      const onRequest = event => {
        if (!requestId && event.params.request.url === url) {
          requestId = event.params.requestId;
        }
      };
      const onResponse = event => {
        if (!requestId && event.params.response.url === url) {
          requestId = event.params.requestId;
        }
        if (event.params.requestId === requestId) {
          response = event.params.response;
        }
      };
      const onFinished = event => {
        if (requestId && event.params.requestId === requestId) {
          cleanup();
          resolve({response});
        }
      };
      const onFailed = event => {
        if (requestId && event.params.requestId === requestId) {
          cleanup();
          resolve({response, errorText: event.params.errorText});
        }
      };
      dp.Network.onRequestWillBeSent(onRequest);
      dp.Network.onResponseReceived(onResponse);
      dp.Network.onLoadingFinished(onFinished);
      dp.Network.onLoadingFailed(onFailed);
    });
  }

  async function fetchAndDescribe(label, url) {
    const finished = finishedResponse(url);
    const body = await session.evaluateAsync(`fetch('${
        url}').then(r => r.text(), e => 'fetch error: ' + e.message)`);
    const {response, errorText} = await finished;
    if (response) {
      describe(label, response);
    } else {
      testRunner.log(`--- ${label}`);
    }
    if (errorText !== undefined) {
      testRunner.log(`loadingFailed: ${errorText}`);
    }
    if (body.startsWith('fetch error:')) {
      testRunner.log(body);
    }
    // The body shows which response won the race.
    testRunner.log(`body is from the fetch handler: ${
        body.startsWith('from fetch handler')}`);
    if (body.startsWith('from fetch handler after network ')) {
      testRunner.log(`body: ${body}`);
    }
  }

  await dp.Page.enable();
  await dp.Network.enable();
  await dp.Network.setCacheDisabled({cacheDisabled: true});
  await session.navigate(base + 'hello-world.html');

  await session.evaluateAsync(`(async () => {
      await navigator.serviceWorker.register(
          'sw-race-network-and-fetch-handler.js');
      await navigator.serviceWorker.ready;
      if (!navigator.serviceWorker.controller) {
        await new Promise(resolve => navigator.serviceWorker.addEventListener(
            'controllerchange', resolve, {once: true}));
      }
    })()`);

  await fetchAndDescribe(
      'race that the fetch handler wins before the network responds',
      'https://127.0.0.1:8443/devtools/network/resources/resource.php?wait=3000');
  await fetchAndDescribe('race that the network wins',
                         base + 'hello-world.html?race-network-wins');
  await fetchAndDescribe(
      'race where the network returns 404 and the fetch handler responds',
      base + 'image-404.php?race-network-404');

  await session.evaluateAsync(`navigator.serviceWorker.getRegistration().then(
      registration => registration.unregister())`);
  testRunner.completeTest();
})
