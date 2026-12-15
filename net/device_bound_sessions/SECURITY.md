# Security Model for Device Bound Session Credentials (DBSC)

## Scope

This policy applies to code in `//net/device_bound_sessions/` and
`//net/device_bound_sessions/proto/`.

It does not apply to unit tests, performance tests, mocks, or test utilities
(`*_unittest.cc`, `*_perftest.cc`, `mock_*.{h,cc}`, `test_support.{h,cc}`), nor
to the deprecated legacy browser-process DBSC implementation in
`//chrome/browser/signin/bound_session_credentials/` (some shared utilities in
that directory, such as `unexportable_key_service_factory.{h,cc}`, will remain
for `//net` DBSC).

The following adjacent Mojo interfaces are listed for integration context (they
live outside `//net/device_bound_sessions/` and are not directly governed by
this file, though they share the trust boundaries below), alongside Browser-side
wiring in `//content/browser/` and embedder glue code in `//chrome/browser/`:

- `//services/network/public/mojom/device_bound_sessions.mojom`
  (`//services/network/device_bound_session_manager.{h,cc}`)
- `//services/network/public/mojom/restricted_device_bound_sessions.mojom`
  (`//services/network/restricted_device_bound_session_manager_impl.{h,cc}`)

## Security Boundaries & Threat Model

DBSC binds web sessions (and their short-lived bound cookies) to an
unexportable cryptographic key on the user's device, preventing stolen bound
cookies from being renewed on another machine once they expire.

### Process Type & Sandbox

