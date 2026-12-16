// Regression test for https://crbug.com/595858893.
(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      `
      <div id=target><span id=existing></span></div>
      <div id=source><span id=moved></span></div>`,
      'Tests that DOM breakpoints do not pause during moveBefore(), where script is forbidden, and still pause for regular insertions.');

  await dp.DOM.enable();
  await dp.Debugger.enable();

  const {result: {root}} = await dp.DOM.getDocument({depth: -1});
  async function nodeIdFor(selector) {
    const {result} = await dp.DOM.querySelector({nodeId: root.nodeId, selector});
    return result.nodeId;
  }

  await dp.DOMDebugger.setDOMBreakpoint(
      {nodeId: await nodeIdFor('#target'), type: 'subtree-modified'});
  await dp.DOMDebugger.setDOMBreakpoint(
      {nodeId: await nodeIdFor('#moved'), type: 'node-removed'});

  let phase = 'moveBefore';
  dp.Debugger.onPaused(message => {
    testRunner.log(
        'Paused on ' + message.params.data.type + ' during ' + phase);
    dp.Debugger.resume();
  });

  await session.evaluate(`
    document.getElementById('target').moveBefore(
        document.getElementById('moved'), document.getElementById('existing'));
  `);
  testRunner.log('moveBefore completed');

  phase = 'appendChild';
  await session.evaluate(`
    document.getElementById('target').appendChild(
        document.createElement('b'));
  `);
  testRunner.log('appendChild completed');

  phase = 'insertBefore';
  await session.evaluate(`
    document.getElementById('target').insertBefore(
        document.createElement('i'), document.getElementById('existing'));
  `);
  testRunner.log('insertBefore completed');

  testRunner.log('Children: ' + await session.evaluate(`
    [...document.getElementById('target').children]
        .map(e => e.id || e.localName).join(',')
  `));
  testRunner.completeTest();
})
