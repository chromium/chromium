(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      `
      <style>
        ::view-transition-group(*),
        ::view-transition-old(*),
        ::view-transition-new(*) {
          animation-duration: 600s;
        }
      </style>
      <div style='width:100px; height:100px; view-transition-name: target;'></div>
      <div style='width:100px; height:100px; view-transition-name: other;'></div>`,
      'Tests that skipping a view transition while paused on a node-removed DOM breakpoint during Unbind does not UAF the view transition names vector.');

  await session.evaluateAsync(`
     new Promise(async (resolve) => {
       window.vt = document.startViewTransition();
       await vt.ready;
       getComputedStyle(document.documentElement,
                        '::view-transition-new(root)').background;
       resolve();
     });
  `);

  await dp.DOM.enable();
  await dp.Debugger.enable();
  const {result} = await dp.DOM.getDocument({depth: -1});
  const viewTransition = result.root.children[0].pseudoElements[0];
  const group =
      viewTransition.pseudoElements.find(p => p.pseudoIdentifier === 'target');
  await dp.DOMDebugger.setDOMBreakpoint(
      {nodeId: group.nodeId, type: 'node-removed'});

  dp.Debugger.onPaused(async message => {
    testRunner.log('Paused on ' + message.params.data.type);
    await session.evaluate(`
      vt.skipTransition();
      getComputedStyle(document.documentElement).color;
    `);
    dp.Debugger.resume();
  });

  await session.evaluate('document.documentElement.remove()');
  testRunner.log('Completed');
  testRunner.completeTest();
})
