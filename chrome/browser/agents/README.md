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
accepts either an `http(s)` URL or an extension-relative page path, and takes
precedence over top-level `"homepage_url"` and `"options_page"` for the agent's
website URL. Note that enabling `ChromeDriverExtensionApi` currently shows the
startup unsupported-flag warning infobar until restricted-mode ACL enforcement
is complete.

To also isolate an agent's HTTPS website from other extensions, pass
`--enable-features=AgentsPwcPanes`. New docked and hidden panes that show it are
then hosted in a `pwc::PrivilegedWebContents` (see `//chrome/browser/pwc`). For
now, they can't move to a tab or floating window, navigate to another origin
(for example, to sign in), or use permissions such as the microphone. Existing
tabs, tab panes and floating panes aren't isolated, even if they are docked
later. For local development, this also works with an `http://localhost` website
if the extension is loaded unpacked.
