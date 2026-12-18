(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests the User-Agent of requests paused by Fetch across a redirect`);

  await dp.Network.enable();
  await dp.Emulation.setUserAgentOverride({userAgent: 'ContextAgent/1.0'});
  await dp.Fetch.enable();

  const base = 'http://127.0.0.1:8000/inspector-protocol';
  const echoUrl =
      `${base}/network/resources/echo-headers.php?headers=HTTP_USER_AGENT`;
  const redirectUrl = `${base}/fetch/resources/redirect.pl?${echoUrl}`;

  // Fetches `redirectUrl`, continues the request with `beforeRedirect` and the
  // redirected request with `afterRedirect`, each a header list or null, and
  // logs the User-Agent that each paused request shows and the server gets.
  async function test(name, beforeRedirect, afterRedirect) {
    testRunner.log(name);
    const bodyPromise = session.evaluateAsync(`
        fetch('${redirectUrl}', {cache: 'no-store'}).then(r => r.text())`);
    for (const headers of [beforeRedirect, afterRedirect]) {
      const {params} = await dp.Fetch.onceRequestPaused();
      const shown = params.request.headers['User-Agent'];
      testRunner.log(`  Paused User-Agent: ${shown}`);
      const request = {requestId: params.requestId};
      dp.Fetch.continueRequest(headers ? {...request, headers} : request);
    }
    const body = (await bodyPromise).trim();
    // Without a User-Agent the network service sends its default, which is
    // not stable across builds.
    testRunner.log(`  Sent ${
        body.includes('ContextAgent') || body.includes('DevToolsAgent') ?
            body :
            'HTTP_USER_AGENT: <default>'}`);
  }

  const userAgent = [{name: 'User-Agent', value: 'DevToolsAgent/1.0'}];
  const noUserAgent = [{name: 'X-DevTools-Test', value: 'foo'}];

  await test('Not changed:', null, null);
  await test('Set before the redirect:', userAgent, null);
  await test('Set after the redirect:', null, userAgent);
  await test('Headers without a User-Agent after the redirect:', null,
             noUserAgent);
  await test('Headers without a User-Agent before the redirect:', noUserAgent,
             null);

  testRunner.completeTest();
})
