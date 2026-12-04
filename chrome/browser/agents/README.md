# Agents (`//chrome/browser/agents`)

Browser-side scaffolding for agents in Chrome, gated behind
`features::kAgents` (`chrome://flags/#agents`).

- `Agent` (`agent.h`): Represents a single extension-backed agent: its icon,
  title, left-click website URL, conversations (`Agent::Conversation`), and
  flyout menu shortcuts (`Agent::Shortcut`).
- `AgentPermissionsManager` (`agent_permissions_manager.h`): Tracks the
  WebDriver BiDi sessions of a single agent and evaluates their ACL requests.
- `AgentService` (`agent_service.h`): Profile-scoped `KeyedService` that owns
  the list of agents.
