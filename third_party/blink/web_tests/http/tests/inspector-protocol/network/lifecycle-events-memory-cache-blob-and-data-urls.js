(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests the order and the number of the Network lifecycle events of a ` +
      `request that the network service does not serve: a memory cache hit, ` +
      `a blob: URL and a data: URL.`);

  await dp.Page.enable();
  await dp.Network.enable();

  const requests = new Map();
  function record(event) {
    const id = event.params.requestId;
    if (!requests.has(id)) {
      requests.set(id, []);
    }
    requests.get(id).push(event);
  }
  for (const name of ['onRequestWillBeSent', 'onRequestServedFromCache',
                      'onResponseReceived', 'onDataReceived',
                      'onLoadingFinished', 'onLoadingFailed']) {
    dp.Network[name](record);
  }

  function waitForFinished(predicate) {
    return new Promise(resolve => {
      const listener = event => {
        const events = requests.get(event.params.requestId);
        const sent =
            events?.find(e => e.method === 'Network.requestWillBeSent');
        if (!sent || !predicate(sent.params)) {
          return;
        }
        dp.Network.offLoadingFinished(listener);
        resolve(events);
      };
      dp.Network.onLoadingFinished(listener);
    });
  }

  function describe(label, events) {
    const kinds = events.map(e => e.method.replace('Network.', ''));
    const collapsed = [];
    for (const kind of kinds) {
      if (kind === 'dataReceived' && collapsed.at(-1) === 'dataReceived') {
        continue;
      }
      collapsed.push(kind);
    }
    const sent =
        events.find(e => e.method === 'Network.requestWillBeSent').params;
    const response =
        events.find(e => e.method === 'Network.responseReceived')?.params;
    testRunner.log(`--- ${label}`);
    testRunner.log(`events: ${collapsed.join(' > ')}`);
    testRunner.log(
        `type: ${sent.type}, url scheme: ${sent.request.url.split(':')[0]}`);
    testRunner.log(`requestWillBeSent count: ${
        kinds.filter(k => k === 'requestWillBeSent').length}`);
    if (response) {
      testRunner.log(`response: ${response.response.status} ${
          response.response.mimeType}`);
    }
  }

  // Memory cache: after a reload, the script of one-script.html is served
  // from the renderer memory cache without a network request.
  let done = waitForFinished(p => p.request.url.endsWith('one-script.php'));
  await session.navigate(testRunner.url('resources/one-script.html'));
  describe('first script (network)', await done);
  done = waitForFinished(p => p.request.url.endsWith('one-script.php'));
  await dp.Page.reload();
  describe('second script (memory cache)', await done);

  // blob: URL.
  done = waitForFinished(p => p.request.url.startsWith('blob:'));
  await session.evaluate(
      `fetch(URL.createObjectURL(new Blob(['blob body'], {type: 'text/plain'}))).then(r => r.text())`);
  describe('blob: fetch', await done);

  // data: URL.
  done = waitForFinished(p => p.request.url.startsWith('data:'));
  await session.evaluate(
      `fetch('data:text/plain,data%20body').then(r => r.text())`);
  describe('data: fetch', await done);

  testRunner.completeTest();
})
