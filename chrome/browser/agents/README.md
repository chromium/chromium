# Agents (`//chrome/browser/agents`)

Browser-side scaffolding for agents in Chrome, gated behind
`features::kAgents` (`chrome://flags/#agents`).

- `Agent` (`agent.h`): Represents a single extension-backed agent: its icon,
  title, left-click website URL, conversations (`Agent::Conversation`,
  including active task and in-memory tab/origin permissions), and flyout menu
  shortcuts (`Agent::Shortcut`).
- `AgentPermissionsManager` (`agent_permissions_manager.h`): Tracks the
  WebDriver BiDi sessions of a single agent and the conversation each one is
  attached to, and evaluates their ACL requests.
- `AgentService` (`agent_service.h`): Profile-scoped `KeyedService` that tracks
  enabled extensions declaring the `agent` manifest key. It exposes one `Agent`
  and owns one `AgentPermissionsManager` per extension, and notifies observers
  when agents are added, removed, or updated.

## Trying it out

Agents come from extensions. Enable `chrome://flags/#agents` (which enables
both `Agents` and `ApiAgent` and works on any channel without needing
`--enable-experimental-extension-apis` or
`--enable-features=Agents,ApiAgent`), restart Chrome, and load an unpacked
Manifest V3 extension whose manifest declares `"agent": {}` (or
`"agent": {"homepage_url": "..."}`). The optional `"homepage_url"` field
accepts either an `http(s)` URL or an extension-relative page path, and takes
precedence over top-level `"homepage_url"` and `"options_page"` for the agent's
website URL.
