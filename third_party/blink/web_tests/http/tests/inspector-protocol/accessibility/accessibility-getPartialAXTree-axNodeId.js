(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      `
    <style>
      #pseudo::before { content: "before"; }
      #pseudo::after { content: "after"; }
    </style>
    <div id="pseudo" role="group">middle</div>
    <div role="tablist" aria-label="tablist" aria-owns="tab2">
      <div id="tab1" role="tab" aria-label="tab1"></div>
    </div>
    <div id="tab2" role="tab" aria-label="tab2"></div>
    <div role="group" aria-label="parent">
      <div role="presentation">
        <div id="button" role="button" aria-label="child"></div>
      </div>
    </div>
  `,
      'Tests Accessibility.getPartialAXTree with axNodeId');
  await dp.Accessibility.enable();
  const dumpAccessibilityNodesFromList = (await testRunner.loadScript(
      '../resources/accessibility-dumpAccessibilityNodesFromList.js'))(
      testRunner, session);

  const {result} = await dp.Accessibility.getFullAXTree();

  // Replaces each node from getFullAXTree with the result of looking it up by
  // axNodeId, then prints the tree those lookups make up, which ends the test.
  // It logs 'Lookup differs for <node_role>' if a lookup returns a different
  // node.
  testRunner.log('\nTree from axNodeId lookups:');
  const lookedUp = [];
  for (const node of result.nodes) {
    const {result: found} = await dp.Accessibility.getPartialAXTree(
        {axNodeId: node.nodeId, fetchRelatives: false});
    if (JSON.stringify(found.nodes[0]) !== JSON.stringify(node))
      testRunner.log(`Lookup differs for ${node.role.value}`);
    lookedUp.push(found.nodes[0]);
  }
  dumpAccessibilityNodesFromList(lookedUp);
});
