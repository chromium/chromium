(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests which session receives each Network event of a fetch() from a ` +
      `dedicated worker: the worker session receives the lifecycle events, ` +
      `and the session of the page that made the worker receives the ` +
      `ExtraInfo events.`);

  await dp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: true, flatten: true});

  const fetchUrl = testRunner.url('resources/hello-world.html?worker-fetch');
  const events = [];
  let waiting = null;
  function instrument(protocol, prefix) {
    for (const name
             of ['onRequestWillBeSent', 'onRequestWillBeSentExtraInfo',
                 'onResponseReceived', 'onResponseReceivedExtraInfo',
                 'onDataReceived', 'onLoadingFinished', 'onLoadingFailed']) {
      protocol.Network[name](event => {
        events.push({prefix, event});
        if (waiting) {
          waiting();
        }
      });
    }
  }

  const workerAttached = dp.Target.onceAttachedToTarget();
  instrument(dp, 'page');
  await dp.Network.enable();
  await session.navigate(testRunner.url('resources/hello-world.html'));

  session.evaluate(`
      window.worker = new Worker('${
      testRunner.url('resources/fetch-on-message-worker.js')}');
      undefined;`);
  const wsession = session.createChild((await workerAttached).params.sessionId);
  const wdp = wsession.protocol;
  instrument(wdp, 'worker');
  await wdp.Network.enable();
  await wdp.Runtime.runIfWaitingForDebugger();

  // The events of the worker fetch, on both sessions.
  function fetchEvents() {
    const sent =
        events.find(e => e.event.method === 'Network.requestWillBeSent' &&
                        e.event.params.request.url === fetchUrl);
    if (!sent) {
      return [];
    }
    return events.filter(e => e.event.params.requestId ===
                             sent.event.params.requestId);
  }
  function hasAll() {
    const methods = fetchEvents().map(e => e.event.method);
    return [
      'Network.requestWillBeSentExtraInfo', 'Network.responseReceivedExtraInfo',
      'Network.loadingFinished'
    ].every(method => methods.includes(method));
  }

  session.evaluate(`worker.postMessage('${fetchUrl}')`);
  while (!hasAll()) {
    await new Promise(resolve => waiting = resolve);
  }
  waiting = null;

  const seen = new Set();
  for (const {prefix, event} of fetchEvents()) {
    seen.add(`${prefix}: ${event.method}`);
  }
  testRunner.log([...seen].sort());
  testRunner.completeTest();
})
