# Browser Actuator Internals

This directory contains internal components and diagnostics for Browser
Actuator.

## `chrome://browser-actuator-internals` WebUI

Backend and WebUIController (`browser_actuator_internals_ui.*`,
`browser_actuator_internals_ui_mojo_impl.*`,
`task_ingress_internals_controller.*`) for
`chrome://browser-actuator-internals`.

### Access & Verification

Launch Chrome and navigate to `chrome://browser-actuator-internals` in a regular
(non-Incognito) profile:

```bash
--enable-features=BrowserActuator,BrowserActuatorInternals
```

To enable the Task Ingress Launcher against the configured backend endpoint,
also enable `BrowserActuatorTaskIngress` (the endpoint URL and path parameters
are configured on `kBrowserActuator` in
`components/browser_actuator/public/features.cc`):

```bash
--enable-features=BrowserActuator,BrowserActuatorInternals,BrowserActuatorTaskIngress
```

#### Offline Fake Client

Exercises the Task Ingress Launcher end-to-end without a server or transport
connection using `ScriptedBrowserActuatorTaskClient` (compiled when the
`enable_browser_actuator_fake_task_client` GN arg is true, which defaults to
`!is_official_build`):

```bash
--enable-features=BrowserActuator,BrowserActuatorInternals \
--browser-actuator-fake-task-client=success
```

Supported `--browser-actuator-fake-task-client=<scenario>` values:

-   `success`: starts, posts three worklog steps, and completes with
    `Succeeded`.
-   `failure`: starts, posts one worklog step, and completes with `Failed`.
-   `server-cancelled`: starts, posts one worklog step, and completes with
    `Cancelled`.
-   `start-failed`: fails immediately before `OnTaskStarted()`.
-   `session-dropped`: starts, posts one worklog step, and drops with an error.
-   `long-running`: posts 30 worklog steps before succeeding.
-   `hangs`: starts and posts one worklog step without completing (stays active
    until cancelled or the idle timeout fires).

### Using the page

-   Not available in Incognito / off-the-record profiles.
-   **Task Ingress Launcher**:
    -   When `BrowserActuatorTaskIngress` (or the
        `--browser-actuator-fake-task-client` switch) is active, the launcher
        form lets you pick a **Use Case** (`Auto Password Change`), **Execution
        Mode** (`Default (Unspecified)`, `Headed`, `Headless`), **Change
        Password URL** (HTTPS required), and **Domain**.
    -   Clicking **Start Task** initiates a session via
        `AgentBrowserService::CreateTaskClient()` and streams live status badge
        transitions (`Idle`, `Starting`, `Running`, `Succeeded`, `Failed`,
        `Cancelled`), ordered **Worklog** steps, and diagnostic error messages.
    -   Clicking **Cancel Task** requests cancellation of an active task.
    -   Client-initiated starts and session history automatically refresh
        whenever task ingress state changes arrive, or when clicking **Refresh
        Sessions**.
-   **Client-Initiated Starts**:
    -   Backed by `ClientSessionStartRecorder`
        (`BrowserActuatorInternalsUI.GetClientSessionStarts`), showing a
        bounded FIFO history (up to 32 attempts, newest first) of pre-graduation
        client-initiated `seq=1` starts separately from stream-registered
        sessions.
    -   Each card displays its `session_id`, status (`Pending`, `Graduated`, or
        `Aborted`), HTTP response status (or error code), created and completed
        wall times, and collapsible pre-graduation upstream events (`seq=1` and
        any unregistered cleanup `CloseSession` message).
-   **Session History & Transport Diagnostics**:
    -   **Session History** (`SessionStreamRecorderFactory`) covers
        stream-registered sessions from the moment they are registered on the
        stream. Each downstream message is recorded before the upstream replies
        it triggers.
    -   Known payload protos (including task ingress upstream/downstream
        payloads) are unpacked into structured JSON inside
        `proto_payload.value`, falling back to raw Base64 when a payload cannot
        be decoded.
    -   Each session is displayed as a card showing its `session_id`, status
        (`Active` or `Closed`), start and end wall times, lifetime
        downstream/upstream message counts, and total events.
    -   Recorded events are wrapped in a collapsible details element
        (`Events (N)` or `Events (showing N of M)`), closed by default. Each
        event row displays its timestamp, direction (`Downstream` or
        `Upstream`), payload types, status, and message text.
    -   Messages longer than 80 characters are collapsible with an 80-character
        preview; messages truncated by the backend show a `(truncated at 8 KB)`
        marker.
    -   The **Export JSON** and **Copy JSON** buttons in the header fetch the
        full, uncapped session history from the backend
        (`BrowserActuatorInternalsUI.ExportSessionHistory`) and either download
        it as a `.json` file or copy it to the clipboard.
    -   The **Show actor task UI** and **Hide actor task UI** buttons in the
        header show and hide the actor task UI in the window that hosts the
        page. They are shown only on desktop, for regular profiles, when
        `kActorTaskUi` is enabled.

### Running Automated Tests

```bash
# Build the test binaries
autoninja -C out/Default components_unittests unit_tests browser_tests

# Browser tests (verifies page load, LitElement DOM, Mojo wiring, and Task Ingress E2E flows)
out/Default/browser_tests --gtest_filter="BrowserActuatorInternalsUIBrowserTest*.*:BrowserActuatorInternalsAppBrowserTest.*"

# Backend unit tests (verifies Mojo interface implementation and config)
out/Default/unit_tests --gtest_filter="BrowserActuatorInternals*"

# Component unit tests (verifies typemap traits, task ingress payload decoding, and stream session recording)
out/Default/components_unittests --gtest_filter="BrowserActuatorInternalsMojomTraitsTest.*:TaskIngressTransportHandler*:SessionStreamRecorder*:ClientSessionStartRecorderTest.*"
```
