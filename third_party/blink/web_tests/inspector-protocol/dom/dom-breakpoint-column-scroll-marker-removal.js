(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      `
      <style>
        #mc, #mc2 {
          width: 200px;
          height: 100px;
          columns: 100px;
          column-fill: auto;
          overflow-x: auto;
          scrollbar-width: none;
          scroll-marker-group: after;
        }
        #mc::column::scroll-marker,
        #mc2::column::scroll-marker {
          content: "x";
        }
        #mc.hide::column::scroll-marker {
          display: none;
        }
        .spacer {
          height: 500px;
        }
      </style>
      <div id="mc"><div class="spacer"></div></div>
      <div id="mc2"><div class="spacer"></div></div>`,
      'Tests DOM breakpoints on ::column::scroll-marker during style recalc and node removal.');

  await dp.DOM.enable();
  await dp.Debugger.enable();

  const {result: {root}} = await dp.DOM.getDocument({depth: -1});

  function findById(node, id) {
    if (node.attributes) {
      for (let i = 0; i < node.attributes.length; i += 2) {
        if (node.attributes[i] === 'id' && node.attributes[i + 1] === id) {
          return node;
        }
      }
    }
    for (const child of node.children || []) {
      const found = findById(child, id);
      if (found)
        return found;
    }
    return null;
  }

  function findColumnScrollMarkers(el) {
    const columns =
        (el.pseudoElements || []).filter(p => p.pseudoType === 'column');
    return columns.map(c => (c.pseudoElements ||
                             []).find(p => p.pseudoType === 'scroll-marker'));
  }

  // Case 1: Disposing ::column::scroll-marker during style recalc
  // (UpdateColumnPseudoElements).
  const mc = findById(root, 'mc');
  const markers1 = findColumnScrollMarkers(mc);
  testRunner.log('Case 1 has multiple markers: ' + (markers1.length >= 3));
  await dp.DOMDebugger.setDOMBreakpoint(
      {nodeId: markers1[1].nodeId, type: 'node-removed'});

  let phase = 'style-recalc';
  dp.Debugger.onPaused(async message => {
    testRunner.log('Paused on ' + message.params.data.type + ' during ' +
                   phase);
    if (phase === 'style-recalc') {
      await dp.DOM.removeNode({nodeId: mc.nodeId});
    } else if (phase === 'script-removal') {
      await session.evaluate(`
        const el = document.getElementById('mc2');
        el.style.display = 'none';
        el.offsetHeight;
      `);
    }
    dp.Debugger.resume();
  });

  await session.evaluate(`
    const mc = document.getElementById('mc');
    mc.classList.add('hide');
    mc.offsetHeight;
  `);
  testRunner.log('Case 1 completed');

  // Case 2: Removing #mc2 from script while a node-removed breakpoint is
  // armed on column 1's ::scroll-marker, mutating #mc2 while paused inside
  // InspectorDOMAgent::Unbind -> ForEachSupportedPseudo.
  phase = 'script-removal';
  const mc2 = findById(root, 'mc2');
  const markers2 = findColumnScrollMarkers(mc2);
  testRunner.log('Case 2 has multiple markers: ' + (markers2.length >= 3));
  await dp.DOMDebugger.setDOMBreakpoint(
      {nodeId: markers2[1].nodeId, type: 'node-removed'});

  await session.evaluate(`document.getElementById('mc2').remove()`);
  testRunner.log('Case 2 completed');

  testRunner.completeTest();
})
