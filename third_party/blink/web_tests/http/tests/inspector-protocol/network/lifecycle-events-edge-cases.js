(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests connection and security fields for an ORB-blocked HTTPS ` +
      `response, Fetch.continueRequest without URL change, ` +
      `Fetch.continueResponse, a URL with a fragment, duplicate response ` +
      `headers, and an HTTPS EventSource.`);

  const base = 'https://127.0.0.1:8443/inspector-protocol/network/resources/';
  const crossSite =
      'https://devtools.oopif.test:8443/inspector-protocol/network/resources/';

  function describe(label, response) {
    testRunner.log(`--- ${label}`);
    testRunner.log(`status: ${response.status}`);
    testRunner.log(`securityState: ${response.securityState}`);
    testRunner.log(`has securityDetails: ${!!response.securityDetails}`);
    testRunner.log(`remoteIPAddress: ${response.remoteIPAddress}`);
    testRunner.log(`remotePort: ${response.remotePort}`);
    testRunner.log(`protocol: ${response.protocol}`);
  }

  // Returns the responseReceived params of the first request whose response
  // URL is `url`, when the loadingFinished event of that request arrives.
  function finishedResponse(url) {
    return new Promise(resolve => {
      let response;
      const onResponse = event => {
        if (!response && event.params.response.url === url) {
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

  // Returns the response body without the line break at its end. The line
  // break of the test server is different on Windows.
  async function bodyOf(requestId) {
    const result = await dp.Network.getResponseBody({requestId});
    const body = result.result?.body ?? result.error?.message;
    return JSON.stringify(body?.trim());
  }

  await dp.Page.enable();
  await dp.Network.enable();
  await dp.Network.setCacheDisabled({cacheDisabled: true});
  await session.navigate(base + 'hello-world.html');

  // 1. ORB-blocked response: a no-cors fetch of a cross-origin HTML document
  // that has X-Content-Type-Options: nosniff. The same no-cors fetch of the
  // same-origin resource is the reference: it has a body. The page does not
  // read the body of the two responses.
  function fetchNoCors(url) {
    return session.evaluateAsync(`fetch('${url}', {mode: 'no-cors'}).then(
        r => 'resolved, type ' + r.type, () => 'rejected')`);
  }
  const referenceUrl = base + 'nosniff.pl?orb-reference';
  let finished = finishedResponse(referenceUrl);
  const referenceFetchResult = await fetchNoCors(referenceUrl);
  const reference = await finished;
  testRunner.log('--- same-origin reference of the ORB-blocked resource');
  testRunner.log(`fetch result: ${referenceFetchResult}`);
  testRunner.log(`response body: ${await bodyOf(reference.requestId)}`);

  const orbUrl = crossSite + 'nosniff.pl?orb-test';
  let orbId;
  let orbResponse = null;
  const orbEvents = [];
  const orbDone = new Promise(resolve => {
    const onSent = e => {
      if (e.params.request.url === orbUrl) {
        orbId = e.params.requestId;
        orbEvents.push('requestWillBeSent');
      }
    };
    const onResp = e => {
      if (e.params.requestId === orbId) {
        orbResponse = e.params.response;
        orbEvents.push('responseReceived');
      }
    };
    const onEnd = kind => e => {
      if (e.params.requestId === orbId) {
        orbEvents.push(kind);
        dp.Network.offRequestWillBeSent(onSent);
        dp.Network.offResponseReceived(onResp);
        dp.Network.offLoadingFinished(onFin);
        dp.Network.offLoadingFailed(onFail);
        resolve(e.params);
      }
    };
    const onFin = onEnd('loadingFinished');
    const onFail = onEnd('loadingFailed');
    dp.Network.onRequestWillBeSent(onSent);
    dp.Network.onResponseReceived(onResp);
    dp.Network.onLoadingFinished(onFin);
    dp.Network.onLoadingFailed(onFail);
  });
  const orbFetchResult = await fetchNoCors(orbUrl);
  const orbEnd = await orbDone;
  if (orbResponse) {
    describe('ORB-blocked cross-origin HTTPS response', orbResponse);
  } else {
    testRunner.log('--- ORB-blocked cross-origin HTTPS response');
    testRunner.log(`errorText: ${orbEnd.errorText}`);
  }
  testRunner.log(`ORB events: ${orbEvents.join(' > ')}`);
  testRunner.log(`fetch result: ${orbFetchResult}`);
  testRunner.log(`response body: ${await bodyOf(orbId)}`);

  // 2. Fetch.continueRequest with modified header (URL unchanged).
  const contReqUrl =
      base + 'echo-headers.php?headers=HTTP_X_ADDED&continue-req';
  await dp.Fetch.enable(
      {patterns: [{urlPattern: '*continue-req*', requestStage: 'Request'}]});
  finished = finishedResponse(contReqUrl);
  const reqBodyPromise = fetchText(contReqUrl);
  let paused = (await dp.Fetch.onceRequestPaused()).params;
  await dp.Fetch.continueRequest({
    requestId: paused.requestId,
    headers: [{name: 'X-Added', value: 'added-val'}],
  });
  describe('Fetch.continueRequest (same URL, added header)',
           (await finished).response);
  testRunner.log(`echoed header: ${(await reqBodyPromise).trim()}`);
  await dp.Fetch.disable();

  // 3. Fetch.continueResponse at the Response stage.
  const contRespUrl = base + 'hello-world.html?continue-resp';
  await dp.Fetch.enable(
      {patterns: [{urlPattern: '*continue-resp*', requestStage: 'Response'}]});
  finished = finishedResponse(contRespUrl);
  const respPromise = fetchText(contRespUrl);
  paused = (await dp.Fetch.onceRequestPaused()).params;
  await dp.Fetch.continueResponse({
    requestId: paused.requestId,
    responseCode: 201,
    responseHeaders: [
      {name: 'Content-Type', value: 'text/plain'},
      {name: 'X-Edited', value: 'yes'},
    ],
  });
  const contResp = (await finished).response;
  describe('Fetch.continueResponse (Response stage)', contResp);
  testRunner.log(`X-Edited header: ${
      contResp.headers['X-Edited'] ?? contResp.headers['x-edited']}`);
  await respPromise;
  await dp.Fetch.disable();

  // 4. URL with a #fragment.
  const fragBaseUrl = base + 'hello-world.html?frag-test';
  const fragSent = dp.Network.onceRequestWillBeSent(
      e => e.params.request.url === fragBaseUrl);
  finished = finishedResponse(fragBaseUrl);
  await fetchText(fragBaseUrl + '#section1');
  const sentReq = (await fragSent).params.request;
  describe('HTTPS fetch with URL fragment', (await finished).response);
  testRunner.log(`urlFragment: ${sentReq.urlFragment}`);

  // 5. Duplicate response headers merged into one entry.
  const dupUrl = base + 'multiple-headers.php?dup-headers';
  finished = finishedResponse(dupUrl);
  await fetchText(dupUrl);
  const dupResp = (await finished).response;
  describe('HTTPS response with duplicate headers', dupResp);
  const pragmaKey = Object.keys(dupResp.headers)
                        .find(k => k.toLowerCase() === 'access-control-pragma');
  testRunner.log(`merged Access-Control-Pragma: ${
      JSON.stringify(dupResp.headers[pragmaKey])}`);

  // 6. HTTPS EventSource.
  const sseUrl = base + 'event-stream.asis?sse-test';
  finished = finishedResponse(sseUrl);
  const sseMessage = dp.Network.onceEventSourceMessageReceived();
  await session.evaluateAsync(`new Promise(resolve => {
    const sse = new EventSource('${sseUrl}');
    sse.onerror = () => {
      sse.close();
      resolve();
    };
  })`);
  describe('HTTPS EventSource', (await finished).response);
  testRunner.log(`EventSource data: ${(await sseMessage).params.data}`);

  testRunner.completeTest();
})
