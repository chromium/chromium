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

import pytest
from test_helpers import (
    ANY_UUID,
    AnyExtending,
    execute_command,
    get_tree,
    read_JSON_message,
    send_JSON_command,
    subscribe,
    wait_for_event,
)

RESTRICTED_SESSION = {"goog:sessionType": "restricted"}
REASON = "Fill in the checkout form."
GET_TREE_GRANT = {"commands": ["browsingContext.getTree"], "events": []}


async def request_access(websocket, params):
    return await execute_command(
        websocket,
        {
            "method": "goog:session.requestAccess",
            "params": params,
        },
    )


async def revoke_access(websocket, params):
    return await execute_command(
        websocket,
        {
            "method": "goog:session.revokeAccess",
            "params": params,
        },
    )


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
async def test_access_grants_request_and_revoke_access(websocket):
    # A restricted session starts without grants, so request `getTree` before
    # querying the context.
    tree_grants = (await request_access(websocket, {"grants": [GET_TREE_GRANT]}))[
        "grants"
    ]
    # The result has the new grants with all their fields.
    assert tree_grants == [
        {
            "grant": ANY_UUID,
            "source": "agent",
            "reason": None,
            "commands": ["browsingContext.getTree"],
            "events": [],
            "context": None,
            "active": True,
        }
    ]
    tree = await get_tree(websocket)
    context_id = tree["contexts"][0]["context"]
    navigate_command = {
        "method": "browsingContext.navigate",
        "params": {"context": context_id, "url": "about:blank", "wait": "complete"},
    }
    with pytest.raises(Exception) as exception_info:
        await execute_command(websocket, navigate_command)
    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": f"Command 'browsingContext.navigate' is not allowed by the session ACL for browsing context '{context_id}'.",
    }

    # One request can add several grants, one per item, in order.
    navigate_grant, reload_grant = (
        await request_access(
            websocket,
            {
                "grants": [
                    {
                        "commands": ["browsingContext.navigate"],
                        "events": [],
                        "context": context_id,
                    },
                    {
                        "commands": ["browsingContext.reload"],
                        "events": [],
                        "context": context_id,
                    },
                ],
                "reason": REASON,
            },
        )
    )["grants"]
    assert (
        len({tree_grants[0]["grant"], navigate_grant["grant"], reload_grant["grant"]})
        == 3
    )
    assert await execute_command(websocket, navigate_command) == AnyExtending(
        {"url": "about:blank"}
    )

    # Revoking one grant keeps the others.
    assert await revoke_access(websocket, {"grants": [navigate_grant["grant"]]}) == {}
    with pytest.raises(Exception) as exception_info:
        await execute_command(websocket, navigate_command)
    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": f"Command 'browsingContext.navigate' is not allowed by the session ACL for browsing context '{context_id}'.",
    }
    assert await execute_command(
        websocket,
        {"method": "browsingContext.reload", "params": {"context": context_id}},
    ) == AnyExtending({"url": "about:blank"})


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
async def test_access_grants_invalid_item_fails_whole_request(websocket):
    with pytest.raises(Exception) as exception_info:
        await request_access(
            websocket,
            {
                "grants": [
                    GET_TREE_GRANT,
                    {"commands": ["network.addIntercept"], "events": []},
                ]
            },
        )
    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": "Command 'network.addIntercept' is not supported in restricted sessions.",
    }

    # The valid item is not granted either.
    with pytest.raises(Exception) as exception_info:
        await get_tree(websocket)
    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": "Command 'browsingContext.getTree' is not allowed by the session ACL.",
    }


@pytest.mark.asyncio
@pytest.mark.parametrize("capabilities", [RESTRICTED_SESSION], indirect=True)
@pytest.mark.parametrize(
    "method,params",
    [
        ("goog:session.requestAccess", {"grants": []}),
        ("goog:session.revokeAccess", {"grants": []}),
    ],
)
async def test_access_grants_malformed_params_are_invalid_argument(
    websocket, method, params
):
    with pytest.raises(Exception, match="invalid argument"):
        await execute_command(websocket, {"method": method, "params": params})


@pytest.mark.asyncio
async def test_access_grants_acl_handler_approval_and_refusal(
    create_mapper, context_id
):
    requests = []
    decision = {"approved": False, "reason": "No active task"}

    def acl_handler(navigables):
        requests.append(navigables)
        return decision

    mapper = await create_mapper(
        custom_capabilities=RESTRICTED_SESSION,
        restricted_mode=True,
        acl_handler=acl_handler,
    )

    # Non-navigable grants do not reach the embedder handler.
    await request_access(mapper, {"grants": [GET_TREE_GRANT]})
    assert requests == []

    # A refused navigable request fails with the embedder reason and adds no grants.
    nav_request = {
        "grants": [
            {
                "commands": ["browsingContext.navigate"],
                "events": [],
                "context": context_id,
            }
        ]
    }
    with pytest.raises(Exception) as exception_info:
        await request_access(mapper, nav_request)
    assert exception_info.value.args[0] == {
        "error": "unsupported operation",
        "message": "The access request was refused: No active task",
    }
    assert requests == [{context_id: "write"}]

    navigate_command = {
        "method": "browsingContext.navigate",
        "params": {"context": context_id, "url": "about:blank", "wait": "complete"},
    }
    with pytest.raises(Exception) as exception_info:
        await execute_command(mapper, navigate_command)
    assert exception_info.value.args[0]["error"] == "unsupported operation"

    # Approving the request grants access to the navigable.
    decision = {"approved": True}
    await request_access(mapper, nav_request)
    assert requests == [{context_id: "write"}, {context_id: "write"}]
    assert await execute_command(mapper, navigate_command) == AnyExtending(
        {"url": "about:blank"}
    )


