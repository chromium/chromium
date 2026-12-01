# Blink DevTools Mojo Interfaces Security

`//third_party/blink/public/mojom/devtools/` defines cross-process DevTools Mojo interfaces and structs shared between the unsandboxed Browser process and sandboxed Renderer processes; Browser receivers defend against compromised web and worker renderers. It inherits [Mojo Security](/docs/security/mojo.md#Security), [Content Security Guidance](/content/SECURITY.md), the [CDP Security Framework](/third_party/blink/public/devtools_protocol/SECURITY.md), and [Security for Agents](/docs/security/security-for-agents.md).

## Security Boundaries

*   **Directional Mojo trust contract:** Browser receivers exposed to web/worker renderers (`DevToolsAgentHost`, `DevToolsSessionHost`, and inspector issue/console reporting) treat all incoming messages and `[UnlimitedSize]` shared-memory buffers as untrusted—copying shared memory into browser-owned memory before envelope/session validation and bounding stored per-page diagnostic issues without granting capabilities from renderer-supplied strings.
*   **Frontend host binding and trust propagation:** `DevToolsFrontendHost` binds only to verified top-level WebUI frames without untrusted opener chains (never exposed to web or `chrome-untrusted://` renderers) while distinguishing trusted local `devtools://` frontends from untrusted remote `devtools://` and `chrome://tracing` frames, and `AttachDevToolsSession()` accurately propagates client trust to the renderer.

## Local Non-Bugs

*   **Unreachable frontend bindings and spoofed self-target diagnostics:** Reports assuming an arbitrary web or `chrome-untrusted://` renderer holds a `DevToolsFrontendHost` endpoint without demonstrating a binding path, or spoofing diagnostic issue/console strings for the renderer's own page without UXSS in `devtools://`, Browser memory corruption, or cross-origin leaks.
