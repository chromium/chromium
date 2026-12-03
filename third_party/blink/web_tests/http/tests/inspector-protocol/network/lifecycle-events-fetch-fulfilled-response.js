(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests the connection and security fields of a response that a Fetch ` +
      `client fulfills, without a network load and after a network load.`);

  const base = 'https://127.0.0.1:8443/inspector-protocol/network/resources/';

  function describe(label, response) {
    const hasSecurityDetails = !!response.securityDetails;
    testRunner.log(`--- ${label}`);
    testRunner.log(
        `status: ${response.status}, mimeType: ${response.mimeType}`);
    testRunner.log(`securityState: ${response.securityState}`);
    testRunner.log(`has securityDetails: ${hasSecurityDetails}`);
    testRunner.log(`remoteIPAddress: ${response.remoteIPAddress}`);
    testRunner.log(`remotePort: ${response.remotePort}`);
    testRunner.log(`protocol: ${response.protocol}`);
  }

  await dp.Page.enable();
  await dp.Network.enable();
  // Other tests can leave these resources in the HTTP cache.
  await dp.Network.setCacheDisabled({cacheDisabled: true});
  await session.navigate(base + 'hello-world.html');

  async function fulfill(label, requestStage, query) {
    await dp.Fetch.enable(
        {patterns: [{urlPattern: `*${query}*`, requestStage}]});
    session.evaluate(
        `fetch('${base}hello-world.html?${query}').then(r => r.text())`);
    const paused = (await dp.Fetch.onceRequestPaused()).params;
    // The request does not continue before Fetch.fulfillRequest. Thus these
    // listeners cannot miss the events of the request.
    const response = dp.Network.onceResponseReceived(
        event => event.params.requestId === paused.networkId);
    const finished = dp.Network.onceLoadingFinished(
        event => event.params.requestId === paused.networkId);
    await dp.Fetch.fulfillRequest({
      requestId: paused.requestId,
      responseCode: 200,
      responseHeaders: [{name: 'Content-Type', value: 'text/plain'}],
      body: btoa('fulfilled')
    });
    describe(label, (await response).params.response);
    // The paused request has a response status code only at the response
    // stage.
    testRunner.log(`responseStatusCode of the paused request: ${
        paused.responseStatusCode}`);
    await finished;
    await dp.Fetch.disable();
  }

  await fulfill('fulfilled at the request stage (no network load)', 'Request',
                'fulfill-at-request');
  await fulfill('fulfilled at the response stage (after the network load)',
                'Response', 'fulfill-at-response');

  testRunner.completeTest();
})