Runs in the **Network Service** process (`//net`). See
[Unsandboxed Processes by Platform](https://chromium.googlesource.com/chromium/src/+/main/docs/security/process-sandboxes-by-platform.md)
for Network Service sandboxing status by platform.

Cryptographic key generation, wrapping, attestation, and signing are delegated
to `unexportable_keys::UnexportableKeyService`, which runs in the Browser
process and is accessed from the Network Service over Mojo. DBSC persists only
wrapped key blobs in its local store; raw private keys never leave
hardware-backed storage (such as the TPM or Secure Enclave). The legacy
in-process fallback in
`//net/device_bound_sessions/unexportable_key_service_factory.{h,cc}` (used when
an embedder omits a Browser-process key service) is deprecated.

### Inputs

- **Untrusted:** All network-supplied inputs (including HTTP response headers
  such as `Secure-Session-Registration`, `Secure-Session-Challenge`, and
  `Secure-Session-GenerateKey`, session instruction JSON payloads,
  `/.well-known/device-bound-sessions` JSON responses, HTTP redirect targets,
  and request attributes derived from untrusted web content), as well as Mojo
  calls from Renderer processes over
  `network.mojom.RestrictedDeviceBoundSessionManager`.
- **Trusted:** Persisted session state loaded from the profile's local SQLite
  `SessionStore`, responses from `UnexportableKeyService`, and calls or context
  (such as bound Document `url::Origin` and `net::IsolationInfo`) supplied by
  the Browser process.

### Trust Relationships & Compromised Renderer Assumption

- **Defends against a compromised Renderer:** **Yes.**
  - Renderers cannot invoke `SessionService` or `DeviceBoundSessionManager` and
    never receive unexportable signing keys.
  - DBSC validates protocol headers and session state inside the Network Service
    using network- and browser-verified origins and isolation contexts.
  - The renderer-facing `RestrictedDeviceBoundSessionManager` interface exposes
    only a minimal read-only projection (`session_id`, `refresh_url`,
    `creation_time`) of sessions visible to the Document's browser-verified
    origin (no keys, credentials, scope rules, or refresh initiators).
- **Trusts:** The Browser process, `UnexportableKeyService`, and the local
  Network Service process itself. Inside `//net/device_bound_sessions/`, an
  already-compromised Network Service is outside DBSC's security boundary;
  however, Browser-process Mojo receivers handling Network Service input (such
  as `UnexportableKeyServiceProxyImpl`) must still validate untrusted IPCs to
  prevent Network-Service-to-Browser sandbox escapes.

### Mojo IPC & Origin Validation

DBSC defines Mojo interfaces in `//services/network/`, enforcing two distinct
trust boundaries:

- **`network.mojom.DeviceBoundSessionManager`:** Restricted to the Browser
  process via `[RequireContext=sandbox.mojom.Context.kBrowser]` on the interface
  and `[AllowedContext=sandbox.mojom.Context.kBrowser]` on
  `NetworkContext::GetDeviceBoundSessionManager()`; unreachable from renderers.
- **`network.mojom.RestrictedDeviceBoundSessionManager`:** Bound 1:1 to a
  Document by the Browser process broker, which gates binding on feature
  availability and eligible non-sandboxed frame contexts (terminating
  unauthorized renderers with a bad message) and supplies the Document's
  `url::Origin` and `net::IsolationInfo` (renderers cannot supply their own).
  The Network Service enforces that the bound context matches a non-opaque,
  potentially trustworthy, non-nonced first-party frame origin, and gates every
  query and registration push on full cookie access and origin visibility.

### Rule of Two

Under Chromium's
[Rule of Two](https://chromium.googlesource.com/chromium/src/+/main/docs/security/rule-of-2.md),
DBSC parses untrusted HTTP structured headers (`net::structured_headers`) and
JSON payloads (`base::JSONReader`) in memory-safe Rust. URL and origin handling
uses `GURL` and `url::Origin` (permitted exceptions in the Rule of Two
guidelines), and remaining C++ processing of parsed values runs in the Network
Service process alongside the rest of `//net`. On platforms where the Network
Service is unsandboxed, this is an accepted trade-off shared with `//net`, and
memory safety remains in scope.

## Security Boundaries & Explicit Non-Bugs

### Component-Specific Security Boundaries

- **Serving-Origin Authority:** Session scope, bound-cookie domains, and
  subdomain `.well-known` authorizations are validated against the **serving
  URL** (the final URL after redirects that returned the session instructions),
  not the initial URL that emitted `Secure-Session-Registration`.
- **Registration & Refresh Scope Pinning:** Neither a registration nor a refresh
  response can bind or move a session to a different schemeful site than its
  endpoint (`SessionError::kCrossSiteRegistrationSessionConfig`,
  `SessionError::kCrossSiteRefreshSessionConfig`), and widening a subdomain
  session to `include_site: true` requires passing the apex `.well-known`
  authorization check.
- **Federated Key Sharing:** Federated registration reuses an Identity
  Provider's signing key only after verifying that the referenced provider
  session matches the provider origin and key thumbprint, confirming mutual
  `/.well-known/device-bound-sessions` consent, and blocking all redirects on
  the federated registration request (`ShouldFollowFederatedRedirect`).
- **DBSC-SSO Pre-Provisioned Keys:** On a `401` response with
  `Secure-Session-GenerateKey`, DBSC generates and certifies a Relying Party
  key only for an eligible IdP session with cookie access on the target origin
  and charges the IdP's signing quota up front. Pre-provisioned keys are tracked
  in memory only (never in the session store), are indexed by target origin and
  browser-computed key thumbprint, re-check cookie access when claimed, and are
  lazily deleted on expiration or deleted when either party's site data is
  cleared.
- **Parity with Standard `fetch()` Restrictions:** Outbound DBSC requests
  (registration, refresh, and `.well-known` fetches) are issued by the Network
  Service on behalf of web content and, apart from DBSC's own protocol headers
  (`Secure-Session-Response` and `Sec-Secure-Session-Id` on DBSC requests;
  `Secure-Session-Skipped` and `Secure-Session-KeyBinding` on page requests),
  must not bypass web-platform network restrictions or grant request
  capabilities beyond what an ordinary `no-cors` `fetch()` with
  `credentials: 'include'` already allows in the same initiating context (for
  example, CSRF defenses, cookie-access and `SameSite` rules, or isolation
  policies). Browser-initiated session prewarm refreshes
  (`PrewarmSessionsForUrl()`) are not triggered by a web request and instead use
  a synthesized first-party context for the prewarm URL's origin as their
  baseline.
- **Cryptographic Transport:** DBSC endpoints and all redirect hops must use
  cryptographic schemes (`https:`, or `http:` on `localhost` for local testing);
  non-secure redirects are cancelled with `ERR_UNSAFE_REDIRECT`.
- **Key Isolation & Signing Quota:** Unexportable signing keys are never
  exposed to web content or renderers, and per-site signing quotas bound
  hardware signing operations.
- **Response Metadata Isolation:** Network-Service-synthesized session usage
  metadata (`URLResponseHead::device_bound_session_usage`) is cleared by
  `CorsURLLoader` on non-basic responses and manual redirects to prevent
  cross-origin leaks to web content.

### Out of Scope (Non-Bugs)

The following behaviors are intentional and are **not** Chromium security
vulnerabilities:

- **HTTPS redirects on `/.well-known/device-bound-sessions` fetches:** Chrome
  constructs this credentialless `GET` URL from the origin and fixed path alone
  (stripping any path or query), so an attacker cannot steer it to an unrelated
  open redirect; redirecting the well-known path is the origin delegating its
  own consent.
- **Outbound DBSC requests that do not exceed standard `fetch()` capabilities:**
  It is not a security bug when a DBSC request gives a website the same
  capabilities as a regular `no-cors` `fetch()` with `credentials: 'include'` in
  the same context (for example, same-site cross-origin `POST`s with `Origin`
  and `Sec-Fetch-*` headers, cross-site redirects carrying `Origin: null` and
  `SameSite=None` cookies, or `SameSite=Strict` cookie attachment on
  `A -> B -> A` redirect bounces matching Chromium's global cookie defaults).
- **Raw DBSC response headers visible to a compromised renderer:** Chromium
  forwards HTTP response headers to renderers by default (relying on Blink's
  filtered responses for page JavaScript) and makes an IPC-stripping exception
  (`PERSIST_SANS_COOKIES`) only for cookie-setting headers (`Set-Cookie`,
  `Set-Cookie2`, `Clear-Site-Data`). Neither Fetch nor DBSC marks
  `Secure-Session-Registration` (including its `authorization` parameter),
  `Secure-Session-Challenge`, or `Secure-Session-GenerateKey` as forbidden
  response headers, so DBSC follows this standard convention.
- **Extensions reading or modifying `Secure-Session-*` headers:** Standard web
  HTTP headers are not shielded from extensions holding host permissions for
  the origin.
- **Registrable origin label collapsing in `relying_origins`
  (`GetOriginLabel`):** Per the DBSC specification and WebAuthn Related Origin
  Requests, the 5-label limit counts the first domain label of the registrable
  domain so a single brand across multiple public suffixes (e.g., `example.com`,
  `example.org`, `example.co.uk`) counts once (`"example"`). Each relying party
  must still opt in via its own `/.well-known/device-bound-sessions` endpoint.
- **Pre-expiry cookie theft, local malware, or Network Service compromise:**
  DBSC does not prevent using a stolen cookie before it expires, cannot protect
  sessions registered after malware has already infected the device, does not
  defend against active malware on the user's device, and does not treat an
  already-compromised Network Service as an attacker boundary for logic inside
  `//net/device_bound_sessions/` (Browser-process Mojo receivers handling
  Network Service input remain in scope).
- **Testing-only software key storage and internal API preconditions:** Issues
  claiming that signing keys are not stored securely when the testing-only
  `unexportable_keys::kEnableBoundSessionCredentialsSoftwareKeysForManualTesting`
  flag is enabled (this flag switches `UnexportableKeyProvider` to a mock
  software implementation for manual testing and is never shipped to end users),
  or bugs triggered only by calling internal C++ methods directly without a
  reachable network or IPC path.

## Design Justifications & Accepted Risks

The following architectural trade-offs and residual risks are deliberate design
decisions:

### Forwarding Signed JWTs Across HTTPS Redirects (and Cached JWT Reuse)

Non-federated registration and refresh requests forward
`Secure-Session-Response` and `Sec-Secure-Session-Id` across HTTPS redirects.
Registration endpoints must be same-site with the header-emitting response and
`refresh_url` is fixed by the site's own session config, and legitimate
deployments may redirect over HTTPS to a centralized JWT verification service or
CDN. To avoid redundant hardware signing on transient refresh failures, Chrome
also caches and reuses the latest signed refresh JWT (`SignedRefreshChallenge`)
when the server repeats the same challenge for the same key and audience URL.

A site that redirects to an untrusted origin, especially before validating and
consuming a single-use challenge (`jti`) or while repeating challenges, is
misconfigured; even if a JWT is replayed, the private key never leaves the
device, bounding impact to a single short-lived bound-cookie TTL. *(Federated
registration is the exception where redirects are blocked because the JWT is
signed with an Identity Provider's key.)*

### Signing Quota Charged Up Front and Not Refunded on Cancellation

Per-site signing quota is consumed before hardware cryptographic work (including
`Secure-Session-GenerateKey`) and is deliberately not refunded if a request is
cancelled before completion. Because page content controls cancellation,
refunding quota on cancel would let a malicious page trigger unbounded hardware
key generation or signing in a loop for free.

### Request Deferral Timing Side Channels

Deferring in-scope requests while refreshing expired bound cookies introduces
observable latency differences (for example, indicating whether a bound session
is active or triggered a refresh). Network and request-deferral timing side
channels are accepted residual risks; DBSC does not attempt to obscure refresh
timing.

## Reporting

Before auditing or submitting a bug against `//net/device_bound_sessions/`,
review
[Security for Agents](https://chromium.googlesource.com/chromium/src/+/main/docs/security/security-for-agents.md)
and Chromium's
[Severity Guidelines](https://chromium.googlesource.com/chromium/src/+/main/docs/security/severity-guidelines.md)
to confirm the finding crosses a security boundary not excluded or accepted
above.

## Further Documentation

- [net/device_bound_sessions/README.md](https://chromium.googlesource.com/chromium/src/+/main/net/device_bound_sessions/README.md):
  High-level architecture and session lifecycle.
- [W3C DBSC Specification](https://w3c.github.io/webappsec-dbsc/): Protocol
  specification.
- [device_bound_sessions.mojom](https://chromium.googlesource.com/chromium/src/+/main/services/network/public/mojom/device_bound_sessions.mojom):
  Browser-to-Network-Service Mojo interface.
- [restricted_device_bound_sessions.mojom](https://chromium.googlesource.com/chromium/src/+/main/services/network/public/mojom/restricted_device_bound_sessions.mojom):
  Renderer-facing read-only Mojo interface.
