# Security Model for Sign-In Identity Component (`/components/signin`)

This component provides cross-platform, embedder-agnostic management of Google
account identities, OAuth2 refresh and access tokens, and Gaia cookie-jar
reconciliation across Desktop, Android, ChromeOS, and iOS. Identity services
and credential stores run in the Browser process, while feature and build flags
in [/components/signin/public/base/](/components/signin/public/base/) are also
linked into Renderer processes. Its core security invariant is encapsulating
long-lived OAuth2 refresh tokens inside internal token-service backends while
exposing only scoped, short-lived access tokens and account metadata to
authorized Browser-process consumers. See
[README.md](/components/signin/README.md) and
[/components/signin/public/identity_manager/README.md](/components/signin/public/identity_manager/README.md)
for architecture details, and
[/google_apis/gaia/SECURITY.md](/google_apis/gaia/SECURITY.md) for the Gaia
server trust model.

## Scope

This security model covers [/components/signin/](/components/signin/) and its
subdirectories (excluding unit tests and test support).

## Security Boundaries & Threat Model

### Process type & sandbox

This component is linked into multiple processes:

| Directory | Process | Sandbox | Entry points |
| :--- | :--- | :--- | :--- |
| [/components/signin/public/identity_manager/](/components/signin/public/identity_manager/), [/components/signin/internal/identity_manager/](/components/signin/internal/identity_manager/), [/components/signin/core/browser/](/components/signin/core/browser/), [/components/signin/public/webdata/](/components/signin/public/webdata/), [/components/signin/ios/browser/](/components/signin/ios/browser/) | Browser | None | Browser-process `KeyedService` consumers and platform embedder sign-in controllers |
| [/components/signin/public/base/](/components/signin/public/base/) (`signin_switches`, `signin_buildflags`) | Browser and Renderer | None (Browser) / Renderer sandbox (Renderer) | Compile-time buildflags and `BASE_FEATURE` queries |

The threat model assumes the **most privileged** host, the Browser process.

### Inputs

- **Trusted (first-party HTTPS backend):** Gaia and Google OAuth responses
  fetched over HTTPS (see
  [/google_apis/gaia/SECURITY.md](/google_apis/gaia/SECURITY.md)), including
  user profile attributes, account capabilities, `/ListAccounts` state,
  `/OAuthMultilogin` cookies, and Gaia account-consistency HTTP response header
  strings passed to
  [signin_header_helper.h](/components/signin/core/browser/signin_header_helper.h)
  after embedder callers verify the Gaia origin with
  `gaia::HasGaiaSchemeHostPort()`
  ([gaia_auth_util.h](/google_apis/gaia/gaia_auth_util.h)).
- **Trusted (in-process Browser callers):** Account mutation requests, OAuth
  consumer identities, and request/response adapters passed by Browser-process
  embedders to
  [/components/signin/public/identity_manager/](/components/signin/public/identity_manager/)
  and
  [signin_header_helper.h](/components/signin/core/browser/signin_header_helper.h).
- **Untrusted:** Downloaded account avatar image bytes, and untrusted
  navigation parameters reflected in response header fields such as
  `continue_url` in `ManageAccountsParams`
  ([signin_header_helper.h](/components/signin/core/browser/signin_header_helper.h)).

### Trust relationships

**Defends against a compromised Renderer:** Yes. This component exposes no
Renderer-to-Browser Mojo interfaces; OAuth2 refresh tokens, token binding keys,
and access-token minting remain in the Browser process (see
[token_service.md](/components/signin/internal/identity_manager/docs/token_service.md)).
Public mutators in
[/components/signin/public/identity_manager/](/components/signin/public/identity_manager/)
and header helpers in
[signin_header_helper.h](/components/signin/core/browser/signin_header_helper.h)
are Browser-process C++ APIs whose embedder callers must verify navigation
origins, frame context, and user or policy authorization before invoking them.

### Rule of Two

JSON payloads for account metadata and capabilities are parsed using the
memory-safe Rust parser in [json_reader.h](/base/json/json_reader.h), and
downloaded account avatar images are decoded via the embedder-supplied
`image_fetcher::ImageDecoder`
([identity_manager_builder.h](/components/signin/public/identity_manager/identity_manager_builder.h))
before persistence in the Browser process.

## Security Boundaries & Non-Vulnerabilities

### Security boundaries

- Encapsulates raw OAuth2 refresh tokens within internal token-service
  delegates (encrypted `TokenWebData` on desktop or OS account managers on
  Android, ChromeOS, and iOS; see
  [/components/signin/public/identity_manager/README.md](/components/signin/public/identity_manager/README.md))
  so consumers only receive short-lived access tokens.
- Enforces three OAuth2 scope access tiers in
  [access_token_restriction.h](/components/signin/public/identity_manager/access_token_restriction.h):
  `IsPrivilegedOAuth2Consumer()` (currently only
  `OAuthConsumerId::kExtensionsIdentityAPI`) permits privileged scopes such as
  `any-api` (`OAuth2ScopeRestriction::kPrivilegedOAuth2Consumer`) without
  requiring browser sign-in, whereas other consumers require browser sign-in
  (`OAuth2ScopeRestriction::kSignedIn`) unless the scope is unrestricted
  (`OAuth2ScopeRestriction::kNoRestriction`) or the `(OAuthConsumerId, scope)`
  pair is allowlisted in `IsConsumerAllowlistedForScope()`.
- Isolates stored credentials, cookie-jar state, and access-token requests per
  profile and prevents sharing them across profiles or Off-The-Record
  boundaries.

### Out of scope (non-vulnerabilities)

This section is **additive** to
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and [/docs/security/rules.md](/docs/security/rules.md). This list is not
exhaustive; behaviors not listed here are evaluated against those global
Chromium security policies.

- **Store divergence between Gaia cookies and OAuth refresh tokens**:
  - **Out of scope**: Temporary differences between accounts listed in the web
    cookie jar (`AccountsInCookieJarInfo`) and accounts holding refresh tokens
    in `IdentityManager` before asynchronous reconciliation completes (see
    [/components/signin/public/identity_manager/README.md](/components/signin/public/identity_manager/README.md)).

## Design Justifications & Accepted Risks

*(None currently identified.)*
