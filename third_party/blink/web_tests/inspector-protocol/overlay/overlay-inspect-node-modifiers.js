(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startHTML(
      `
    <div id="first" style="position:absolute;top:0;left:0;width:100px;height:100px;background:blue"></div>
    <div id="second" onclick="window.clicked = true" style="position:absolute;top:0;left:120px;width:100px;height:100px;background:green"></div>
  `,
      'Tests that Overlay.inspectNodeRequested reports modifier keys.');

  await dp.DOM.enable();
  await dp.Overlay.enable();
  await dp.DOM.getDocument();
  await dp.Overlay.setInspectMode({mode: 'searchForNode', highlightConfig: {}});

  let highlightRequestCount = 0;
  dp.Overlay.onNodeHighlightRequested(() => {
    highlightRequestCount++;
  });

  async function inspectAt(x, y, modifiers, moveFirst = true) {
    const highlightsBefore = highlightRequestCount;
    const requested = dp.Overlay.onceInspectNodeRequested();
    if (moveFirst) {
      await dp.Input.dispatchMouseEvent({
        type: 'mouseMoved',
        button: 'none',
        buttons: 0,
        x,
        y,
        modifiers,
      });
    }
    await dp.Input.dispatchMouseEvent({
      type: 'mousePressed',
      button: 'left',
      buttons: 1,
      clickCount: 1,
      x,
      y,
      modifiers,
    });
    await dp.Input.dispatchMouseEvent({
      type: 'mouseReleased',
      button: 'left',
      buttons: 0,
      clickCount: 1,
      x,
      y,
      modifiers,
    });
    const event = await requested;
    const {result: {node}} =
        await dp.DOM.describeNode({backendNodeId: event.params.backendNodeId});
    const idIndex = node.attributes.indexOf('id');
    const id = idIndex >= 0 ? node.attributes[idIndex + 1] : node.localName;
    const extraHighlights = highlightRequestCount - highlightsBefore;
    testRunner.log(`id=${id} modifiers=${event.params.modifiers} highlights=${
        extraHighlights}`);
  }

  // Plain click -> modifiers=0.
  await inspectAt(50, 50, 0);
  // Alt+Click -> modifiers=1.
  await inspectAt(150, 50, 1);
  // Second click at the same spot without mouseMoved still inspects, emits no
  // extra highlight event, and does not leak through to the page.
  await inspectAt(150, 50, 0, /* moveFirst= */ false);
  // Ctrl+Alt+Click when hovered_node_ was cleared by the prior pick still
  // resolves and inspects instead of leaking through to the page.
  await inspectAt(150, 50, 3, /* moveFirst= */ false);
  // Shift+Click -> modifiers=8.
  await inspectAt(50, 50, 8);
  // Alt+Shift+Click -> modifiers=9.
  await inspectAt(150, 50, 9);
  // Ctrl+Click -> modifiers=2.
  await inspectAt(50, 50, 2);
  // Meta+Click -> modifiers=4.
  await inspectAt(150, 50, 4);

  const clicked =
      await dp.Runtime.evaluate({expression: 'Boolean(window.clicked)'});
  testRunner.log(`page clicked=${clicked.result.result.value}`);

  testRunner.completeTest();
});
