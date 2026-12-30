# Copyright 2026 Google LLC.
# Copyright (c) Microsoft Corporation.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

# Tests for restricted sessions: with `"goog:sessionType": "restricted"`, a
# session starts without access grants and can run only the commands that its
# grants from `goog:session.requestAccess` allow.

import pytest
import pytest_asyncio
from test_helpers import AnyExtending, execute_command

RESTRICTED_SESSION = {"goog:sessionType": "restricted"}
GET_TREE_ACL = [{"commands": ["browsingContext.getTree"], "events": []}]


async def request_access(websocket, grants):
    return await execute_command(
        websocket,
        {"method": "goog:session.requestAccess", "params": {"grants": grants}},
    )


@pytest_asyncio.fixture(autouse=True)
async def initial_acl(request, websocket):
    # Runs before the `context_id` fixture so tests can seed required grants.
    acl = getattr(request, "param", None)
    if acl is not None:
        await request_access(websocket, acl)


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
async def test_acl_starts_empty(websocket):
    with pytest.raises(Exception) as exception_info:
        await execute_command(
            websocket, {"method": "browsingContext.getTree", "params": {}}
        )

    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": "Command 'browsingContext.getTree' is not allowed by the session ACL.",
    }


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
@pytest.mark.parametrize("initial_acl", [GET_TREE_ACL], indirect=True)
async def test_acl_granted_command_allowed(websocket):
    result = await execute_command(
        websocket, {"method": "browsingContext.getTree", "params": {}}
    )

    assert result == {"contexts": [AnyExtending({"url": "about:blank"})]}


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
@pytest.mark.parametrize("initial_acl", [GET_TREE_ACL], indirect=True)
async def test_acl_not_granted_command_rejected(websocket):
    with pytest.raises(Exception) as exception_info:
        await execute_command(
            websocket,
            {"method": "browsingContext.create", "params": {"type": "tab"}},
        )

    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": "Command 'browsingContext.create' is not allowed by the session ACL.",
    }


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
@pytest.mark.parametrize("initial_acl", [GET_TREE_ACL], indirect=True)
async def test_acl_not_granted_command_rejected_for_context(websocket, context_id):
    with pytest.raises(Exception) as exception_info:
        await execute_command(
            websocket,
            {
                "method": "browsingContext.navigate",
                "params": {
                    "context": context_id,
                    "url": "about:blank",
                    "wait": "complete",
                },
            },
        )

    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": f"Command 'browsingContext.navigate' is not allowed by the session ACL for browsing context '{context_id}'.",
    }


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
@pytest.mark.parametrize("initial_acl", [GET_TREE_ACL], indirect=True)
async def test_acl_checked_before_params_validation(websocket, context_id):
    with pytest.raises(Exception) as exception_info:
        # Invalid parameters: `url` is required.
        await execute_command(
            websocket,
            {"method": "browsingContext.navigate", "params": {"context": context_id}},
        )

    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": f"Command 'browsingContext.navigate' is not allowed by the session ACL for browsing context '{context_id}'.",
    }


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
@pytest.mark.parametrize("initial_acl", [GET_TREE_ACL], indirect=True)
async def test_acl_granted_command_allowed_for_context(websocket, context_id):
    await request_access(
        websocket,
        [
            {
                "commands": ["browsingContext.navigate"],
                "events": [],
                "context": context_id,
            }
        ],
    )
    result = await execute_command(
        websocket,
        {
            "method": "browsingContext.navigate",
            "params": {"context": context_id, "url": "about:blank", "wait": "complete"},
        },
    )

    assert result == AnyExtending({"url": "about:blank"})


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
@pytest.mark.parametrize(
    "command",
    [
        {"method": "browser.getUserContexts", "params": {}},
        {"method": "goog:cdp.sendCommand", "params": {"method": "Browser.getVersion"}},
        {"method": "script.getRealms", "params": {}},
    ],
)
async def test_acl_unsupported_command_rejected(websocket, command):
    with pytest.raises(Exception) as exception_info:
        await execute_command(websocket, command)

    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": f"Command '{command['method']}' is not supported in restricted sessions.",
    }


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
async def test_acl_session_status_allowed(websocket):
    status = await execute_command(
        websocket, {"method": "session.status", "params": {}}
    )

    assert status == AnyExtending({"ready": False, "message": "already connected"})


