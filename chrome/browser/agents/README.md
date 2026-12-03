# Agents (`//chrome/browser/agents`)

Browser-side scaffolding for agents in Chrome, gated behind
`features::kAgents` (`chrome://flags/#agents`).

- `Agent` (`agent.h`): Represents a single agent.
- `AgentService` (`agent_service.h`): Profile-scoped `KeyedService` for agents.
