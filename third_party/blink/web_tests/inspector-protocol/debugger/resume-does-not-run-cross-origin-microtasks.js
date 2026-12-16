(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that resuming from a debugger pause does not run pending ' +
      'cross-origin microtasks while the paused script is still on the stack.');

  await dp.DOM.enable();
  await dp.Runtime.enable();
  await dp.Debugger.enable();

  const events = [];
  dp.Runtime.onConsoleAPICalled(({params}) => {
    events.push(params.args.map(a => a.value).join(' '));
  });

  // Create an opaque-origin data: iframe (separate MicrotaskQueue) with a
  // MutationObserver. Mutating its DOM via CDP while the main frame is paused
  // enqueues a microtask on the iframe's MicrotaskQueue without entering JS.
  await session.evaluateAsync(`
    new Promise(resolve => {
      window.addEventListener('message', e => {
        if (e.data === 'iframe-ready') resolve();
      }, {once: true});
      const iframe = document.createElement('iframe');
      iframe.src = 'data:text/html,' + encodeURIComponent(
        '<div id="target"></div><script>' +
        'new MutationObserver(() => console.log("iframe-microtask"))' +
        '  .observe(document.getElementById("target"), {attributes: true});' +
        'top.postMessage("iframe-ready", "*");' +
        '</' + 'script>'
      );
      document.body.appendChild(iframe);
    });
  `);

  const evalPromise = session.evaluate(`
    (function pauseAndResume() {
      debugger;
      console.log('after-debugger');
    })();
  `);

  await dp.Debugger.oncePaused();

  // Mutate the data: iframe's DOM via CDP while paused, queuing its
  // MutationObserver microtask.
  const {result: {nodes}} =
      await dp.DOM.getFlattenedDocument({depth: -1, pierce: true});
  const iframeNode = nodes.find(n => n.localName === 'iframe');
  const {result: {nodeId}} = await dp.DOM.querySelector({
    nodeId: iframeNode.contentDocument.nodeId,
    selector: '#target',
  });
  await dp.DOM.setAttributeValue({nodeId, name: 'data-x', value: '1'});

  // Resuming destroys WebScopedPagePauser inside the nested task before the
  // end-of-task microtask checkpoint runs. The stack-local deferral in
  // ClientMessageLoopAdapter::RunLoop() must keep the iframe's microtask
  // deferred until pauseAndResume() unwinds.
  await dp.Debugger.resume();
  await evalPromise;

  // Flush a turn so all console events from deferred microtasks are delivered.
  await session.evaluate('0');

  testRunner.log(events);
  testRunner.completeTest();
})
