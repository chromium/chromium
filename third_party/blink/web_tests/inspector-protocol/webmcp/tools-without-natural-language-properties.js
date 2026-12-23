(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      `
      <script>
        const naturalLanguageProperties = {
          description: "A tool described to agents",
          inputSchema: { type: "object", properties: {} },
          outputSchema: { type: "object", properties: {} },
        };
        async function echo(input) { return input; }
        async function fail() { throw new Error("This tool always fails"); }

        // Tools without natural language properties are only usable by web
        // content, so DevTools must neither list them nor report their
        // invocations. Each hidden tool is registered or executed before its
        // visible counterpart so that, if it were reported, its event would
        // show up in the log first.
        window.initialHiddenController = new AbortController();
        window.toolManager.registerTool(
            { name: "initial_hidden_tool", execute: echo },
            { signal: window.initialHiddenController.signal });
        window.initialVisibleController = new AbortController();
        window.toolManager.registerTool(
            { name: "initial_visible_tool", execute: echo,
              naturalLanguageProperties },
            { signal: window.initialVisibleController.signal });

        window.registerNewTools = function() {
          window.toolManager.registerTool(
              { name: "new_hidden_tool", execute: echo });
          window.toolManager.registerTool(
              { name: "new_hidden_failing_tool", execute: fail });
          window.toolManager.registerTool(
              { name: "new_visible_tool", execute: echo,
                naturalLanguageProperties });
        };

        window.unregisterInitialTools = function() {
          window.initialHiddenController.abort();
          window.initialVisibleController.abort();
        };

        // Executes the tool called name with Tool#execute(), which is what
        // runs tools without natural language properties, and returns the
        // JSON of its result, or the message of its rejection.
        window.executeFromPage = async function(name) {
          const tools = await document.modelContext.getTools();
          const tool = tools.find(tool => tool.name === name);
          try {
            return JSON.stringify(await tool.execute({}));
          } catch (e) {
            return e.message;
          }
        };
      </script>
      `,
      'Tests that DevTools ignores WebMCP tools without natural language ' +
          'properties.');

  dp.WebMCP.onToolsAdded(e => {
    testRunner.log(e.params, 'Adding ', undefined, ['toolId']);
  });
  dp.WebMCP.onToolsRemoved(e => {
    testRunner.log(e.params, 'Removing ', undefined, ['toolId']);
  });
  dp.WebMCP.onToolInvoked(e => {
    testRunner.log(`Invoked ${e.params.toolName}`);
  });
  dp.WebMCP.onToolResponded(e => {
    testRunner.log(`Responded ${e.params.status}`);
  });

  testRunner.log('Enabling WebMCP Domain');
  let added = dp.WebMCP.onceToolsAdded();
  await dp.WebMCP.enable();
  await added;

  testRunner.log('Registering hidden tools and a visible tool...');
  added = dp.WebMCP.onceToolsAdded();
  session.evaluate('window.registerNewTools()');
  await added;

  testRunner.log('Invoking a hidden tool from DevTools...');
  const {result} = await dp.Page.getFrameTree();
  const frameId = result.frameTree.frame.id;
  const response = await dp.WebMCP.invokeTool(
      {frameId, toolName: 'new_hidden_tool', input: {}});
  testRunner.log(response.error ?
                     `invokeTool error message: ${response.error.message}` :
                     'invokeTool unexpectedly succeeded');

  testRunner.log('Executing hidden tools from the page...');
  testRunner.log(
      await session.evaluateAsync('window.executeFromPage("new_hidden_tool")'));
  testRunner.log(await session.evaluateAsync(
      'window.executeFromPage("new_hidden_failing_tool")'));

  testRunner.log('Executing a visible tool from the page...');
  const responded = dp.WebMCP.onceToolResponded();
  await session.evaluateAsync('window.executeFromPage("new_visible_tool")');
  await responded;

  testRunner.log('Unregistering the initial hidden and visible tools...');
  const removed = dp.WebMCP.onceToolsRemoved();
  session.evaluate('window.unregisterInitialTools()');
  await removed;

  testRunner.completeTest();
});
