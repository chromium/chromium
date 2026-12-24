(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      `
      <script>
        window.activations = 0;
        window.toolManager.addEventListener(
            'toolactivated', () => window.activations++);
        window.toolManager.registerTool({
          name: 'set_volume',
          execute: ({volume}) => 'Volume set to ' + volume,
          naturalLanguageProperties: {
            description: 'Sets the volume',
            inputSchema: {
              type: 'object',
              properties: {volume: {type: 'integer', minimum: 0, maximum: 100}},
              required: ['volume'],
              additionalProperties: false,
            },
            outputSchema: {},
          },
        });
      </script>
      `,
      'Tests that DevTools and the console are told why input that does not ' +
          'match a WebMCP tool\'s inputSchema was rejected.');

  const consoleMessages = [];
  dp.Log.onEntryAdded(({params: {entry}}) => {
    if (entry.text.startsWith('WebMCP:')) {
      consoleMessages.push(`${entry.source} ${entry.level}: ${entry.text}`);
    }
  });
  await dp.Log.enable();

  const addedPromise = dp.WebMCP.onceToolsAdded();
  await dp.WebMCP.enable();
  const {params: {tools}} = await addedPromise;
  const tool = tools.find(tool => tool.name === 'set_volume');
  const {result: {frameTree}} = await dp.Page.getFrameTree();
  const frameId = frameTree.frame.id;

  // Invokes the tool with `input`, and logs what DevTools and the page see.
  async function invokeTool(input) {
    testRunner.log(
        `\n--- Invoking set_volume with ${JSON.stringify(input)} ---`);
    const respondedPromise = dp.WebMCP.onceToolResponded();
    await dp.WebMCP.invokeTool({frameId, toolId: tool.toolId, input});
    const {params} = await respondedPromise;
    testRunner.log(params, 'toolResponded: ', [], ['invocationId']);
    testRunner.log(`Console messages: ${JSON.stringify(consoleMessages)}`);
    testRunner.log(`toolactivated events: ${
        await session.evaluate('window.activations')}`);
    consoleMessages.length = 0;
  }

  await invokeTool({volume: 150, muted: true});
  await invokeTool({volume: 50});

  testRunner.completeTest();
});
