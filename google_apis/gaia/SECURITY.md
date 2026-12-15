# Security Model for Gaia Client Library (`/google_apis/gaia`)

This library implements Chromium's client protocol for Google Accounts (Gaia)
authentication, OAuth2 token exchange, token minting, and cookie-jar account
inspection. Network requests and credential flows execute in the Browser
process, while shared endpoint configuration in
[gaia_urls.h](/google_apis/gaia/gaia_urls.h) is also linked into Renderer
processes. Its core security invariant is that Google's authentication and OAuth
endpoints are trusted first-party services accessed over HTTPS, and responses
must be parsed without violating memory safety.

## Scope

This security model covers [/google_apis/gaia/](/google_apis/gaia/) and its
subdirectories (excluding unit tests and test support).

## Security Boundaries & Threat Model

### Process type & sandbox

Code in [/google_apis/gaia/](/google_apis/gaia/) is compiled into the
`google_apis` component target in [/google_apis/BUILD.gn](/google_apis/BUILD.gn)
and linked into multiple processes:

| Functionality | Process | Sandbox | Entry points |
| :--- | :--- | :--- | :--- |
| OAuth2 token fetchers, mint flows, and Gaia session calls ([gaia_auth_fetcher.h](/google_apis/gaia/gaia_auth_fetcher.h), [oauth2_mint_token_flow.h](/google_apis/gaia/oauth2_mint_token_flow.h), [oauth2_access_token_manager.h](/google_apis/gaia/oauth2_access_token_manager.h)) | Browser | None | Browser identity services in [/components/signin/](/components/signin/) and embedder sign-in flows |
| Endpoint origin and URL configuration ([gaia_urls.h](/google_apis/gaia/gaia_urls.h), [gaia_switches.h](/google_apis/gaia/gaia_switches.h)) | Browser and Renderer | None (Browser) / Renderer sandbox (Renderer) | Browser sign-in flows and Renderer origin checks (such as [google_accounts_private_api_util.h](/chrome/renderer/google_accounts_private_api_util.h)) |

The threat model assumes the **most privileged** host, the Browser process.

### Inputs

- **Trusted (first-party HTTPS backend):** JSON, HTTP headers, HTTP redirects,
  and binary protobuf responses from Google's Gaia and OAuth servers
  (`accounts.google.com`, `oauthaccountmanager.googleapis.com`,
  `www.googleapis.com`, and mTLS endpoints configured in
  [gaia_urls.h](/google_apis/gaia/gaia_urls.h)). Gaia and Google OAuth backends
  are trusted first-party services: attacks that require Gaia itself to behave
  maliciously (such as redirecting credentialed API endpoints cross-origin or
  emitting responses that production Gaia does not issue) are outside Chromium's
  client threat model, though malformed responses must still be handled without
  memory corruption.
- **Untrusted (caller parameters):** Downstream OAuth client IDs and scopes
  supplied by extensions to
  [oauth2_mint_token_flow.h](/google_apis/gaia/oauth2_mint_token_flow.h), and
  base64url-encoded remote consent strings passed to
  [gaia_auth_util.h](/google_apis/gaia/gaia_auth_util.h).

### Trust relationships

**Defends against a compromised Renderer:** Yes. This library exposes no
Renderer-to-Browser Mojo interfaces; OAuth2 token exchanges and Gaia API calls
execute in the Browser process using Browser-held credentials, while Renderer
callers only read Gaia endpoint URLs from
[gaia_urls.h](/google_apis/gaia/gaia_urls.h). Browser callers are responsible
for enforcing origin and permission checks before passing credentials or acting
on parsed responses (see
[/components/signin/SECURITY.md](/components/signin/SECURITY.md) and
[/chrome/browser/signin/SECURITY.md](/chrome/browser/signin/SECURITY.md)).

### Rule of Two

