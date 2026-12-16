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
    AnyExtending,
    execute_command,
    goto_url,
    read_JSON_message,
    send_JSON_command,
    subscribe,
    wait_for_command,
    wait_for_event,
)

DISMISS = {"type": "dismiss"}


def accept(*paths):
    return {"type": "accept", "paths": [str(path) for path in paths]}


@pytest.fixture
def sample_files(tmp_path):
    file1 = tmp_path / "file1.txt"
    file1.write_text("Hello File 1", encoding="utf-8")
    file2 = tmp_path / "file2.txt"
    file2.write_text("Hello File 2", encoding="utf-8")
    subdir = tmp_path / "subdir"
    subdir.mkdir()
    nested = subdir / "nested.txt"
    nested.write_text("Nested Content", encoding="utf-8")
    return {
        "root": tmp_path,
        "file1": str(file1),
        "file2": str(file2),
        "subdir": str(subdir),
        "nested": str(nested),
    }


async def _set_file_dialog_behavior(
    websocket, file_dialog_behavior, *, user_contexts=None
):
    params = {"fileDialogBehavior": file_dialog_behavior}
    if user_contexts is not None:
        params["userContexts"] = user_contexts
    await execute_command(
        websocket,
        {
            "method": "browser.setFileDialogBehavior",
            "params": params,
        },
    )


async def _evaluate(websocket, context_id, expression, *, expect_event=False) -> dict:
    """Evaluates `expression` with user activation and awaits its promise."""
    command_id = await send_JSON_command(
        websocket,
        {
            "method": "script.evaluate",
            "params": {
                "expression": expression,
                "target": {"context": context_id},
                "awaitPromise": True,
                "userActivation": True,
            },
        },
    )
    if expect_event:
        # The event is emitted before the picker result is available.
        opened_event = await wait_for_event(websocket, "input.fileDialogOpened")
        assert opened_event == AnyExtending(
            {
                "type": "event",
                "method": "input.fileDialogOpened",
                "params": {
                    "context": context_id,
                    "multiple": False,
                    "userContext": "default",
                },
            }
        )
    return await wait_for_command(websocket, command_id)


async def _trigger_input_picker(
    websocket, context_id, html, attributes="", *, expect_event=False
) -> dict[str, object]:
    await goto_url(
        websocket,
        context_id,
        html(f"<input id=picker type=file {attributes} />"),
    )
    resp = await _evaluate(
        websocket,
        context_id,
        """new Promise((resolve) => {
            picker.addEventListener('change', () => {
                resolve({
                    event: 'change',
                    files: Array.from(picker.files, (f) => f.name).sort(),
                });
            });
            picker.addEventListener('cancel', () => {
                resolve({
                    event: 'cancel',
                    files: [],
                });
            });
            picker.showPicker();
        })""",
        expect_event=expect_event,
    )
    # BiDi serializes an object as a list of `[key, value]` pairs.
    result = dict(resp["result"]["value"])
    return {
        "event": result["event"]["value"],
        "files": [item["value"] for item in result["files"]["value"]],
    }


def _changed(*names):
    return {"event": "change", "files": list(names)}


CANCELLED = {"event": "cancel", "files": []}

READ_PICKED_FILE = """window.showOpenFilePicker().then(
    async ([handle]) => (await handle.getFile()).text()
)"""


@pytest.mark.asyncio
async def test_set_file_dialog_behavior_input_accept(
    websocket, context_id, create_context, user_context_id, html, sample_files
):
    await subscribe(websocket, ["input.fileDialogOpened"])

    await _set_file_dialog_behavior(websocket, accept(sample_files["file1"]))
    assert await _trigger_input_picker(
        websocket, context_id, html, expect_event=True
    ) == _changed("file1.txt")
    # The behavior stays configured.
    assert await _trigger_input_picker(websocket, context_id, html) == _changed(
        "file1.txt"
    )

    await _set_file_dialog_behavior(
        websocket, accept(sample_files["file1"], sample_files["file2"])
    )
    assert await _trigger_input_picker(
        websocket, context_id, html, attributes="multiple"
    ) == _changed("file1.txt", "file2.txt")
    # An input that takes a single file cannot take both paths.
    assert await _trigger_input_picker(websocket, context_id, html) == CANCELLED

    await _set_file_dialog_behavior(websocket, accept(sample_files["subdir"]))
    assert await _trigger_input_picker(
        websocket, context_id, html, attributes="webkitdirectory", expect_event=True
    ) == _changed("nested.txt")

    # Per-userContext behavior overrides the global config only for that user
    # context, and resetting it with `None` falls back to the global config.
    other_context_id = await create_context(user_context_id=user_context_id)
    await _set_file_dialog_behavior(websocket, accept(sample_files["file1"]))
    await _set_file_dialog_behavior(
        websocket,
        accept(sample_files["file2"]),
        user_contexts=[user_context_id],
    )
    assert await _trigger_input_picker(websocket, context_id, html) == _changed(
        "file1.txt"
    )
    assert await _trigger_input_picker(websocket, other_context_id, html) == _changed(
        "file2.txt"
    )

    await _set_file_dialog_behavior(websocket, DISMISS, user_contexts=[user_context_id])
    assert await _trigger_input_picker(websocket, context_id, html) == _changed(
        "file1.txt"
    )
    assert await _trigger_input_picker(websocket, other_context_id, html) == CANCELLED

    await _set_file_dialog_behavior(websocket, None, user_contexts=[user_context_id])
    assert await _trigger_input_picker(websocket, other_context_id, html) == _changed(
        "file1.txt"
    )


