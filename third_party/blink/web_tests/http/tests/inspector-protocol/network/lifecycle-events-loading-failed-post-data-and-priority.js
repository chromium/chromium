(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests the content of Network.loadingFailed for a blocked request, a ` +
      `canceled request and a CORS failure, of Network.requestWillBeSent ` +
      `for a POST request with and without maxPostDataSize, and of ` +
      `Network.resourceChangedPriority.`);

  await dp.Page.enable();
  await dp.Network.enable();
  await dp.Network.setCacheDisabled({cacheDisabled: true});
  await session.navigate(testRunner.url('resources/hello-world.html'));

  function name(url) {
    return url.split('/').pop();
  }

  const eventNames = [
    'RequestWillBeSent', 'ResponseReceived', 'DataReceived', 'LoadingFinished',
    'LoadingFailed', 'ResourceChangedPriority'
  ];

  // Runs `expression` and returns the events of the request to a URL that
  // has `urlPart`, up to loadingFinished or loadingFailed. Calls `onEvent`,
  // when it is given, for each of these events.
  async function run(urlPart, expression, onEvent) {
    const events = [];
    let requestId;
    let listener;
    const done = new Promise(resolve => {
      listener = event => {
        if (event.method === 'Network.requestWillBeSent' && !requestId &&
            event.params.request.url.includes(urlPart) &&
            event.params.initiator.type !== 'preflight') {
          requestId = event.params.requestId;
        }
        if (event.params.requestId !== requestId) {
          return;
        }
        events.push(event);
        if (onEvent) {
          onEvent(event);
        }
        if (event.method === 'Network.loadingFinished' ||
            event.method === 'Network.loadingFailed') {
          resolve();
        }
      };
      for (const name of eventNames) {
        dp.Network[`on${name}`](listener);
      }
    });
    session.evaluate(expression);
    await done;
    for (const name of eventNames) {
      dp.Network[`off${name}`](listener);
    }
    return events;
  }

  function logFailure(label, events) {
    const methods = events.map(e => e.method.replace('Network.', ''))
                        .filter(method => method !== 'dataReceived');
    const sent = events[0].params;
    const failed = events.at(-1).params;
    testRunner.log(`--- ${label}`);
    testRunner.log(`events: ${methods.join(' > ')}`);
    testRunner.log(`request: ${sent.request.method} ${
        name(sent.request.url)}, type: ${sent.type}`);
    testRunner.log(`loadingFailed.type: ${failed.type}`);
    testRunner.log(`loadingFailed.errorText: "${failed.errorText}"`);
    testRunner.log(`loadingFailed.canceled: ${failed.canceled}`);
    testRunner.log(`loadingFailed.blockedReason: ${failed.blockedReason}`);
    testRunner.log(`loadingFailed.corsErrorStatus: ${
        JSON.stringify(failed.corsErrorStatus)}`);
  }

  await dp.Network.setBlockedURLs({urls: ['*?blocked-by-inspector']});
  logFailure(
      'request that Network.setBlockedURLs blocks',
      await run(
          'blocked-by-inspector',
          `fetch('${
              testRunner.url(
                  'resources/hello-world.html')}?blocked-by-inspector').catch(() => {})`));
  await dp.Network.setBlockedURLs({urls: []});

  // The server waits before it sends the response headers, and the page
  // cancels the fetch when requestWillBeSent arrives. So the response cannot
  // arrive before the cancellation.
  logFailure('canceled request',
             await run('canceled', `
        window.controller = new AbortController();
        fetch('/devtools/network/resources/resource.php?wait=5000&canceled',
              {signal: window.controller.signal}).catch(() => {});
        undefined;`,
                       event => {
                         if (event.method === 'Network.requestWillBeSent') {
                           session.evaluate('window.controller.abort()');
                         }
                       }));

  logFailure('script with a 404 response', await run('404.pl?failures', `{
        const script = document.createElement('script');
        script.src = '${testRunner.url('resources/404.pl')}?failures';
        document.head.appendChild(script);
      }`));

  logFailure(
      'CORS failure',
      await run(
          'cors-failure',
          `fetch('http://localhost:8000/inspector-protocol/network/resources/` +
              `hello-world.html?cors-failure').catch(() => {})`));

  // A request that the content security policy blocks does not start.
  await session.navigate(testRunner.url(`resources/page-with-csp.php?csp=${
      encodeURIComponent('img-src \'none\'')}`));
  logFailure('request that the content security policy blocks',
             await run('blocked-by-csp', `{
        const image = document.createElement('img');
        image.src = '${testRunner.url('resources/abe.png')}?blocked-by-csp';
        document.body.appendChild(image);
      }`));
  await session.navigate(testRunner.url('resources/hello-world.html'));

  function logPost(label, events) {
    const request = events[0].params.request;
    const entries =
        (request.postDataEntries ?? []).map(entry => atob(entry.bytes));
    testRunner.log(`--- ${label}`);
    testRunner.log(`method: ${request.method}`);
    testRunner.log(`hasPostData: ${request.hasPostData}`);
    testRunner.log(`postData: ${request.postData}`);
    testRunner.log(`postDataEntries: ${JSON.stringify(entries)}`);
    testRunner.log(`Content-Type: ${request.headers['Content-Type']}`);
  }
  const post = `fetch('${testRunner.url('resources/post-echo.pl')}?post-data', {
      method: 'POST', body: 'post body',
      headers: {'Content-Type': 'text/plain'}}).then(r => r.text())`;
  logPost('POST request', await run('post-data', post));
  await dp.Network.disable();
  await dp.Network.enable({maxPostDataSize: 4});
  logPost('POST request with a body over maxPostDataSize',
          await run('post-data', post));
  await dp.Network.disable();
  await dp.Network.enable({maxPostDataSize: 9});
  logPost('POST request with a body of maxPostDataSize',
          await run('post-data', post));

  // An image has a low priority when the request starts. The priority
  // changes when layout finds the image in the viewport. Fetch holds the
  // request until the change arrives, so the request cannot finish before
  // the change.
  await dp.Fetch.enable({patterns: [{urlPattern: '*priority-change'}]});
  const paused = dp.Fetch.onceRequestPaused();
  let continued = false;
  const priorityEvents = await run(
      'priority-change', `{
      const image = document.createElement('img');
      image.src = '/resources/square100.png?priority-change';
      document.body.appendChild(image);
    }`,
      async event => {
        if (event.method === 'Network.resourceChangedPriority' && !continued) {
          continued = true;
          dp.Fetch.continueRequest(
              {requestId: (await paused).params.requestId});
        }
      });
  await dp.Fetch.disable();
  const changes = priorityEvents.filter(e => e.method ===
                                            'Network.resourceChangedPriority');
  testRunner.log('--- priority change');
  testRunner.log(
      `initialPriority: ${priorityEvents[0].params.request.initialPriority}`);
  testRunner.log(`resourceChangedPriority events: ${changes.length}`);
  for (const change of changes) {
    const hasTimestamp = change.params.timestamp > 0;
    testRunner.log(`newPriority: ${change.params.newPriority}, timestamp: ${
        hasTimestamp}`);
  }

  testRunner.completeTest();
})
