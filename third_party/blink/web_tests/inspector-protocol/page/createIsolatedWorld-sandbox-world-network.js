(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startURL(
      '../resources/blank.html',
      'Tests that a script in a sandbox world has no network access.');

  await dp.Runtime.enable();
  await dp.Page.enable();
  await dp.Network.enable();

  const requests = [];
  dp.Network.onRequestWillBeSent(
      event => requests.push(event.params.request.url.split('/').pop()));
  dp.Network.onWebSocketCreated(event => requests.push('websocket'));
  const nextTask = () => session.evaluateAsync(
      () => new Promise(resolve => setTimeout(resolve, 0)));
  async function takeRequests() {
    // A request starts in a later task. Wait before the read.
    await nextTask();
    await nextTask();
    return requests.splice(0);
  }

  const frameId = (await dp.Page.getResourceTree()).result.frameTree.frame.id;
  const baseUrl = testRunner.url('../resources/');

  // The control shows that the test records a request from a script.
  testRunner.log('\nControl: the main world can send a request:');
  await session.evaluateAsync(
      url => fetch(url + 'blank.html?from-main-world').then(r => r.text()),
      baseUrl);
  testRunner.log(await takeRequests(), 'Requests: ');

  const contextId =
      (await dp.Page.createIsolatedWorld(
           {frameId, worldName: 'Sandbox world', sandboxWorld: true}))
          .result.executionContextId;

  async function log(expression) {
    const result = await dp.Runtime.evaluate(
        {expression, contextId, returnByValue: true, awaitPromise: true});
    let text;
    if (result.error) {
      text = `protocol error: ${result.error.message}`;
    } else if (result.result.exceptionDetails) {
      text = `exception: ${
          result.result.exceptionDetails.exception.description.split('\n')[0]}`;
    } else {
      text = JSON.stringify(result.result.result.value);
    }
    testRunner.log(`${expression.replaceAll(baseUrl, '<base>/')} => ${text}`);
  }

  testRunner.log('\nThe sandbox world has no API that sends a request:');
  const names = [
    'fetch',
    'XMLHttpRequest',
    'WebSocket',
    'WebSocketStream',
    'EventSource',
    'WebTransport',
    'RTCPeerConnection',
    'Worker',
    'SharedWorker',
    'importScripts',
    'navigator',
    'Image',
    'Audio',
    'Request',
    'Response',
    'BroadcastChannel',
    'WebAssembly',
    'open',
    'Option',
    'FontFace',
    'Notification',
    'PaymentRequest',
    'ReportingObserver'
  ];
  await log(`${JSON.stringify(names)}.filter(name => name in globalThis)`);
  await log(`['assign', 'replace', 'reload'].filter(name => name in location)`);
  await log(`(() => { const before = location.href; location.href = '${
      baseUrl}empty.js?from-location'; location = '${
      baseUrl}empty.js?from-location-assign'; window.location = '${
      baseUrl}empty.js?from-window-location-assign'; document.location = '${
      baseUrl}empty.js?from-doc-location-assign'; document.location.href = '${
      baseUrl}empty.js?from-doc-location-href'; return location.href === before && document.location.href === before && Object.isFrozen(location) && Object.isFrozen(document.location); })()`);

  testRunner.log('\nDynamic import rejects and sends no request:');
  const rejected = `.then(() => 'imported', e => e.message)`;
  await log(`import('${baseUrl}empty.js?from-sandbox-world')${rejected}`);
  await log(`import('data:text/javascript,export default 1')${rejected}`);
  await log(
      `import('${baseUrl}empty.js?json', {with: {type: 'json'}})${rejected}`);
  // A dynamic import in code that eval() or Function() creates uses the same
  // host callback.
  await log(`eval("import('${baseUrl}empty.js?from-eval')")${rejected}`);
  await log(`new Function("return import('${
      baseUrl}empty.js?from-function')")()${rejected}`);

  testRunner.log('\nA sandbox world node has no member that sends a request:');
  // The only way to the DOM is a SandboxWorldNode. It has no setter, so the
  // script cannot set a URL attribute or add an element that loads a resource.
  await log(`(function() {
    'use strict';
    const html = document.querySelector('html');
    const failures = [];
    for (const name of ['innerHTML', 'outerHTML', 'src', 'href', 'background']) {
      try {
        html[name] = '<img src="${baseUrl}empty.js?from-setter">';
        failures.push(name + ' did not throw');
      } catch (e) {
      }
    }
    return failures;
  })()`);

  testRunner.log(await takeRequests(), 'Requests from the sandbox world: ');

  testRunner.completeTest();
})
