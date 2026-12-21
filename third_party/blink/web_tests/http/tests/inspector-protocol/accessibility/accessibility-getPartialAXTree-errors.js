(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startBlank(
      'Tests Accessibility.getPartialAXTree errors');

  await logLookup('Before Accessibility.enable', {axNodeId: '1'});

  await dp.Accessibility.enable();

  const {result: {node: {nodeId}}} = await dp.Accessibility.getRootAXNode();

  await logLookup('Empty', {axNodeId: ''});
  await logLookup('Zero', {axNodeId: '0'});
  await logLookup('Negative one', {axNodeId: '-1'});
  await logLookup('Not a number', {axNodeId: 'foo'});
  await logLookup('Out of range', {axNodeId: '99999999999'});
  await logLookup('Valid id with trailing characters',
                  {axNodeId: `${nodeId}abc`});
  await logLookup('Nonexistent', {axNodeId: '999999999'});
  await logLookup('Unknown frameId', {axNodeId: nodeId, frameId: 'unknown'});
  await logLookup('No identifiers', {});

  testRunner.completeTest();

  async function logLookup(testCase, params) {
    const {error, result} = await dp.Accessibility.getPartialAXTree(
        {...params, fetchRelatives: false});

    testRunner.log(
        `${testCase}: ${error ? error.message : result.nodes[0].role.value}`);
  }
});
