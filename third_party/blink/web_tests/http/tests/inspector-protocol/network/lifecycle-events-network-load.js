(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests the connection and security fields of the responses of a ` +
      `network load: each response of an HTTPS redirect chain, an HTTPS ` +
      `script, and a memory cache hit of that script.`);

  await dp.Page.enable();
  await dp.Network.enable();
  // Other tests can leave these resources in the HTTP cache.
  await dp.Network.setCacheDisabled({cacheDisabled: true});

  const base = 'https://127.0.0.1:8443/inspector-protocol/network/resources/';

  function name(url) {
    return url.split('/').pop();
  }

  // `withConnectionId` is false for a response that the HTTP cache can
  // serve. Such a response has no connection.
  function describe(response, withConnectionId = true) {
    const details = response.securityDetails;
    const subjectName = details?.subjectName;
    const hasTlsProtocol = !!details?.protocol;
    const hasConnectionId = response.connectionId > 0;
    testRunner.log(`  ${response.status} ${name(response.url)}`);
    testRunner.log(`    securityState: ${response.securityState}`);
    testRunner.log(`    securityDetails: subjectName=${
        subjectName}, has TLS protocol=${hasTlsProtocol}`);
    testRunner.log(`    remoteIPAddress: ${response.remoteIPAddress}`);
    testRunner.log(`    remotePort: ${response.remotePort}`);
    testRunner.log(`    protocol: ${response.protocol}`);
    if (withConnectionId) {
      testRunner.log(`    has connectionId: ${hasConnectionId}`);
    }
  }

  // The connection and security fields of a response.
  function connectionAndSecurityFields(response) {
    return JSON.stringify([
      response.securityState, response.securityDetails,
      response.remoteIPAddress, response.remotePort, response.protocol,
      response.connectionId
    ]);
  }

  await session.navigate(base + 'hello-world.html');

  testRunner.log('HTTPS redirect chain:');
  const hops = [];
  let chainId;
  dp.Network.onRequestWillBeSent(event => {
    const url = event.params.request.url;
    if (url.endsWith('redirect1.pl')) {
      chainId = event.params.requestId;
    }
    if (event.params.requestId === chainId) {
      hops.push(event.params);
    }
  });
  const chainResponse = dp.Network.onceResponseReceived(
      event => event.params.requestId === chainId);
  session.evaluate(`fetch('${base}redirect1.pl').then(r => r.text())`);
  const finalResponse = (await chainResponse).params.response;
  testRunner.log(`requestWillBeSent count: ${hops.length}`);
  for (const hop of hops) {
    if (hop.redirectResponse) {
      testRunner.log(` redirectResponse of ${name(hop.request.url)}:`);
      describe(hop.redirectResponse);
    }
  }
  testRunner.log(' final response:');
  describe(finalResponse);

  testRunner.log('HTTPS script, then the same script from the memory cache:');
  await dp.Network.setCacheDisabled({cacheDisabled: false});
  function scriptResponse() {
    return dp.Network.onceResponseReceived(
        event => event.params.response.url.endsWith('one-script.php'));
  }
  let response = scriptResponse();
  await session.navigate(base + 'one-script.html');
  const networkResponse = (await response).params;
  testRunner.log(' network:');
  describe(networkResponse.response, /* withConnectionId= */ false);

  const servedFromCache = dp.Network.onceRequestServedFromCache();
  response = scriptResponse();
  await dp.Page.reload();
  const cachedResponse = (await response).params;
  const cachedId = (await servedFromCache).params.requestId;
  testRunner.log(' memory cache:');
  describe(cachedResponse.response, /* withConnectionId= */ false);
  testRunner.log(`requestServedFromCache has the id of the cached request: ${
      cachedId === cachedResponse.requestId}`);
  testRunner.log(`the two requests have different ids: ${
      cachedResponse.requestId !== networkResponse.requestId}`);
  testRunner.log(`the memory cache response has the fields of the network ` +
                 `response: ${
                     connectionAndSecurityFields(cachedResponse.response) ===
                     connectionAndSecurityFields(networkResponse.response)}`);

  testRunner.completeTest();
})
