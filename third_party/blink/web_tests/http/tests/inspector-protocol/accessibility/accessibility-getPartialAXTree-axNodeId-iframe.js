(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp, page} = await testRunner.startBlank(
      'Tests Accessibility.getPartialAXTree with axNodeId within an iframe');

  await dp.Accessibility.enable();

  const complete = dp.Accessibility.onceLoadComplete();

  await page.navigate(
      testRunner.url('../resources/page-with-iframe-accessible-name.html'));

  await complete;

  const dumpAccessibilityNodesFromList = (await testRunner.loadScript(
      '../resources/accessibility-dumpAccessibilityNodesFromList.js'))(
      testRunner, session);

  const {result: {frameTree}} = await dp.Page.getFrameTree();
  const frameId = frameTree.childFrames[0].frame.id;
  const {result} = await dp.Accessibility.getFullAXTree({frameId});

  // Replaces each node from the iframe's tree with the result of looking it up
  // by axNodeId and frameId, then prints the tree those lookups make up, which
  // ends the test. It logs 'Lookup differs for <node_role>' if a lookup returns
  // a different node.
  const lookedUp = [];
  for (const node of result.nodes) {
    const {result: found} = await dp.Accessibility.getPartialAXTree(
        {axNodeId: node.nodeId, frameId, fetchRelatives: false});
    if (JSON.stringify(found.nodes[0]) !== JSON.stringify(node))
      testRunner.log(`Lookup differs for ${node.role.value}`);
    lookedUp.push(found.nodes[0]);
  }
  dumpAccessibilityNodesFromList(lookedUp);
});
