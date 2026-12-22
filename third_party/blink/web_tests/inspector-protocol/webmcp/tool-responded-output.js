(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startHTML(
      `<script>(${String(() => {
        const results = {
          string_tool: 'hello',
          quoted_string_tool: 'say "hi"',
          json_looking_string_tool: '42',
          json_object_string_tool: '{"a":1}',
          surrogate_string_tool: 'a\uD800b',
          empty_string_tool: '',
          number_tool: 42,
          infinity_tool: Infinity,
          object_tool: {a: [1, 'two']},
          null_tool: null,
          undefined_tool: undefined,
        };
        for (const [name, result] of Object.entries(results)) {
          document.modelContext.registerTool({
            name,
            description: name,
            execute: async () => result,
          });
        }
      })})()</script>`,
      'Tests that WebMCP toolResponded reports a tool\'s result as the JSON value that the tool\'s document reports, so that a string result stays a string, even if its text is JSON.');

  const toolsAddedPromise = dp.WebMCP.onceToolsAdded();
  await dp.WebMCP.enable();
  const {params: toolsAdded} = await toolsAddedPromise;

  for (const {frameId, name: toolName} of toolsAdded.tools) {
    const respondedPromise = dp.WebMCP.onceToolResponded();
    await dp.WebMCP.invokeTool({frameId, toolName, input: {}});
    const {params: responded} = await respondedPromise;
    testRunner.log(
        `${toolName}: ${responded.status} ${JSON.stringify(responded.output)}`);
  }

  testRunner.completeTest();
});
