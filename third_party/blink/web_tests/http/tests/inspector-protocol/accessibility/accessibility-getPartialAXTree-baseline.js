(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startHTML(
      `
    <main><button id="button">button text</button></main>
  `,
      'Tests Accessibility.getPartialAXTree with nodeId, backendNodeId and objectId');
  await dp.Accessibility.enable();

  const {result: {root}} = await dp.DOM.getDocument();
  const {result: {nodeId}} =
      await dp.DOM.querySelector({nodeId: root.nodeId, selector: '#button'});
  const {result: {node: {backendNodeId}}} = await dp.DOM.describeNode({nodeId});
  const {result: {object: {objectId}}} = await dp.DOM.resolveNode({nodeId});

  await logLookup('nodeId', {nodeId, fetchRelatives: false});
  await logLookup('backendNodeId', {backendNodeId, fetchRelatives: false});
  await logLookup('objectId', {objectId, fetchRelatives: false});
  await logLookup('With relatives', {nodeId});
  await logLookup('Nonexistent backendNodeId', {backendNodeId: 999999999});

  testRunner.completeTest();

  async function logLookup(testCase, params) {
    const {error, result} = await dp.Accessibility.getPartialAXTree(params);
    testRunner.log(`${testCase}: ${
        error ?
            error.message :
            result.nodes
                .map(node => `${node.role?.value} "${node.name?.value ?? ''}"`)
                .join(', ')}`);
  }
});
