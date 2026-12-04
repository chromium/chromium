(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that a User-Agent set by Network.setExtraHTTPHeaders is sent with CORS preflight requests.');

  await dp.Network.enable();
  await dp.Network.setExtraHTTPHeaders(
      {headers: {'User-Agent': 'Nutri-Matic Drinks Dispenser'}});

  // The custom header makes the cross-origin request need a preflight.
  const url =
      'http://localhost:8000/inspector-protocol/network/resources/cors-return-post.php';
  session.evaluate(`
      fetch("${
      url}", {method: 'POST', headers: {'X-DevTools-Test': 'foo'}, body: 'test'})
  `);
  const {headers} = (await dp.Network.onceRequestWillBeSentExtraInfo()).params;
  for (const h of ['Access-Control-Request-Headers', 'User-Agent'])
    testRunner.log(`${h}: ${headers[h]}`);

  testRunner.completeTest();
})
