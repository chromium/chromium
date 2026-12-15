# Agent Provider (`//chrome/browser/agent_provider`)

Temporary, experimental flag-gated service backing the `chrome.agentProvider`
extension API (`extensions_features::kApiAgentProvider`,
`chrome://flags/#agent-provider`). The plan is to fold this namespace into
`chrome.agent` (`//chrome/browser/agents`; see b/594010661).

`AgentProviderService` (`agent_provider_service.h`) enumerates enabled MV3
extensions declaring the `"agentProvider"` permission, tracks active delegated
tasks, and notifies `AgentProviderAPI` observers when prompts are dispatched.