JSON responses in the Browser process are parsed using Chromium's memory-safe
Rust JSON parser ([json_reader.h](/base/json/json_reader.h)), and binary
`ListAccounts` and remote-consent payloads use lite protocol buffers
([list_accounts_response.proto](/google_apis/gaia/list_accounts_response.proto)
and
[oauth2_mint_token_consent_result.proto](/google_apis/gaia/oauth2_mint_token_consent_result.proto)),
which [/docs/security/rule-of-2.md](/docs/security/rule-of-2.md) permits for
structured deserialization.

## Security Boundaries & Non-Vulnerabilities

### Security boundaries

- `gaia::HasGaiaSchemeHostPort()` in
  [gaia_auth_util.h](/google_apis/gaia/gaia_auth_util.h) compares the full
  scheme, host, and port tuple against the configured Gaia origin and rejects
  opaque origins such as `about:blank` or `blob:` (whereas `gaia::HasGaiaHost()`
  intentionally compares only the host, ignoring scheme, port, and trailing
  dots, for conservative response-header hiding and stripping).

### Out of scope (non-vulnerabilities)

This section is **additive** to
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and [/docs/security/rules.md](/docs/security/rules.md). This list is not
exhaustive; behaviors not listed here are evaluated against those global
Chromium security policies.

- **Malicious or simulated Gaia / OAuth server behavior (including Gaia-originated redirects)**:
  - **Out of scope**: Reports that assume a compromised or malicious Gaia/OAuth
    endpoint—or simulate one via developer or testing flags (such as
    `--gaia-url`, `--lso-url`, `--oauth-account-manager-url`,
    `--google-apis-url`, or `--gaia-config` in
    [gaia_switches.h](/google_apis/gaia/gaia_switches.h), or
    `--host-resolver-rules` in
    [network_switches.h](/services/network/public/cpp/network_switches.h))—to
    issue cross-origin HTTP redirects on credentialed Gaia/OAuth API fetches
    (for example, token exchange, token revocation, OAuth multilogin, or
    re-auth), supply forged responses after such a redirect, omit production
    server-side cryptographic checks, or emit grants or headers that production
    Google servers do not issue. Because Gaia is trusted, Chrome does not treat
    Gaia itself redirecting its own API endpoints to an attacker origin as a
    vulnerability.
  - **In scope**: Vulnerabilities exploitable by an untrusted **non-Gaia**
    website or extension against production Gaia behavior without compromising
    or simulating Gaia itself (for example, an untrusted site steering a
    credentialed request to a non-Gaia origin or exfiltrating credentials), or
    memory-safety vulnerabilities when parsing malformed server responses.

## Design Justifications & Accepted Risks

These entries give design rationale with citations. A risk called accepted here
was accepted by the component owners.

### Default redirect following on Gaia and OAuth API fetches

Request helpers such as
[gaia_auth_fetcher.h](/google_apis/gaia/gaia_auth_fetcher.h) and
[oauth2_api_call_flow.h](/google_apis/gaia/oauth2_api_call_flow.h) use
`network::SimpleURLLoader`'s default redirect-following behavior (and
`GaiaAuthFetcher` dispatches completed responses based on the original request
URL) because endpoints such as `/Logout` legitimately follow redirects—including
to third-party SAML identity providers—without carrying secret POST bodies or
`Authorization` headers. While the network stack strips `Authorization` headers
on non-navigation cross-origin redirects, `google_apis/gaia` does not block all
cross-origin redirects or re-check the final URL on completion. Because
production credential-bearing Gaia and OAuth endpoints are trusted first-party
HTTPS services that do not redirect token exchanges, revocations, or multilogin
requests to untrusted origins, reports relying on Gaia itself (or a mock Gaia
server) to emit a cross-origin redirect on a credentialed API call are accepted
as low-priority defense-in-depth hardening rather than vulnerabilities. Any
redirect or credential-leakage attack exploitable by a non-Gaia website against
production Gaia remains in scope.
