(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests the URL and the connection and security fields of a response ` +
      `whose request URL a Fetch client changed with Fetch.continueRequest.`);

  const base = 'https://127.0.0.1:8443/inspector-protocol/network/resources/';
  // The changed URL has a different scheme and port. Thus remotePort and
  // securityState show which load the fields are from. The resource allows
  // cross-origin requests.
  const changedUrl =
      'http://127.0.0.1:8000/inspector-protocol/network/resources/' +
      'cors-return-post.php?override-modified';

  await dp.Page.enable();
  await dp.Network.enable();
  // Other tests can leave these resources in the HTTP cache.
  await dp.Network.setCacheDisabled({cacheDisabled: true});
  await session.navigate(base + 'hello-world.html');

  await dp.Fetch.enable({
    patterns: [{urlPattern: '*override-original*', requestStage: 'Request'}]
  });
  const body = session.evaluateAsync(
      `fetch('${base}hello-world.html?override-original').then(r => r.text())`);

  const paused = (await dp.Fetch.onceRequestPaused()).params;
  // The request does not continue before Fetch.continueRequest. Thus these
  // listeners cannot miss the events of the request.
  const response = dp.Network.onceResponseReceived(
      event => event.params.requestId === paused.networkId);
  const finished = dp.Network.onceLoadingFinished(
      event => event.params.requestId === paused.networkId);
  await dp.Fetch.continueRequest({
    requestId: paused.requestId,
    url: changedUrl,
  });

  const r = (await response).params.response;
  await finished;
  await dp.Fetch.disable();

  testRunner.log(`url: ${r.url}`);
  testRunner.log(`status: ${r.status}`);
  testRunner.log(`securityState: ${r.securityState}`);
  testRunner.log(`has securityDetails: ${!!r.securityDetails}`);
  testRunner.log(`remoteIPAddress: ${r.remoteIPAddress}`);
  testRunner.log(`remotePort: ${r.remotePort}`);
  testRunner.log(`protocol: ${r.protocol}`);
  testRunner.log(`body of the page fetch: ${await body}`);

  testRunner.completeTest();
})
