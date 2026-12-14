(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startHTML(
      `<!DOCTYPE html><iframe></iframe>`,
      `Tests attribute-modified DOM breakpoint during cross-quirks-mode adoptNode.`);

  await dp.Debugger.enable();
  await dp.DOM.enable();
  await dp.DOM.getDocument({depth: -1, pierce: true});

  // Adoption runs while script is forbidden, so the breakpoint must not pause.
  let paused = false;
  dp.Debugger.onPaused(() => {
    paused = true;
    dp.Debugger.resume();
  });

  async function runCase(attrName, attrValue) {
    testRunner.log(`Testing ${attrName}="${attrValue}"`);
    const evalRes = await dp.Runtime.evaluate({
      expression: `(() => {
        const frame = document.querySelector('iframe');
        const qdoc = frame.contentDocument;
        qdoc.open();
        qdoc.write('<div></div>');
        qdoc.close();
        const el = qdoc.createElement('div');
        el.setAttribute('a0', '0');
        el.setAttribute('${attrName}', '${attrValue}');
        for (let i = 1; i <= 6; i++) {
          el.setAttribute('a' + i, String(i));
        }
        window.el = el;
        return el;
      })()`
    });
    await dp.DOM.getDetachedDomNodes();
    const objectId = evalRes.result.result.objectId;
    const {result: {nodeId}} = await dp.DOM.requestNode({objectId});
    await dp.DOMDebugger.setDOMBreakpoint({nodeId, type: 'attribute-modified'});

    paused = false;
    const adoptRes = await dp.Runtime.evaluate({
      expression: `(() => {
        document.adoptNode(window.el);
        return window.el.getAttribute('${attrName}');
      })()`
    });
    testRunner.log(`Paused during adoptNode: ${paused}`);
    testRunner.log(`Result: ${adoptRes.result.result.value}`);
  }

  await runCase('id', 'Foo');
  await runCase('class', 'Bar');

  testRunner.completeTest();
})
