(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, session, dp} = await testRunner.startBlank(
      `Tests the order and the content of the Network lifecycle events of ` +
      `the requests of a page: a fetch, a POST request, an image, a ` +
      `synchronous XHR, a redirect chain, a failed CORS preflight, an ` +
      `aborted fetch, a script with a 404 response, a beacon, a web font, ` +
      `and a reload with a cached image.`);

  await dp.Page.enable();
  await dp.Network.enable({maxTotalBufferSize: 10 * 1024 * 1024});
  // Other tests can leave these resources in the HTTP cache.
  await dp.Network.setCacheDisabled({cacheDisabled: true});

  await session.navigate(testRunner.url('resources/hello-world.html'));
  const mainLoaderId =
      (await dp.Page.getResourceTree()).result.frameTree.frame.loaderId;
  const frameId = (await dp.Page.getResourceTree()).result.frameTree.frame.id;

  // Records every lifecycle event per request id, in arrival order.
  const requests = new Map();
  function record(event) {
    const id = event.params.requestId;
    if (!requests.has(id)) {
      requests.set(id, {events: [], dataLength: 0, encodedDataLength: 0});
    }
    const entry = requests.get(id);
    entry.events.push(event);
    if (event.method === 'Network.dataReceived') {
      entry.dataLength += event.params.dataLength;
      entry.encodedDataLength += event.params.encodedDataLength;
    }
  }
  for (const name of ['onRequestWillBeSent', 'onResponseReceived',
                      'onDataReceived', 'onLoadingFinished', 'onLoadingFailed',
                      'onResourceChangedPriority']) {
    dp.Network[name](record);
  }

  function waitForRequest(urlSuffix, filter) {
    return new Promise(resolve => {
      const listener = event => {
        const id = event.params.requestId;
        const entry = requests.get(id);
        const first = entry?.events[0];
        if (!first || first.method !== 'Network.requestWillBeSent') {
          return;
        }
        if (filter && !filter(first.params)) {
          return;
        }
        // Match any hop, so that redirect chains match on their final URL.
        if (!entry.events.some(e => e.method === 'Network.requestWillBeSent' &&
                                   e.params.request.url.endsWith(urlSuffix))) {
          return;
        }
        dp.Network.offLoadingFinished(listener);
        dp.Network.offLoadingFailed(listener);
        resolve(entry);
      };
      dp.Network.onLoadingFinished(listener);
      dp.Network.onLoadingFailed(listener);
    });
  }

  function describe(entry) {
    const kinds = entry.events.map(e => e.method.replace('Network.', ''));
    const failed =
        entry.events.find(e => e.method === 'Network.loadingFailed')?.params;
    // Collapse the dataReceived run: the chunking is not stable. Drop it for a
    // failed request: the bytes that arrive before the failure depend on
    // timing.
    const collapsed = [];
    for (const kind of kinds) {
      // Drop resourceChangedPriority: Blink can change the priority of an
      // image after layout, and the time of that change is not stable.
      // lifecycle-events-loading-failed-post-data-and-priority.js tests this
      // event.
      if (kind === 'resourceChangedPriority') {
        continue;
      }
      if (kind === 'dataReceived' &&
          (failed || collapsed.at(-1) === 'dataReceived')) {
        continue;
      }
      collapsed.push(kind);
    }
    const sent = entry.events[0].params;
    const response =
        entry.events.find(e => e.method === 'Network.responseReceived')?.params;
    const finished =
        entry.events.find(e => e.method === 'Network.loadingFinished')?.params;
    testRunner.log(`--- ${sent.request.url.split('/').pop()}`);
    testRunner.log(`events: ${collapsed.join(' > ')}`);
    testRunner.log(`type: ${sent.type}, initiator: ${sent.initiator.type}`);
    testRunner.log(`loaderId matches main: ${sent.loaderId === mainLoaderId}`);
    testRunner.log(`frameId matches main: ${sent.frameId === frameId}`);
    testRunner.log(`documentURL: ${sent.documentURL.split('/').pop()}`);
    const request = sent.request;
    const hasPostData = !!request.hasPostData;
    testRunner.log(`method: ${request.method}, hasPostData: ${hasPostData}`);
    testRunner.log(`x-test header: ${request.headers['X-Test']}`);
    const policy = request.referrerPolicy;
    const mixed = request.mixedContentType;
    const sameSite = request.isSameSite;
    testRunner.log(`referrerPolicy: ${policy}, mixedContentType: ${
        mixed}, isSameSite: ${sameSite}`);
    const hops =
        entry.events.filter(e => e.method === 'Network.requestWillBeSent');
    for (const hop of hops) {
      const p = hop.params;
      const name = p.request.url.split('/').pop();
      const redirect = p.redirectResponse;
      const redirectText = redirect ?
          `${redirect.status} ${redirect.url.split('/').pop()}` :
          'none';
      testRunner.log(`hop: ${name} redirectHasExtraInfo=${
          p.redirectHasExtraInfo} redirectResponse=${redirectText}`);
    }
    if (response) {
      const r = response.response;
      const name = r.url.split('/').pop();
      testRunner.log(`response: ${r.status} ${r.mimeType} type=${
          response.type} url=${name}`);
      const sameLoaderId = response.loaderId === sent.loaderId;
      testRunner.log(`response.loaderId matches request: ${sameLoaderId}`);
      const fromDiskCache = !!r.fromDiskCache;
      const fromServiceWorker = !!r.fromServiceWorker;
      testRunner.log(`response.fromDiskCache: ${
          fromDiskCache}, fromServiceWorker: ${fromServiceWorker}`);
      testRunner.log(`response.timing present: ${!!r.timing}`);
    }
    if (finished) {
      const hasLength = finished.encodedDataLength > 0;
      const within = entry.encodedDataLength <= finished.encodedDataLength;
      testRunner.log(`loadingFinished: encodedDataLength > 0: ${hasLength}`);
      testRunner.log(`dataReceived total: ${
          entry.dataLength}, encoded sum within finished: ${within}`);
    }
    if (failed) {
      const corsError = failed.corsErrorStatus?.corsError;
      testRunner.log(`loadingFailed: ${failed.errorText} canceled=${
          failed.canceled} blockedReason=${failed.blockedReason} corsError=${
          corsError}`);
    }
  }

  // 1. fetch() with a custom header.
  let done = waitForRequest('one-script.html?fetch');
  await session.evaluate(`fetch('${
      testRunner.url(
          'resources/one-script.html')}?fetch', {headers: {'X-Test': 'fetch'}}).then(r => r.text())`);
  describe(await done);

  // 2. POST with a body.
  done = waitForRequest('post-echo.pl');
  await session.evaluate(`fetch('${
      testRunner.url(
          'resources/post-echo.pl')}', {method: 'POST', body: 'payload', headers: {'X-Test': 'post'}}).then(r => r.text())`);
  const postEntry = await done;
  describe(postEntry);
  const postId = postEntry.events[0].params.requestId;
  const postData = await dp.Network.getRequestPostData({requestId: postId});
  testRunner.log(`getRequestPostData: ${
      postData.result?.postData ?? postData.error?.message}`);

  // 3. Image element.
  done = waitForRequest('abe.png');
  await session.evaluate(
      `new Promise(r => { const i = new Image(); i.onload = r; i.onerror = r; i.src = '${
          testRunner.url('resources/abe.png')}'; })`);
  describe(await done);

  // 4. Synchronous XHR.
  done = waitForRequest('hello-world.html');
  await session.evaluate(`{ const x = new XMLHttpRequest(); x.open('GET', '${
      testRunner.url(
          'resources/hello-world.html')}', false); x.setRequestHeader('X-Test', 'xhr'); x.send(); }`);
  describe(await done);

  // 5. Redirect chain.
  done = waitForRequest('final.js');
  await session.evaluate(`fetch('${
      testRunner.url('resources/redirect1.pl')}').then(r => r.text())`);
  describe(await done);

  // 6. Cross-origin request that fails the CORS preflight check. Both the
  // preflight and the failed request are reported.
  const preflightDone = waitForRequest('one-script.html?cors',
                                       p => p.initiator.type === 'preflight');
  done = waitForRequest('one-script.html?cors',
                        p => p.initiator.type !== 'preflight');
  await session.evaluate(
      `fetch('http://localhost:8000/inspector-protocol/network/resources/one-script.html?cors', {headers: {'X-Test': 'cors'}}).catch(() => {})`);
  describe(await preflightDone);
  describe(await done);

  // 7. Aborted fetch. The server waits before it sends the response, so that
  // the response cannot arrive before Blink cancels the request.
  done = waitForRequest('resource.php?wait=5000&abort');
  await session.evaluate(
      `{ const c = new AbortController(); fetch('http://127.0.0.1:8000/devtools/network/resources/resource.php?wait=5000&abort', {signal: c.signal}).catch(() => {}); c.abort(); }`);
  describe(await done);

  // 8. Script with a 404 response. The network load completes, then Blink
  // rejects the resource. The result must be a failure.
  done = waitForRequest('404.pl?script');
  await session.evaluate(
      `new Promise(r => { const s = document.createElement('script'); s.onload = r; s.onerror = r; s.src = '${
          testRunner.url(
              'resources/404.pl')}?script'; document.head.appendChild(s); })`);
  describe(await done);

  // 9. sendBeacon(): a keepalive request that the browser process proxies.
  done = waitForRequest('post-echo.pl?beacon');
  await session.evaluate(`navigator.sendBeacon('${
      testRunner.url('resources/post-echo.pl')}?beacon', 'beacon')`);
  describe(await done);

  // 10. Response body. Read it before the navigation below: Blink drops its
  // buffers on navigation.
  const fetchEntry = [...requests.values()].find(
      e => e.events[0].params.request.url.endsWith('one-script.html?fetch'));
  const body = await dp.Network.getResponseBody(
      {requestId: fetchEntry.events[0].params.requestId});
  testRunner.log(`getResponseBody length: ${
      body.result?.body.length ?? body.error?.message}`);

  // 11. Web font: Blink probes the cache first and restarts over the network on
  // a miss. That must still look like one request.
  done = waitForRequest('Ahem.ttf');
  await session.navigate(
      testRunner.url('resources/get-response-body-font.html'));
  describe(await done);

  // 12. Reload of a page with an image that is in the cache. The events must
  // show the values of the cached resource (for example its MIME type). The
  // field trial testing config disables the revalidation in the Blink memory
  // cache (crbug.com/585348302). So the network stack revalidates the image
  // and the renderer gets a 200 response, not a 304 response.
  await dp.Network.setCacheDisabled({cacheDisabled: false});
  // An earlier test in the same content_shell can leave the page or the image
  // in the HTTP cache.
  await dp.Network.clearBrowserCache();
  done = waitForRequest('resource.php?type=image&cached=1');
  await session.navigate(
      'http://127.0.0.1:8000/devtools/network/resources/cached-image.html');
  describe(await done);
  done = waitForRequest('resource.php?type=image&cached=1');
  await dp.Page.reload();
  describe(await done);

  testRunner.completeTest();
})
