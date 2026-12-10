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
from test_helpers import ANY_UUID, AnyExtending, execute_command, get_tree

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
