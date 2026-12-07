(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests the events of a dedicated worker main script that redirects, ` +
      `on the page target and on the worker target, when the page has ` +
      `Network enabled.`);

  const base = 'https://127.0.0.1:8443/inspector-protocol/network/resources/';

  function name(url) {
    return url.split('/').pop();
  }

  function describe(label, response) {
    testRunner.log(`--- ${label}`);
    testRunner.log(`status: ${response.status}, url: ${name(response.url)}`);
    testRunner.log(`securityState: ${response.securityState}`);
    testRunner.log(`has securityDetails: ${!!response.securityDetails}`);
    testRunner.log(`remoteIPAddress: ${response.remoteIPAddress}`);
    testRunner.log(`remotePort: ${response.remotePort}`);
    testRunner.log(`protocol: ${response.protocol}`);
  }

  function logRequests(target, requests, mainScriptId) {
    testRunner.log(
        `requestWillBeSent events on the ${target} target: ${requests.length}`);
    for (const request of requests) {
      const sameId = request.requestId === mainScriptId;
      testRunner.log(`requestWillBeSent ${name(request.request.url)} on the ${
          target} target: has the id of the response: ${sameId}`);
      if (request.redirectResponse) {
        describe(`redirectResponse of ${name(request.request.url)} on the ${
                     target} target`,
                 request.redirectResponse);
      }
    }
  }

  await dp.Page.enable();
  await dp.Network.enable();
  await dp.Network.setCacheDisabled({cacheDisabled: true});
  await session.navigate(base + 'hello-world.html');
  await dp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: true, flatten: true});

  // The script URL redirects three times: 307, 302, 301.
  const pageRequests = [];
  dp.Network.onRequestWillBeSent(e => pageRequests.push(e.params));
  const workerAttached = dp.Target.onceAttachedToTarget(
      e => e.params.targetInfo.type === 'worker');
  session.evaluate(
      `window.worker = new Worker('${base}redirect1.pl'); undefined;`);
  const workerDp =
      session.createChild((await workerAttached).params.sessionId).protocol;
  const workerRequests = [];
  workerDp.Network.onRequestWillBeSent(e => workerRequests.push(e.params));
  let mainScriptId;
  const mainScriptResponse = workerDp.Network.onceResponseReceived(e => {
    if (!e.params.response.url.endsWith('final.js')) {
      return false;
    }
    mainScriptId = e.params.requestId;
    return true;
  });
  const mainScriptFinished = workerDp.Network.onceLoadingFinished(
      e => e.params.requestId === mainScriptId);
  await Promise.all([
    workerDp.Network.enable(),
    workerDp.Runtime.runIfWaitingForDebugger(),
  ]);
  describe('final response on the worker target',
           (await mainScriptResponse).params.response);
  await mainScriptFinished;

  logRequests('page', pageRequests, mainScriptId);
  logRequests('worker', workerRequests, mainScriptId);

  await session.evaluate('window.worker.terminate()');
  testRunner.completeTest();
})
