(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startHTML(
      `
    <input data-test id="checkbox-required" type="checkbox" required>
    <input data-test id="checkbox-optional" type="checkbox">
    <div data-test id="aria-checkbox-required" role="checkbox" aria-required="true"></div>

    <div data-test id="switch-required" role="switch" aria-required="true"></div>
    <div data-test id="switch-optional" role="switch"></div>

    <input data-test id="radio-required" type="radio" name="g1" required>
    <input data-test id="radio-optional" type="radio" name="g2">
    <div data-test id="aria-radio-required" role="radio" aria-required="true"></div>
    <div data-test id="aria-radio-optional" role="radio"></div>

    <input data-test id="search-required" type="search" required>
    <input data-test id="search-optional" type="search">

    <select data-test id="select-required" required><option>A</option></select>
    <select data-test id="select-optional"><option>A</option></select>
    <select data-test id="listbox-required" multiple required><option>A</option></select>

    <input data-test id="date-required" type="date" required>
    <input data-test id="date-optional" type="date">
    <input data-test id="time-required" type="time" required>
    <input data-test id="time-optional" type="time">
    <input data-test id="datetime-required" type="datetime-local" required>
    <input data-test id="datetime-optional" type="datetime-local">

    <input data-test id="file-required" type="file" required>
    <input data-test id="file-optional" type="file">

    <input data-test id="text-required" type="text" required>
    <input data-test id="text-optional" type="text">
    <textarea data-test id="textarea-required" required></textarea>
    <textarea data-test id="textarea-optional"></textarea>

    <button data-test id="button">Click</button>
    <button data-test id="button-aria-required" aria-required="true">Click</button>
    <button data-test id="button-required" required>Click</button>

    <input data-test id="range-required" type="range" required>
    <input data-test id="color-required" type="color" required>
    <fieldset data-test id="fieldset-required" required></fieldset>
    <output data-test id="output-required" required></output>
  `,
      'Tests that CDP exposes the required property on all supporting roles.');

  function formatRequired(axNode) {
    const prop = (axNode.properties || []).find(p => p.name === 'required');
    return prop ? `${prop.value.value} (${prop.value.type})` : '<absent>';
  }

  const {result: {root}} = await dp.DOM.getDocument({depth: -1});
  const {result: {nodeIds}} = await dp.DOM.querySelectorAll({
    nodeId: root.nodeId,
    selector: '[data-test]',
  });

  const {result: {nodes: fullNodes}} = await dp.Accessibility.getFullAXTree();
  const fullByBackendId = new Map();
  for (const node of fullNodes) {
    if (node.backendDOMNodeId !== undefined)
      fullByBackendId.set(node.backendDOMNodeId, node);
  }

  for (const nodeId of nodeIds) {
    const {result: {node: domNode}} = await dp.DOM.describeNode({nodeId});
    const attrs = domNode.attributes || [];
    const idIndex = attrs.indexOf('id');
    const id = idIndex >= 0 ? attrs[idIndex + 1] : '<no-id>';

    const {result: {nodes}} = await dp.Accessibility.getPartialAXTree({
      nodeId,
      fetchRelatives: false,
    });
    const partialNode = nodes[0];
    const partialRole = partialNode.role ? partialNode.role.value : '<no-role>';
    const partialRequired = formatRequired(partialNode);

    const fullNode = fullByBackendId.get(domNode.backendNodeId);
    const fullRole =
        fullNode && fullNode.role ? fullNode.role.value : '<missing>';
    const fullRequired = fullNode ? formatRequired(fullNode) : '<missing>';
    if (partialRole !== fullRole || partialRequired !== fullRequired) {
      testRunner.log(
          `MISMATCH #${id}: partial=(${partialRole}, ${partialRequired}) ` +
          `full=(${fullRole}, ${fullRequired})`);
    }
    testRunner.log(`#${id}: role=${partialRole} required=${partialRequired}`);
  }

  testRunner.completeTest();
});
