# Agents (`//chrome/browser/agents`)

Browser-side scaffolding for agents in Chrome, gated behind
`features::kAgents` (`chrome://flags/#agents`).

- `Agent` (`agent.h`): Represents a single extension-backed agent: its icon,
  title, homepage URL, conversations (`Agent::Conversation`,
  including active task and in-memory tab/origin permissions), and flyout menu
  shortcuts (`Agent::Shortcut`).
- `AgentPermissionsManager` (`agent_permissions_manager.h`): Tracks the
  WebDriver BiDi sessions of a single agent and the conversation each one is
  attached to, and answers their ACL requests from the permissions of the
  active task.
- `AgentService` (`agent_service.h`): Profile-scoped `KeyedService` that tracks
  enabled extensions declaring the `agent` manifest key. It exposes one `Agent`
  and owns one `AgentPermissionsManager` per extension, and notifies observers
  when agents are added, removed, or updated.

## Trying it out

Agents come from extensions. Enable `chrome://flags/#agents` (which enables
`Agents`, `AgentsPermissionElement`, `ApiAgent`, `ChromeDriverExtensionApi`,
and `FeaturedAgentExtensionSearch`, allowing agent extensions to use
`chrome.agent`, `<chrome-agent-permission>` on desktop, `chrome.driver`, and
`@`-discovery in the omnibox on any channel without command-line flags; on
desktop, select "Enabled (without inline permission element)" to omit
`AgentsPermissionElement`), restart Chrome, and install a Manifest V3 extension from
the Chrome Web Store or load one unpacked whose manifest declares `"agent": {}`
(or `"agent": {"homepage_url": "..."}`). The optional `"homepage_url"` field
accepts either an `https` URL (or `http` on localhost, for unpacked extensions)
or an extension-relative page path, and takes precedence over `"options_page"`
for the agent's website URL. The top-level `"homepage_url"` is not used. Note
that enabling `ChromeDriverExtensionApi` currently shows the
startup unsupported-flag warning infobar until restricted-mode ACL enforcement
is complete.

To also isolate an agent's HTTPS website from other extensions, pass
`--enable-features=AgentsPwcPanes`. New panes that show it are then hosted in a
`pwc::PrivilegedWebContents` (see `//chrome/browser/pwc`). For now, they can't
navigate to another origin (for example, to sign in), or use permissions such as
the microphone. Existing tabs aren't isolated, even if they are docked later.
For local development, this also works with an `http://localhost` website if the
extension is loaded unpacked.

The main frame of an isolated pane acts on behalf of the extension. It can use
`runtime.connect()`, `runtime.sendMessage()` and `runtime.id`, but it can't
message other extensions. Its messages arrive in `runtime.onMessage` and
`runtime.onConnect`, not in `runtime.onMessageExternal` and
`runtime.onConnectExternal`. Extensions should check `sender.origin` before
trusting them. Websites should check `runtime.id`, or pass the extension's ID,
before sending anything sensitive.

## Side panel focus contract

Focusing a side panel's prompt input is a two-step contract rather than a
browser-defined DOM element ID:

1. **Chrome** requests focus for the panel's `WebView` (and therefore its
   `WebContents`) via `views::FocusManager`. For `cobrowse` panes,
   `chrome.agent.panes.createPane()`, `createPaneFromTab()`, and `bindToTabs()`
   check the target window's active tab after any source-tab detach: if that tab
   is among the targets, Chrome requests pane focus or, when the target window
   is inactive, stores focus on the panel's `WebView` without activating the
   window. Rebinding the same ordered, deduplicated targets including the active
   tab requests focus again unless an animated user close is in progress (in
   which case the close completes). Passive tab switches, conversation metadata
   updates, and `bindToTabs()` calls that only add or remove background tabs on
   an already-displayed pane do not request pane focus. An extension panel
   opened through `chrome.sidePanel` (such as `chrome.sidePanel.open()` or
   toolbar-button / `openPanelOnActionClick` toggles) follows normal side-panel
   focus handling (it does not defer focus on inactive windows and can activate
   the target window).
2. **The page in the panel** focuses its own prompt control using standard web
   APIs. When a pane loads after focus was already granted (for example,
   `createPane()`), the `window` `focus` event does not fire on initial load,
   so use `autofocus` or check `document.hasFocus()` on startup. When an
   already-loaded pane regains focus (for example, re-docking from `hidden`,
   `tab`, or `pip`), handle `window`'s `focus` event and guard against moving
   focus away from a non-chat view, an open overlay, or a control already
   focused via keyboard traversal (`document.activeElement` other than `null`,
   `document.body`, or `document.documentElement`).
