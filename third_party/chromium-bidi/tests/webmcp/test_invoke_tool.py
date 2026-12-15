# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

import pytest
from anys import ANY_DICT, ANY_STR
from test_helpers import (
    execute_command,
    goto_url,
    read_JSON_message,
    send_JSON_command,
    subscribe,
    wait_for_command,
    wait_for_event,
)


async def request_access(websocket, grant):
    """Adds an access grant to a restricted session."""
    await execute_command(
        websocket,
        {"method": "goog:session.requestAccess", "params": {"grants": [grant]}},
    )


# Registers the tool `name` that runs `execute`, and unregisters it when the page
# calls `window.toolControllers[name].abort()`.
REGISTER_TOOL = """
async (name, execute) => {
  window.toolControllers ??= {};
  window.toolControllers[name] = new AbortController();
  await document.modelContext.registerTool(
    {
      name,
      description: `Description of ${name}`,
      execute: eval(execute),
    },
    {signal: window.toolControllers[name].signal},
  );
}
"""


async def register_tool(
    websocket, context, name, execute="async (input) => ({echo: input.text})"
):
    """Registers a tool without waiting for the response, so that no event is
    dropped while waiting. Returns the command ID."""
    return await send_JSON_command(
        websocket,
        {
            "method": "script.callFunction",
            "params": {
                "functionDeclaration": REGISTER_TOOL,
                "arguments": [
                    {"type": "string", "value": name},
                    {"type": "string", "value": execute},
                ],
                "target": {"context": context},
                "awaitPromise": True,
            },
        },
    )


async def get_tool_id(websocket, context, name):
    result = await execute_command(
        websocket,
        {"method": "goog:webmcp.getTools", "params": {"context": context}},
    )
    [tool] = [tool for tool in result["tools"] if tool["name"] == name]
    return tool["tool"]


async def invoke_tool(websocket, context, tool, tool_input):
    """Invokes the tool and returns the invocation ID."""
    command_id = await send_JSON_command(
        websocket,
        {
            "method": "goog:webmcp.invokeTool",
            "params": {"context": context, "tool": tool, "input": tool_input},
        },
    )
    # CDP responds before it reports the invocation.
    result = await wait_for_command(websocket, command_id)
    return result["invocation"]


@pytest.mark.asyncio
async def test_tools_added_and_removed_events(websocket, context_id, html):
    await goto_url(websocket, context_id, html())
    await subscribe(websocket, ["goog:webmcp"])

    command_id = await register_tool(websocket, context_id, "echo")
    event = await wait_for_event(websocket, "goog:webmcp.toolsAdded")
    await wait_for_command(websocket, command_id)

    assert event == {
        "type": "event",
        "method": "goog:webmcp.toolsAdded",
        "params": {
            "context": context_id,
            "tools": [
                {
                    "tool": ANY_STR,
                    "context": context_id,
                    "name": "echo",
                    "description": "Description of echo",
                    "stackTrace": ANY_DICT,
                }
            ],
        },
    }
    tool_id = event["params"]["tools"][0]["tool"]

    await send_JSON_command(
        websocket,
        {
            "method": "script.evaluate",
            "params": {
                "expression": "window.toolControllers.echo.abort()",
                "target": {"context": context_id},
                "awaitPromise": False,
            },
        },
    )
    event = await wait_for_event(websocket, "goog:webmcp.toolsRemoved")

    assert event == {
        "type": "event",
        "method": "goog:webmcp.toolsRemoved",
        "params": {
            "context": context_id,
            "tools": [{"tool": tool_id, "name": "echo"}],
        },
    }


@pytest.mark.asyncio
async def test_no_tools_added_event_for_existing_tools(websocket, context_id, html):
    await goto_url(websocket, context_id, html())
    command_id = await register_tool(websocket, context_id, "existing")
    await wait_for_command(websocket, command_id)

    # Subscribing enables the CDP domain, which replays the existing tools
    # before `WebMCP.enable` responds, so before `session.subscribe` does. Read
    # every message: waiting for the responses would skip the events.
    subscribe_id = await send_JSON_command(
        websocket,
        {"method": "session.subscribe", "params": {"events": ["goog:webmcp"]}},
    )
    get_tools_id = await send_JSON_command(
        websocket,
        {"method": "goog:webmcp.getTools", "params": {"context": context_id}},
    )
    responses = {}
    events = []
    while len(responses) < 2:
        message = await read_JSON_message(websocket)
        if message.get("id") in (subscribe_id, get_tools_id):
            responses[message["id"]] = message
        elif message.get("type") == "event":
            events.append(message["method"])

    assert responses[subscribe_id]["type"] == "success"
    tools = responses[get_tools_id]["result"]["tools"]
    assert [tool["name"] for tool in tools] == ["existing"]
    assert "goog:webmcp.toolsAdded" not in events


