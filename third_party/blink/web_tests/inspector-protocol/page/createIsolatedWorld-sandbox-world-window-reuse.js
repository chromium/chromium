(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startURL(
      '../resources/blank.html',
      'Tests a sandbox world when a same-origin navigation reuses the ' +
          'window of an initial empty document.');

  await dp.Runtime.enable();
  await dp.Page.enable();
  const destroyedContexts = [];
  dp.Runtime.onExecutionContextDestroyed(
      event => destroyedContexts.push(event.params.executionContextId));

  // A frame shows the initial empty document only until its first navigation
  // commits. An iframe without `src` commits about:blank synchronously, so the
  // test uses an iframe with `src` and holds the request. The world is created
  // while the navigation is pending.
  const frameUrl = testRunner.url('../resources/blank.html');
  await dp.Fetch.enable({patterns: [{urlPattern: '*blank.html'}]});
  const requestPaused = dp.Fetch.onceRequestPaused();
  await session.evaluate(url => {
    const frame = document.createElement('iframe');
    frame.id = 'frame';
    frame.src = url;
    window.frameLoaded = new Promise(resolve => frame.onload = resolve);
    document.body.appendChild(frame);
    frame.contentDocument.body.innerHTML = '<p id="old">old content</p>';
    frame.contentWindow.mainWorldMarker = 'kept';
  }, frameUrl);
  const request = (await requestPaused).params;
  const frameId = request.frameId;
  const contextId =
      (await dp.Page.createIsolatedWorld(
           {frameId, worldName: 'Sandbox world', sandboxWorld: true}))
          .result.executionContextId;

  async function log(expression) {
    const result =
        await dp.Runtime.evaluate({expression, contextId, returnByValue: true});
    let text;
    if (result.error) {
      text = `protocol error: ${result.error.message}`;
    } else if (result.result.exceptionDetails) {
      text = `exception: ${
          result.result.exceptionDetails.exception.description.split('\n')[0]}`;
    } else {
      text = JSON.stringify(result.result.result.value);
    }
    testRunner.log(`${expression} => ${text}`);
  }

  testRunner.log('\nBefore the navigation:');
  await log(
      `globalThis.oldDocument = document; globalThis.oldNode = document.querySelector('#old'); oldNode.textContent`);

  testRunner.log(
      '\nAfter a same-origin navigation from the initial empty document:');
  await dp.Fetch.continueRequest({requestId: request.requestId});
  await session.evaluateAsync(() => window.frameLoaded);
  await dp.Fetch.disable();
  // Blink keeps the LocalDOMWindow in this case. The main world keeps its
  // global object, and the sandbox world stays alive in the same way.
  testRunner.log(`Main world kept its global object: ${
      await session.evaluate(
          () =>
              document.getElementById('frame').contentWindow.mainWorldMarker ===
              'kept')}`);
  testRunner.log(
      `Sandbox world was destroyed: ${destroyedContexts.includes(contextId)}`);
  await log(`typeof oldNode`);
  // `document` is the new document.
  await log(`document === oldDocument`);
  await log(`document.querySelector('#old')`);
  await log(`document.firstChild.nodeName`);
  // A retained node still reads the old document, as in the main world.
  await log(`oldNode.textContent`);
  await log(`oldDocument.querySelector('#old') === oldNode`);
  await log(`oldDocument.location`);
  await log(`oldDocument.URL`);
  await log(`document.location.href === window.location.href`);
  await log(`typeof window`);

  testRunner.log('\nAfter a second navigation, which creates a new window:');
  await session.evaluateAsync(url => new Promise(resolve => {
                                const frame = document.getElementById('frame');
                                frame.onload = resolve;
                                frame.src = url + '?second';
                              }),
                              frameUrl);
  testRunner.log(`Main world kept its global object: ${
      await session.evaluate(
          () =>
              document.getElementById('frame').contentWindow.mainWorldMarker ===
              'kept')}`);
  testRunner.log(
      `Sandbox world was destroyed: ${destroyedContexts.includes(contextId)}`);
  await log(`typeof document`);

  testRunner.completeTest();
})
