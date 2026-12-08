(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp, session} = await testRunner.startHTML(
      '<!DOCTYPE html><div id="container"></div>',
      'Tests subtree-modified DOM breakpoints together with fragment parsing via innerHTML.');

  await dp.DOM.enable();
  await dp.Debugger.enable();
  const {result: {root}} = await dp.DOM.getDocument({depth: -1});
  await dp.DOMDebugger.setDOMBreakpoint(
      {nodeId: root.nodeId, type: 'subtree-modified'});

  testRunner.log('Setting innerHTML on a detached element');
  const result = await session.evaluate(`
    const detached = document.createElement('div');
    detached.innerHTML = '<div><span>a</span></div>';
    detached.innerHTML;
  `);
  testRunner.log('Detached innerHTML: ' + result);

  testRunner.log('Setting innerHTML on an attached element');
  const pausedPromise = dp.Debugger.oncePaused();
  const evaluatePromise = session.evaluate(`
    document.getElementById('container').innerHTML = '<div><span>b</span></div>';
    document.getElementById('container').innerHTML;
  `);
  const {params} = await pausedPromise;
  testRunner.log('Paused: ' + params.reason + ' ' + params.data.type);
  await dp.Debugger.resume();
  testRunner.log('Attached innerHTML: ' + await evaluatePromise);
  testRunner.completeTest();
});