@pytest.mark.asyncio
async def test_invoke_tool_completed(websocket, context_id, html):
    await goto_url(websocket, context_id, html())
    await subscribe(websocket, ["goog:webmcp"])
    await wait_for_command(
        websocket, await register_tool(websocket, context_id, "echo")
    )
    tool_id = await get_tool_id(websocket, context_id, "echo")

    invocation = await invoke_tool(websocket, context_id, tool_id, {"text": "hi"})

    assert await wait_for_event(websocket, "goog:webmcp.toolInvoked") == {
        "type": "event",
        "method": "goog:webmcp.toolInvoked",
        "params": {
            "context": context_id,
            "invocation": invocation,
            "input": {"text": "hi"},
            "tool": tool_id,
            "name": "echo",
        },
    }
    assert await wait_for_event(websocket, "goog:webmcp.toolResponded") == {
        "type": "event",
        "method": "goog:webmcp.toolResponded",
        "params": {
            "context": context_id,
            "invocation": invocation,
            "status": "completed",
            "output": {"echo": "hi"},
        },
    }


@pytest.mark.asyncio
async def test_invoke_tool_error(websocket, context_id, html):
    await goto_url(websocket, context_id, html())
    await subscribe(websocket, ["goog:webmcp.toolResponded"])
    await wait_for_command(
        websocket,
        await register_tool(
            websocket,
            context_id,
            "failing",
            "async () => { throw new Error('boom'); }",
        ),
    )
    tool_id = await get_tool_id(websocket, context_id, "failing")

    invocation = await invoke_tool(websocket, context_id, tool_id, {})

    event = await wait_for_event(websocket, "goog:webmcp.toolResponded")
    assert event["params"]["context"] == context_id
    assert event["params"]["invocation"] == invocation
    assert event["params"]["status"] == "error"
    assert event["params"]["exception"]["type"] == "error"


@pytest.mark.asyncio
async def test_cancel_invocation(websocket, context_id, html):
    await goto_url(websocket, context_id, html())
    await subscribe(websocket, ["goog:webmcp"])
    await wait_for_command(
        websocket,
        await register_tool(
            websocket, context_id, "pending", "() => new Promise(() => {})"
        ),
    )
    tool_id = await get_tool_id(websocket, context_id, "pending")
    invocation = await invoke_tool(websocket, context_id, tool_id, {})
    await wait_for_event(websocket, "goog:webmcp.toolInvoked")

    command_id = await send_JSON_command(
        websocket,
        {
            "method": "goog:webmcp.cancelInvocation",
            "params": {"context": context_id, "invocation": invocation},
        },
    )

    event = await wait_for_event(websocket, "goog:webmcp.toolResponded")
    assert await wait_for_command(websocket, command_id) == {}
    assert event["params"]["context"] == context_id
    assert event["params"]["invocation"] == invocation
    assert event["params"]["status"] == "canceled"


@pytest.mark.asyncio
async def test_invoke_unknown_tool(websocket, context_id, html):
    await goto_url(websocket, context_id, html())

    with pytest.raises(Exception) as exception_info:
        await execute_command(
            websocket,
            {
                "method": "goog:webmcp.invokeTool",
                "params": {"context": context_id, "tool": "unknown", "input": {}},
            },
        )

    assert exception_info.value.args[0] == {
        "error": "invalid argument",
        "message": f"Tool 'unknown' not found in context {context_id}",
    }


@pytest.mark.asyncio
async def test_cancel_unknown_invocation(websocket, context_id, html):
    await goto_url(websocket, context_id, html())

    with pytest.raises(Exception) as exception_info:
        await execute_command(
            websocket,
            {
                "method": "goog:webmcp.cancelInvocation",
                "params": {"context": context_id, "invocation": "unknown"},
            },
        )

    assert exception_info.value.args[0] == {
        "error": "invalid argument",
        "message": f"Invocation 'unknown' not found in context {context_id}",
    }


@pytest.mark.asyncio
@pytest.mark.parametrize(
    "capabilities", [{"goog:sessionType": "restricted"}], indirect=True
)
async def test_restricted_session_requires_grant(websocket):
    # A restricted session starts without access grants.
    await request_access(
        websocket, {"commands": ["browsingContext.getTree"], "events": []}
    )
    tree = await execute_command(
        websocket, {"method": "browsingContext.getTree", "params": {}}
    )
    context = tree["contexts"][0]["context"]
    command = {
        "method": "goog:webmcp.invokeTool",
        "params": {"context": context, "tool": "unknown", "input": {}},
    }

    with pytest.raises(Exception) as exception_info:
        await execute_command(websocket, {**command})
    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": "Command 'goog:webmcp.invokeTool' is not allowed by the "
        f"session ACL for browsing context '{context}'.",
    }

    await request_access(
        websocket,
        {"commands": ["goog:webmcp.invokeTool"], "events": [], "context": context},
    )

    # The grant lets the command through, and the mapper rejects the tool.
    with pytest.raises(Exception) as exception_info:
        await execute_command(websocket, {**command})
    assert exception_info.value.args[0] == {
        "error": "invalid argument",
        "message": f"Tool 'unknown' not found in context {context}",
    }
