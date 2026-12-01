# Inspect WebUI Security

`//chrome/browser/ui/webui/inspect/` implements the unsandboxed Browser-process controller (`InspectUI`) backing the desktop `chrome://inspect` WebUI (frontend resources live in `//chrome/browser/resources/inspect/`). It defends against compromised web renderers and inherits [Browser UI Security Guidance](/chrome/browser/ui/SECURITY.md), the [CDP Security Framework](/third_party/blink/public/devtools_protocol/SECURITY.md), and [Security for Agents](/docs/security/security-for-agents.md).

## Security Boundaries

*   **Privileged WebUI isolation and remote-debugging gating:** `InspectUI` exposes target-control, port-forwarding, and remote-debugging configuration only to `chrome://inspect`, suppresses ADB target discovery in Off-the-Record profiles, and gates incoming remote debugging activation on enterprise policy plus per-connection user approval.
*   **Custom frontend URL restriction and opaque metadata forwarding:** Restricts custom browser-inspector URLs to trusted schemes (`chrome://`, `devtools://`) or `localhost`, and forwards untrusted local or USB/TCP target metadata opaquely without interpreting it as HTML or privileged URLs in the Browser process.

## Local Non-Bugs

*   **Explicit local user opt-ins and spoofed target labels:** Actions after a local user enables remote debugging (and approves incoming connections), configures port forwarding or TCP discovery, inspects or pauses a target, or launches `UiDevToolsServer` from `chrome://inspect`, as well as compromised renderers or remote devices reporting misleading target display strings without UXSS or Browser memory corruption.
