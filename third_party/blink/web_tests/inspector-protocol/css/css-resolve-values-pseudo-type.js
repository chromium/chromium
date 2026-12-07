(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startHTML(
      '<div id="d"></div>',
      'Tests CSS.resolveValues with uncommon and invalid pseudoType values.');

  await dp.DOM.enable();
  await dp.CSS.enable();

  const {result: {root}} = await dp.DOM.getDocument();
  const {result: {nodeId}} =
      await dp.DOM.querySelector({nodeId: root.nodeId, selector: '#d'});

  for (const pseudoType
           of ['overscroll-area-parent', 'skeleton', 'invalid-pseudo-type']) {
    const response = await dp.CSS.resolveValues(
        {values: ['1px'], nodeId, propertyName: 'width', pseudoType});
    testRunner.log(`pseudoType: ${pseudoType}`);
    testRunner.log(response.error || response.result);
  }

  testRunner.completeTest();
});
