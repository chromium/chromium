(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      `
    <input id="checkbox" type="checkbox" aria-label="before">
  `,
      'Tests Accessibility.getPartialAXTree with axNodeId after page changes');

  await dp.Accessibility.enable();

  const {result: {root}} = await dp.DOM.getDocument();
  const {result: {nodeId}} =
      await dp.DOM.querySelector({nodeId: root.nodeId, selector: '#checkbox'});
  // Get node by nodeID, then get its axNodeId to be used later.
  const {result} =
      await dp.Accessibility.getPartialAXTree({nodeId, fetchRelatives: false});
  const axNodeId = result.nodes[0].nodeId;

  await logLookup('Before Checkbox changes');

  await session.evaluate(`
    const checkbox = document.getElementById('checkbox');
    checkbox.ariaLabel = 'after';
    checkbox.checked = true;
  `);
  await logLookup('After Checkbox changes');

  await session.evaluate(`document.getElementById('checkbox').remove();`);
  await logLookup('After removing the Checkbox');

  testRunner.completeTest();

  async function logLookup(testCase) {
    const {error, result} = await dp.Accessibility.getPartialAXTree(
        {axNodeId, fetchRelatives: false});
    if (error) {
      testRunner.log(`${testCase}: ${error.message}`);
      return;
    }
    const node = result.nodes[0];
    const checked = node.properties.find(p => p.name === 'checked').value.value;
    testRunner.log(`${testCase}: ${node.role.value} "${
        node.name.value}" checked=${checked}`);
  }
});
