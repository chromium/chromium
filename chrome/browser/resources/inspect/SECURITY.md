# Inspect WebUI Frontend Security

`//chrome/browser/resources/inspect/` implements the HTML, CSS, and JavaScript frontend rendered in the isolated privileged `chrome://inspect` WebUI Renderer process. It defends against compromised web renderers and remote USB/TCP devices supplying target metadata, and inherits the [CDP Security Framework](/third_party/blink/public/devtools_protocol/SECURITY.md) and [Security for Agents](/docs/security/security-for-agents.md).

## Security Boundaries

*   **Inert DOM rendering of untrusted target metadata:** User actions send target-management and debugging-configuration commands to the Browser process, while Browser-pushed untrusted target and device metadata must render exclusively through inert DOM sinks (`.textContent`, numeric layout styles, and `chrome://favicon2/`) so crafted target metadata or URL parameters/fragments cannot achieve DOM XSS in `chrome://inspect`.

## Local Non-Bugs

*   **Visual metadata spoofing and client-side input helpers:** Misleading target display strings or out-of-range WebView preview geometry causing visual truncation without script execution, and client-side dialog format checks (authoritative validation is enforced in the Browser process).
