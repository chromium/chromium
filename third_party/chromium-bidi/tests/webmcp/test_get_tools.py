# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import pytest
from anys import ANY_DICT, ANY_STR
from test_helpers import execute_command, get_tree, goto_url

# Registers a tool in the page. The page keeps an `AbortController` per tool, so
# that tests can unregister it.
REGISTER_TOOL = """
async (name) => {
  window.toolControllers ??= {};
  window.toolControllers[name] = new AbortController();
  await document.modelContext.registerTool(
    {
      name,
      description: `Description of ${name}`,
      inputSchema: {type: 'object', properties: {text: {type: 'string'}}},
      annotations: {readOnlyHint: true},
      execute: async (input) => ({echo: input.text}),
    },
    {signal: window.toolControllers[name].signal},
  );
}
"""

# A page that registers the tool `name` when it loads.
REGISTER_ON_LOAD = """<script>
document.modelContext.registerTool({{
  name: '{name}',
  description: 'Description of {name}',
  execute: async () => 'done',
}});
</script>"""


async def register_tool(websocket, context, name):
    await execute_command(
        websocket,
        {
            "method": "script.callFunction",
            "params": {
                "functionDeclaration": REGISTER_TOOL,
                "arguments": [{"type": "string", "value": name}],
                "target": {"context": context},
                "awaitPromise": True,
            },
        },
    )


async def get_tools(websocket, context):
    result = await execute_command(
        websocket,
        {"method": "goog:webmcp.getTools", "params": {"context": context}},
    )
    return result["tools"]


def names(tools):
    return sorted(tool["name"] for tool in tools)


@pytest.mark.asyncio
async def test_get_tools_returns_registered_tool(websocket, context_id, html):
    await goto_url(websocket, context_id, html())
    await register_tool(websocket, context_id, "echo")

    tools = await get_tools(websocket, context_id)

    assert tools == [
        {
            "tool": ANY_STR,
            "context": context_id,
            "name": "echo",
            "description": "Description of echo",
            "inputSchema": {
                "type": "object",
                "properties": {"text": {"type": "string"}},
            },
            "annotations": ANY_DICT,
            "stackTrace": ANY_DICT,
        }
    ]
    assert tools[0]["annotations"]["readOnly"] is True


@pytest.mark.asyncio
async def test_get_tools_filters_by_context(
    websocket, context_id, another_context_id, html
):
    await goto_url(websocket, context_id, html())
    await goto_url(websocket, another_context_id, html())
    await register_tool(websocket, context_id, "tool_1")
    await register_tool(websocket, another_context_id, "tool_2")

    assert names(await get_tools(websocket, context_id)) == ["tool_1"]
    assert names(await get_tools(websocket, another_context_id)) == ["tool_2"]


@pytest.mark.asyncio
async def test_get_tools_requires_context(websocket):
    with pytest.raises(Exception) as exception_info:
        await execute_command(
            websocket, {"method": "goog:webmcp.getTools", "params": {}}
        )

    assert exception_info.value.args[0]["error"] == "invalid argument"


@pytest.mark.asyncio
async def test_get_tools_includes_cross_origin_iframe(websocket, context_id, html):
    # Cross-origin iframes can use WebMCP only if the `tools` permissions policy
    # allows it.
    iframe_url = html(REGISTER_ON_LOAD.format(name="oopif_tool"), False)
    await goto_url(
        websocket,
        context_id,
        html(f'<iframe allow="tools" src="{iframe_url}"></iframe>'),
    )
    tree = await get_tree(websocket, context_id)
    iframe_id = tree["contexts"][0]["children"][0]["context"]

    tools = await get_tools(websocket, context_id)

    assert [(tool["name"], tool["context"]) for tool in tools] == [
        ("oopif_tool", iframe_id)
    ]
    assert await get_tools(websocket, iframe_id) == tools


@pytest.mark.asyncio
async def test_get_tools_misses_same_process_iframe_tools_registered_before_enable(
    websocket, context_id, html, iframe
):
    # Known limitation: `WebMCP.enable` replays only the tools of the root frame
    # of a target, so tools that a same-process iframe registered before the
    # mapper enabled the domain are missing. Update this test when CDP replays
    # the tools of all frames.
    await goto_url(
        websocket,
        context_id,
        html(iframe(html(REGISTER_ON_LOAD.format(name="early_tool")))),
    )
    tree = await get_tree(websocket, context_id)
    iframe_id = tree["contexts"][0]["children"][0]["context"]

    assert await get_tools(websocket, context_id) == []

    # Tools registered after the domain is enabled are reported.
    await register_tool(websocket, iframe_id, "late_tool")
    tools = await get_tools(websocket, context_id)
    assert [(tool["name"], tool["context"]) for tool in tools] == [
        ("late_tool", iframe_id)
    ]


@pytest.mark.asyncio
async def test_get_tools_forgets_tools_after_navigation(websocket, context_id, html):
    await goto_url(websocket, context_id, html())
    await register_tool(websocket, context_id, "echo")
    assert names(await get_tools(websocket, context_id)) == ["echo"]

    await goto_url(websocket, context_id, html("<p>Another page</p>"))

    assert await get_tools(websocket, context_id) == []


@pytest.mark.asyncio
async def test_get_tools_unknown_context(websocket):
    with pytest.raises(Exception) as exception_info:
        await get_tools(websocket, "unknown")

    assert exception_info.value.args[0] == {
        "error": "no such frame",
        "message": "Context unknown not found",
    }