def make_script_command(method, target):
    if method == "script.callFunction":
        return {
            "method": "script.callFunction",
            "params": {
                "functionDeclaration": "() => [1 + 1, typeof window.PAGE_GLOBAL]",
                "target": target,
                "awaitPromise": False,
            },
        }
    return {
        "method": "script.evaluate",
        "params": {
            "expression": "[1 + 1, typeof window.PAGE_GLOBAL]",
            "target": target,
            "awaitPromise": False,
        },
    }


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
@pytest.mark.parametrize("initial_acl", [GET_TREE_ACL], indirect=True)
@pytest.mark.parametrize("method", ["script.callFunction", "script.evaluate"])
async def test_acl_not_granted_script_rejected_for_target_context(
    websocket, context_id, method
):
    with pytest.raises(Exception) as exception_info:
        await execute_command(
            websocket,
            make_script_command(method, {"context": context_id, "sandbox": "agent"}),
        )

    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": f"Command '{method}' is not allowed by the session ACL for browsing context '{context_id}'.",
    }


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
@pytest.mark.parametrize("initial_acl", [GET_TREE_ACL], indirect=True)
@pytest.mark.parametrize("method", ["script.callFunction", "script.evaluate"])
@pytest.mark.parametrize(
    "make_target",
    [
        lambda context_id: {"context": context_id},
        lambda context_id: {"context": context_id, "sandbox": ""},
    ],
    ids=["missing_sandbox", "empty_sandbox"],
)
async def test_acl_script_allowed_in_main_world(
    websocket, context_id, html, method, make_target
):
    await request_access(
        websocket,
        [
            {
                "commands": [
                    "browsingContext.navigate",
                    "script.callFunction",
                    "script.evaluate",
                ],
                "events": [],
                "context": context_id,
            }
        ],
    )
    url = html("<script>window.PAGE_GLOBAL = 'from_page';</script>")
    await execute_command(
        websocket,
        {
            "method": "browsingContext.navigate",
            "params": {"context": context_id, "url": url, "wait": "complete"},
        },
    )

    result = await execute_command(
        websocket, make_script_command(method, make_target(context_id))
    )

    assert result == AnyExtending(
        {
            "type": "success",
            "result": {
                "type": "array",
                "value": [
                    {"type": "number", "value": 2},
                    {"type": "string", "value": "string"},
                ],
            },
        }
    )


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
@pytest.mark.parametrize("initial_acl", [GET_TREE_ACL], indirect=True)
@pytest.mark.parametrize("method", ["script.callFunction", "script.evaluate"])
async def test_acl_script_allowed_in_sandbox(websocket, context_id, html, method):
    await request_access(
        websocket,
        [
            {
                "commands": [
                    "browsingContext.navigate",
                    "script.callFunction",
                    "script.evaluate",
                ],
                "events": [],
                "context": context_id,
            }
        ],
    )
    url = html("<script>window.PAGE_GLOBAL = 'from_page';</script>")
    await execute_command(
        websocket,
        {
            "method": "browsingContext.navigate",
            "params": {"context": context_id, "url": url, "wait": "complete"},
        },
    )

    result = await execute_command(
        websocket,
        make_script_command(method, {"context": context_id, "sandbox": "agent"}),
    )

    assert result == AnyExtending(
        {
            "type": "success",
            "result": {
                "type": "array",
                "value": [
                    {"type": "number", "value": 2},
                    {"type": "string", "value": "undefined"},
                ],
            },
        }
    )


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
@pytest.mark.parametrize("initial_acl", [GET_TREE_ACL], indirect=True)
async def test_acl_traverse_history_allowed_when_granted(websocket, context_id, html):
    traverse_command = {
        "method": "browsingContext.traverseHistory",
        "params": {"context": context_id, "delta": -1},
    }
    with pytest.raises(Exception) as exception_info:
        await execute_command(websocket, traverse_command)
    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": f"Command 'browsingContext.traverseHistory' is not allowed by the session ACL for browsing context '{context_id}'.",
    }

    await request_access(
        websocket,
        [
            {
                "commands": [
                    "browsingContext.navigate",
                    "browsingContext.traverseHistory",
                ],
                "events": [],
                "context": context_id,
            }
        ],
    )
    first_url = html("first")
    second_url = html("second")
    await execute_command(
        websocket,
        {
            "method": "browsingContext.navigate",
            "params": {"context": context_id, "url": first_url, "wait": "complete"},
        },
    )
    await execute_command(
        websocket,
        {
            "method": "browsingContext.navigate",
            "params": {"context": context_id, "url": second_url, "wait": "complete"},
        },
    )

    assert await execute_command(websocket, traverse_command) == {}


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
@pytest.mark.parametrize("initial_acl", [GET_TREE_ACL], indirect=True)
async def test_acl_release_actions_allowed_when_granted(websocket, context_id):
    release_command = {
        "method": "input.releaseActions",
        "params": {"context": context_id},
    }
    with pytest.raises(Exception) as exception_info:
        await execute_command(websocket, release_command)
    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": f"Command 'input.releaseActions' is not allowed by the session ACL for browsing context '{context_id}'.",
    }

    await request_access(
        websocket,
        [{"commands": ["input.releaseActions"], "events": [], "context": context_id}],
    )

    assert await execute_command(websocket, release_command) == {}


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
@pytest.mark.parametrize("initial_acl", [GET_TREE_ACL], indirect=True)
async def test_acl_get_accessibility_tree_allowed_when_granted(websocket, context_id):
    get_accessibility_tree_command = {
        "method": "goog:browsingContext.getAccessibilityTree",
        "params": {"context": context_id},
    }
    with pytest.raises(Exception) as exception_info:
        await execute_command(websocket, get_accessibility_tree_command)
    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": f"Command 'goog:browsingContext.getAccessibilityTree' is not allowed by the session ACL for browsing context '{context_id}'.",
    }

    await request_access(
        websocket,
        [
            {
                "commands": ["goog:browsingContext.getAccessibilityTree"],
                "events": [],
                "context": context_id,
            }
        ],
    )

    assert await execute_command(websocket, get_accessibility_tree_command) == {
        "root": AnyExtending({"role": "RootWebArea"})
    }


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
@pytest.mark.parametrize("initial_acl", [GET_TREE_ACL], indirect=True)
@pytest.mark.parametrize("method", ["script.callFunction", "script.evaluate"])
async def test_acl_script_sandbox_world_read_only(websocket, context_id, method):
    await request_access(
        websocket,
        [
            {
                "commands": [method],
                "events": [],
                "context": context_id,
            }
        ],
    )

    # Without `goog:useSandboxWorld: True`, write access is required.
    with pytest.raises(Exception) as exception_info:
        await execute_command(
            websocket,
            make_script_command(method, {"context": context_id, "sandbox": "agent"}),
        )
    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": f"Command '{method}' without 'goog:useSandboxWorld': true requires write access for browsing context '{context_id}'.",
    }

    # With `goog:useSandboxWorld: True`, read access is enough and runs in a
    # Blink SandboxWorld (no Blink WebIDL globals like `fetch`, read-only
    # `document`).
    expr = "[typeof fetch, typeof document.querySelector]"
    command = (
        {
            "method": "script.callFunction",
            "params": {
                "functionDeclaration": f"() => {expr}",
                "target": {"context": context_id, "sandbox": "agent"},
                "awaitPromise": False,
                "goog:useSandboxWorld": True,
            },
        }
        if method == "script.callFunction"
        else {
            "method": "script.evaluate",
            "params": {
                "expression": expr,
                "target": {"context": context_id, "sandbox": "agent"},
                "awaitPromise": False,
                "goog:useSandboxWorld": True,
            },
        }
    )
    # With `goog:useSandboxWorld: True` and `userActivation: True`, write access
    # is still required.
    user_activation_command = {
        **command,
        "params": {**command["params"], "userActivation": True},
    }
    with pytest.raises(Exception) as exception_info:
        await execute_command(websocket, user_activation_command)
    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": f"Command '{method}' with 'userActivation': true requires write access for browsing context '{context_id}'.",
    }

    result = await execute_command(websocket, command)
    assert result == AnyExtending(
        {
            "type": "success",
            "result": {
                "type": "array",
                "value": [
                    {"type": "string", "value": "undefined"},
                    {"type": "string", "value": "function"},
                ],
            },
        }
    )

    # Granting write access allows `userActivation: True` with
    # `goog:useSandboxWorld: True`.
    await request_access(
        websocket,
        [
            {
                "commands": ["browsingContext.navigate"],
                "events": [],
                "context": context_id,
            }
        ],
    )
    result = await execute_command(websocket, user_activation_command)
    assert result == AnyExtending(
        {
            "type": "success",
            "result": {
                "type": "array",
                "value": [
                    {"type": "string", "value": "undefined"},
                    {"type": "string", "value": "function"},
                ],
            },
        }
    )


@pytest.mark.asyncio
async def test_unrestricted_session_ignores_use_sandbox_world(websocket, context_id):
    result = await execute_command(
        websocket,
        {
            "method": "script.evaluate",
            "params": {
                "expression": "typeof fetch",
                "target": {"context": context_id, "sandbox": "agent"},
                "awaitPromise": False,
                "goog:useSandboxWorld": True,
            },
        },
    )
    assert result == AnyExtending(
        {
            "type": "success",
            "result": {"type": "string", "value": "function"},
        }
    )


@pytest.mark.asyncio
async def test_no_acl_all_commands_allowed(websocket):
    result = await execute_command(
        websocket, {"method": "browser.getUserContexts", "params": {}}
    )

    assert result == {"userContexts": [{"userContext": "default"}]}
