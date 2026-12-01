# DevTools WebUI Security

`//chrome/browser/ui/webui/devtools/` implements the unsandboxed Browser-process `devtools://` WebUI controller and data source. It does not talk to inspected web renderers directly (and treats the bundled `devtools://` frontend renderer as trusted per [Compromised Renderers](/docs/security/compromised-renderers.md), while isolating untrusted remote `devtools://devtools-remote/*` frontends from privileged local host bindings). It inherits [Browser UI Security Guidance](/chrome/browser/ui/SECURITY.md), the [CDP Security Framework](/third_party/blink/public/devtools_protocol/SECURITY.md), and [Security for Agents](/docs/security/security-for-agents.md).

## Security Boundaries

*   **Local vs. remote frontend trust split:** Serves packaged bundled frontends (`devtools://devtools/bundled/*`) as trusted local frontends while isolating network-proxied remote frontends (`devtools://devtools-remote/*`) as untrusted so remote frontend code never receives privileged local host bindings.
*   **Scheme isolation and remote proxy pinning:** Restricts `devtools://` loading to dedicated WebUI processes unreachable from web or `chrome-untrusted://` renderers, suppresses generic `chrome.send` bindings, and pins remote frontend fetches to `https://chrome-devtools-frontend.appspot.com` without user credentials.

## Local Non-Bugs

*   **Developer CLI overrides and policy-disabled 404s:** Loading custom local or HTTP(S) frontend assets when launched with `--custom-devtools-frontend`, or skipping data-source registration / returning 404 when DevTools is disallowed by policy.
