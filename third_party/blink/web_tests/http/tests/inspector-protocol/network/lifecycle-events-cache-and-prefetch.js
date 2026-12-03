(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests connection and security fields for an HTTPS HTTP disk cache ` +
      `hit, a 304 revalidation, a cross-frame memory cache hit in one ` +
      `process, and an HTTPS link rel=prefetch.`);

  const base = 'https://127.0.0.1:8443/inspector-protocol/network/resources/';

  function describe(label, response) {
    const fromDiskCache = !!response.fromDiskCache;
    const fromPrefetchCache = !!response.fromPrefetchCache;
    testRunner.log(`--- ${label}`);
    testRunner.log(`status: ${response.status}, fromDiskCache: ${
        fromDiskCache}, fromPrefetchCache: ${fromPrefetchCache}`);
    testRunner.log(`securityState: ${response.securityState}`);
    testRunner.log(`has securityDetails: ${!!response.securityDetails}`);
    testRunner.log(`remoteIPAddress: ${response.remoteIPAddress}`);
    testRunner.log(`remotePort: ${response.remotePort}`);
    testRunner.log(`protocol: ${response.protocol}`);
  }

  // Returns the responseReceived params of the first request whose response
  // URL ends with `urlEnd`, when the loadingFinished event of that request
  // arrives.
  function finishedResponse(urlEnd) {
    return new Promise(resolve => {
      let response;
      const onResponse = event => {
        if (!response && event.params.response.url.endsWith(urlEnd)) {
          response = event.params;
        }
      };
      const onFinished = event => {
        if (response && event.params.requestId === response.requestId) {
          dp.Network.offResponseReceived(onResponse);
          dp.Network.offLoadingFinished(onFinished);
          resolve(response);
        }
      };
      dp.Network.onResponseReceived(onResponse);
      dp.Network.onLoadingFinished(onFinished);
    });
  }

  function fetchText(url) {
    return session.evaluateAsync(`fetch('${url}').then(r => r.text())`);
  }

  await dp.Page.enable();
  await dp.Network.enable();
  await dp.Network.setCacheDisabled({cacheDisabled: false});
  await dp.Network.clearBrowserCache();
  await session.navigate(base + 'hello-world.html');

  // 1. HTTPS HTTP disk cache hit (fetch bypasses Blink's MemoryCache).
  const diskUrl = base + 'cached.php?disk-cache-hit';
  let finished = finishedResponse(diskUrl);
  await fetchText(diskUrl);
  describe('disk cache seed (network)', (await finished).response);

  finished = finishedResponse(diskUrl);
  await fetchText(diskUrl);
  describe('HTTPS HTTP disk cache hit', (await finished).response);

  // 2. HTTPS 304 Not Modified revalidation. The body of the resource is a
  // random number. An equal body shows that the second load used the cache
  // entry and did not load the resource again.
  const revalUrl = base + 'cached-revalidate.php?reval-hit';
  finished = finishedResponse(revalUrl);
  const seedBody = await fetchText(revalUrl);
  describe('revalidation seed (network)', (await finished).response);

  finished = finishedResponse(revalUrl);
  const revalidatedBody = await fetchText(revalUrl);
  describe('HTTPS 304 revalidation', (await finished).response);
  testRunner.log(
      `body is the body of the seed: ${revalidatedBody === seedBody}`);

  // 3. Cross-frame memory cache hit in the same renderer process.
  finished = finishedResponse('one-script.php');
  await session.navigate(base + 'one-script.html');
  const mainScriptParams = await finished;
  describe('main frame script (network)', mainScriptParams.response);

  const servedFromCache = dp.Network.onceRequestServedFromCache();
  finished = finishedResponse('one-script.php');
  await session.evaluateAsync(`new Promise(resolve => {
    const f = document.createElement('iframe');
    f.onload = () => resolve();
    f.src = '${base}one-script.html';
    document.body.appendChild(f);
  })`);
  const iframeScriptParams = await finished;
  const cachedId = (await servedFromCache).params.requestId;
  describe('same-process iframe script (memory cache)',
           iframeScriptParams.response);
  testRunner.log(`iframe script used memory cache: ${
      cachedId === iframeScriptParams.requestId}`);
  testRunner.log(`iframe frameId differs from main frameId: ${
      iframeScriptParams.frameId !== mainScriptParams.frameId}`);

  // 4. HTTPS <link rel="prefetch">, and the first use of the prefetched
  // resource. fromPrefetchCache shows that the use took the response of the
  // prefetch from the HTTP cache.
  await session.navigate(base + 'hello-world.html');
  const prefetchUrl = base + 'cached.php?prefetch-test';
  finished = finishedResponse(prefetchUrl);
  await session.evaluate(`{
    const link = document.createElement('link');
    link.rel = 'prefetch';
    link.href = '${prefetchUrl}';
    document.head.appendChild(link);
  }`);
  describe('HTTPS link rel=prefetch', (await finished).response);

  finished = finishedResponse(prefetchUrl);
  await fetchText(prefetchUrl);
  describe('first use of the prefetched HTTPS resource',
           (await finished).response);

  testRunner.completeTest();
})