@pytest.mark.asyncio
async def test_access_grants_acl_handler_notify_access_changed(
    websocket, create_mapper, context_id
):
    mapper = await create_mapper(
        custom_capabilities=RESTRICTED_SESSION,
        restricted_mode=True,
        acl_handler=lambda _navigables: {"approved": True},
    )

    tree_grant = (await request_access(mapper, {"grants": [GET_TREE_GRANT]}))[
        "grants"
    ][0]
    read_grant, _write_grant = (
        await request_access(
            mapper,
            {
                "grants": [
                    {
                        "commands": ["browsingContext.locateNodes"],
                        "events": ["log.entryAdded"],
                        "context": context_id,
                    },
                    {
                        "commands": ["browsingContext.navigate"],
                        "events": [],
                        "context": context_id,
                    },
                ]
            },
        )
    )["grants"]
    await subscribe(mapper, ["log.entryAdded"], [context_id])

    # Lowering to `read` removes the `write` grant and emits `goog:session.changed`.
    await mapper.notify_acl_changed(
        {context_id: "read"}, reason="User downgraded access"
    )
    event = await wait_for_event(mapper, "goog:session.changed")
    assert event == {
        "type": "event",
        "method": "goog:session.changed",
        "params": {
            "grants": [tree_grant, read_grant],
            "reason": "User downgraded access",
        },
    }

    with pytest.raises(Exception) as exception_info:
        await execute_command(
            mapper,
            {
                "method": "browsingContext.navigate",
                "params": {"context": context_id, "url": "about:blank"},
            },
        )
    assert exception_info.value.args[0]["error"] == "unsupported operation"

    # Read commands and events still work.
    await execute_command(
        mapper,
        {
            "method": "browsingContext.locateNodes",
            "params": {
                "context": context_id,
                "locator": {"type": "css", "value": "body"},
            },
        },
    )
    await execute_command(
        websocket,
        {
            "method": "script.evaluate",
            "params": {
                "expression": "console.log('allowed')",
                "target": {"context": context_id},
                "awaitPromise": True,
            },
        },
    )
    log_event = await wait_for_event(mapper, "log.entryAdded")
    assert log_event["params"]["text"] == "allowed"

    # Lowering to `none` removes the remaining navigable grant.
    await mapper.notify_acl_changed({context_id: "none"})
    event = await wait_for_event(mapper, "goog:session.changed")
    assert event == {
        "type": "event",
        "method": "goog:session.changed",
        "params": {"grants": [tree_grant]},
    }
    with pytest.raises(Exception) as exception_info:
        await execute_command(
            mapper,
            {
                "method": "browsingContext.locateNodes",
                "params": {
                    "context": context_id,
                    "locator": {"type": "css", "value": "body"},
                },
            },
        )
    assert exception_info.value.args[0]["error"] == "unsupported operation"

    # Events are no longer delivered once access is lowered to `none`.
    await execute_command(
        websocket,
        {
            "method": "script.evaluate",
            "params": {
                "expression": "console.log('revoked')",
                "target": {"context": context_id},
                "awaitPromise": True,
            },
        },
    )
    cmd_id = await send_JSON_command(
        mapper, {"method": "browsingContext.getTree", "params": {}}
    )
    response = await read_JSON_message(mapper)
    assert response["type"] == "success"
    assert response["id"] == cmd_id


@pytest.mark.asyncio
async def test_access_grants_closed_context_sends_session_changed(
    create_mapper, read_messages
):
    # ChromeDriver drops Mapper messages without `goog:channel`, so use an
    # in-tab Mapper. The primary session stays unrestricted, as `create_mapper`
    # needs CDP.
    mapper = await create_mapper(custom_capabilities=RESTRICTED_SESSION)
    # `create` opens the tab to close, and `getTree` backs `read_messages`.
    [null_context_grant] = (
        await request_access(
            mapper,
            {
                "grants": [
                    {
                        "commands": [
                            "browsingContext.create",
                            "browsingContext.getTree",
                        ],
                        "events": [],
                    }
                ]
            },
        )
    )["grants"]
    new_context_id = (
        await execute_command(
            mapper, {"method": "browsingContext.create", "params": {"type": "tab"}}
        )
    )["context"]
    # The tab's own grant lets it close and lets its `contextDestroyed` through.
    await request_access(
        mapper,
        {
            "grants": [
                {
                    "commands": ["browsingContext.close"],
                    "events": ["browsingContext.contextDestroyed"],
                    "context": new_context_id,
                }
            ]
        },
    )
    # Lets the test see `contextDestroyed` arrive before the ACL change.
    await subscribe(mapper, ["browsingContext.contextDestroyed"])

    # Sends without waiting, as `execute_command` drops the events before the
    # result.
    command_id = await send_JSON_command(
        mapper,
        {"method": "browsingContext.close", "params": {"context": new_context_id}},
    )

    # In arrival order, and with nothing else: the tab's event passes the ACL
    # first, then its grants go.
    messages = await read_messages(
        3, connection=mapper, check_no_other_messages=True, sort=False
    )
    assert messages == [
        AnyExtending(
            {
                "type": "event",
                "method": "browsingContext.contextDestroyed",
                "params": {"context": new_context_id},
            }
        ),
        # Only the grant without a navigable is left.
        {
            "type": "event",
            "method": "goog:session.changed",
            "params": {
                "grants": [null_context_grant],
                "reason": "The browsing context was closed.",
            },
        },
        AnyExtending({"id": command_id, "type": "success"}),
    ]
