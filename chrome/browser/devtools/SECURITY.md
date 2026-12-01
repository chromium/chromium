# Chrome Browser DevTools Security

`//chrome/browser/devtools/` implements Chrome's unsandboxed Browser-process DevTools embedder bindings, workspace helpers, remote-debugging orchestration, and Chrome-layer CDP handlers (`chrome.debugger` extension client hosts live in `//chrome/browser/extensions/api/debugger/`). It defends against compromised web renderers and inherits Chromium-wide and protocol-wide policies, severity rules, and reporting from [Security for Agents](/docs/security/security-for-agents.md) and the [CDP Security Framework](/third_party/blink/public/devtools_protocol/SECURITY.md).

## Security Boundaries

*   **Local vs. remote frontend trust:** Separates trusted local bundled `devtools://` frontends from untrusted remote `devtools://` frontends with opener-chain isolation and one-way trust downgrade, confining privileged host bindings, workspace access, local preference/flag controls, DevTools extension injection, and scoped backend AI/HTTP OAuth services to trusted local frontends.
*   **Workspace and file-save consent:** Gates local directory workspaces and file saves (`DevToolsFileHelper`) on explicit interactive user selection/confirmation, path-traversal sanitization, and sensitive-path checks, independent of CDP download capabilities.
*   **Untrusted client and remote-debugging gating:** Restricts untrusted CDP clients (such as `chrome.debugger` extensions) to an explicit domain allowlist with forwarded client-trust and file capabilities, and gates remote debugging on loopback binding, enterprise policy, non-default user data directories on desktop Windows/macOS/Linux, and per-connection user approval when enabled dynamically.

## Local Non-Bugs

*   **Source-map and debug-resource fetching (`LoadNetworkResource`):** Intentionally bypasses the inspected page's CSP, CORS, and Local Network Access checks to fetch source maps and debug symbols while confining response bodies exclusively to the `devtools://` frontend (and restricting `file://` loads to trusted local frontends unless developer CLI flags override it).
*   **User-approved developer controls and local CLI/policy overrides:** Reading or editing user-approved workspace folders, toggling local `chrome://flags` from bundled DevTools, and bypassing enterprise availability policies via local profile tampering or developer CLI switches.