@pytest.mark.asyncio
async def test_set_file_dialog_behavior_input_dismiss_and_unselectable_paths(
    websocket, context_id, html, sample_files
):
    # Headless Chrome cancels a file dialog that nothing handles. So each case
    # starts from a behavior that selects a file for the same picker: the
    # picker is only cancelled if the behavior under test replaced it.
    dismissing_behaviors = [
        DISMISS,
        # The browser rejects paths that a file dialog can never return. The
        # mapper configures cancellation instead.
        accept("relative/file1.txt"),
        accept(sample_files["root"] / "subdir" / ".." / "file1.txt"),
    ]
    for behavior in dismissing_behaviors:
        await _set_file_dialog_behavior(websocket, accept(sample_files["file1"]))
        assert await _trigger_input_picker(websocket, context_id, html) == _changed(
            "file1.txt"
        ), behavior

        await _set_file_dialog_behavior(websocket, behavior)
        assert await _trigger_input_picker(websocket, context_id, html) == CANCELLED, (
            behavior
        )


@pytest.mark.asyncio
@pytest.mark.parametrize(
    "capabilities",
    [{"unhandledPromptBehavior": "dismiss"}],
    indirect=True,
)
async def test_set_file_dialog_behavior_overrides_unhandled_prompt_behavior(
    websocket, context_id, create_context, url_example, sample_files
):
    intercepted = AnyExtending(
        {
            "type": "exception",
            "exceptionDetails": {
                "text": "AbortError: Failed to execute 'showOpenFilePicker' on 'Window': Intercepted by Page.setInterceptFileChooserDialog()."
            },
        }
    )
    file1_content = {"type": "string", "value": "Hello File 1"}

    await subscribe(websocket, ["input.fileDialogOpened"])
    await goto_url(websocket, context_id, url_example)
    await _set_file_dialog_behavior(websocket, accept(sample_files["file1"]))
    selected = await _evaluate(
        websocket, context_id, READ_PICKED_FILE, expect_event=True
    )
    assert selected["result"] == file1_content

    # A tab that is opened while the behavior is configured gets it as well.
    new_context_id = await create_context()
    await goto_url(websocket, new_context_id, url_example)
    selected = await _evaluate(
        websocket, new_context_id, READ_PICKED_FILE, expect_event=True
    )
    assert selected["result"] == file1_content

    # After the reset, `unhandledPromptBehavior` applies again in both tabs.
    await _set_file_dialog_behavior(websocket, None)
    for context in [context_id, new_context_id]:
        dismissed = await _evaluate(
            websocket, context, "window.showOpenFilePicker()", expect_event=True
        )
        assert dismissed == intercepted, context


@pytest.mark.asyncio
async def test_set_file_dialog_behavior_file_system_access_pickers(
    websocket, context_id, url_example, sample_files
):
    await goto_url(websocket, context_id, url_example)

    save_target = sample_files["root"] / "overwrite.txt"
    save_target.write_text("Long initial content to overwrite", encoding="utf-8")

    await _set_file_dialog_behavior(websocket, accept(save_target))
    await _evaluate(
        websocket,
        context_id,
        """(async () => {
            const handle = await window.showSaveFilePicker();
            const writable = await handle.createWritable();
            await writable.write('Short');
            await writable.close();
        })()""",
    )
    assert save_target.read_text(encoding="utf-8") == "Short"

    await _set_file_dialog_behavior(websocket, accept(sample_files["subdir"]))
    dir_entries = await _evaluate(
        websocket,
        context_id,
        """(async () => {
            const dir = await window.showDirectoryPicker();
            const names = [];
            for await (const [name] of dir.entries()) {
                names.push(name);
            }
            return names.sort();
        })()""",
    )
    assert [v["value"] for v in dir_entries["result"]["value"]] == ["nested.txt"]


@pytest.mark.asyncio
async def test_set_file_dialog_behavior_errors(websocket):
    cases = [
        (
            {"fileDialogBehavior": None, "userContexts": ["unknown-user-context"]},
            "no such user context",
        ),
        (
            {"fileDialogBehavior": DISMISS, "userContexts": []},
            "invalid argument",
        ),
        ({"fileDialogBehavior": {"type": "accept", "paths": []}}, "invalid argument"),
    ]
    for params, error in cases:
        command_id = await send_JSON_command(
            websocket,
            {"method": "browser.setFileDialogBehavior", "params": params},
        )
        assert await read_JSON_message(websocket) == AnyExtending(
            {"id": command_id, "type": "error", "error": error}
        ), params
