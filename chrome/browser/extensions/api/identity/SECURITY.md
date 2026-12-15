# Security Model for Extensions Identity API (`/chrome/browser/extensions/api/identity`)

This component implements the Browser-process backend for the `chrome.identity`
extension API, allowing authorized extensions to obtain scoped Google OAuth2
access tokens, run web-based OAuth flows with third-party identity providers,
and query primary-account identity metadata. All code in this directory runs in
the Browser process and communicates with privileged extension contexts, web
authentication popups, and the Gaia remote-consent bridge. Its core security
invariant is isolating the user's primary Google credentials and unrelated
origins' redirect URLs from extensions, returning only downstream access tokens
scoped to the calling extension or redirect URLs matching the extension's
authorized callback origins. See
[README.md](/chrome/browser/extensions/api/identity/README.md) for architecture
and call flows, [/extensions/SECURITY.md](/extensions/SECURITY.md) for the
extensions threat model,
[/chrome/browser/signin/SECURITY.md](/chrome/browser/signin/SECURITY.md) for
Gaia renderer isolation, and
[/google_apis/gaia/SECURITY.md](/google_apis/gaia/SECURITY.md) for Gaia backend
trust.

## Scope

This security model covers
[/chrome/browser/extensions/api/identity/](/chrome/browser/extensions/api/identity/)
(excluding unit, API, and browser tests).

## Security Boundaries & Threat Model

### Process type & sandbox

Runs in the un-sandboxed Browser process on platforms with extensions enabled
(`BUILDFLAG(ENABLE_EXTENSIONS_CORE)`: Windows, macOS, Linux, ChromeOS, and
experimental Desktop Android; not iOS or Android WebView), with access to the
profile's `IdentityManager`, `ExtensionPrefs`, and default `StoragePartition`.

### Inputs

- **Untrusted (extension callers):** Extension API arguments (`TokenDetails`,
  `WebAuthFlowDetails`, `ProfileDetails`, `InvalidTokenDetails`) sent from
  privileged extension contexts holding the `identity` manifest permission (see
  [_api_features.json](/chrome/common/extensions/api/_api_features.json)).
  Installed extensions are untrusted beyond their granted manifest and host
  permissions; third-party auth URLs passed to
  [identity_launch_web_auth_flow_function.h](/chrome/browser/extensions/api/identity/identity_launch_web_auth_flow_function.h)
  are extension-controlled.
- **Untrusted (third-party web content):** Navigations and redirects inside
  [web_auth_flow.h](/chrome/browser/extensions/api/identity/web_auth_flow.h)
  popup or silent `WebContents` when authenticating against external identity
  providers.
- **Trusted (validated upstream):** Browser-verified `Extension` identity and
  manifest permissions from [/extensions/browser/](/extensions/browser/) (see
  [extension_function.h](/extensions/browser/extension_function.h)), Gaia
  remote-consent resolution data and minted tokens from `IssueToken` (see
  [/google_apis/gaia/SECURITY.md](/google_apis/gaia/SECURITY.md)), and remote
  consent results delivered by `GoogleAccountsPrivateApiHost` from an isolated
  `accounts.google.com` renderer (see
  [/chrome/browser/signin/SECURITY.md](/chrome/browser/signin/SECURITY.md)).

### Trust relationships

**Defends against a compromised Renderer:** Yes. At the renderer trust
boundary, the Browser process dispatches `chrome.identity` calls only from
extension contexts authorized for the `identity` permission and binds token
cache entries, persisted Gaia ID bindings, and default `chromiumapp.org`
redirect origins to the Browser-verified `ExtensionId` rather than
renderer-supplied identifiers (see
[identity_api.h](/chrome/browser/extensions/api/identity/identity_api.h) and
[identity_launch_web_auth_flow_function.h](/chrome/browser/extensions/api/identity/identity_launch_web_auth_flow_function.h)).
Remote consent approvals are accepted only from the host-locked Gaia Mojo
bridge documented in
[/chrome/browser/signin/SECURITY.md](/chrome/browser/signin/SECURITY.md), and
extension-supplied web auth navigations are attributed to the calling
extension's `initiator_origin` in
[web_auth_flow.h](/chrome/browser/extensions/api/identity/web_auth_flow.h) so
the network stack does not treat them as browser-initiated top-level
navigations.

### Rule of Two

Extension API arguments are schema-validated by generated WebIDL bindings
before execution, web authentication pages render inside sandboxed Renderer
processes hosted by
[web_auth_flow.h](/chrome/browser/extensions/api/identity/web_auth_flow.h), and
Gaia responses are parsed via the safe parsers documented in
[/google_apis/gaia/SECURITY.md](/google_apis/gaia/SECURITY.md).

## Security Boundaries & Non-Vulnerabilities

### Security boundaries

- Never exposes user OAuth2 refresh tokens, Gaia session cookies, or
  `any-api`-scoped login tokens to extensions;
  [identity_get_auth_token_function.h](/chrome/browser/extensions/api/identity/identity_get_auth_token_function.h)
  uses `OAuthConsumerId::kExtensionsIdentityAPI` solely inside the Browser
  process to mint downstream access tokens side-scoped to the calling
  extension's OAuth2 client ID and requested scopes.
  [identity_token_cache.h](/chrome/browser/extensions/api/identity/identity_token_cache.h)
  indexes cached access tokens by `(extension_id, account_id)` and returns an
  entry only when its `granted_scopes()` is a superset of the requested scopes
  (prioritizing the smallest matching superset), while caching intermediate
  consent state per `(extension_id, account_info, scopes)` (see
  [/components/signin/SECURITY.md](/components/signin/SECURITY.md)).
- Gates extension access to profile Google accounts on Chrome having a
  signed-in primary account in
  [identity_api.h](/chrome/browser/extensions/api/identity/identity_api.h) (so
  web-only signed-in accounts are not accessible without user confirmation),
  requires the `identity.email` permission to read primary-account email and
  Gaia ID in
  [identity_get_profile_user_info_function.h](/chrome/browser/extensions/api/identity/identity_get_profile_user_info_function.h),
  and rejects Off-The-Record profiles (as well as ChromeOS Managed Guest
  Sessions for token minting). An exception applies to enterprise-managed
  ChromeOS Kiosk sessions (`chromeos::IsKioskSession()`), where
  `IdentityGetAuthTokenFunction`
  ([identity_get_auth_token_function.h](/chrome/browser/extensions/api/identity/identity_get_auth_token_function.h))
  bypasses the `IdentityManager` primary-account gate and mints tokens via
  `DeviceOAuth2TokenService`.
- Restricts extension-supplied web auth URLs to `http:` and `https:`, displays
  an extension-attribution infobar on interactive popups, and intercepts and
  returns only final redirect URLs matching
  `https://<extension-id>.chromiumapp.org/` or enterprise-configured
  `ExtensionOAuthRedirectUrls` entries in
  [identity_launch_web_auth_flow_function.h](/chrome/browser/extensions/api/identity/identity_launch_web_auth_flow_function.h).

### Out of scope (non-vulnerabilities)

This section is **additive** to
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and [/docs/security/rules.md](/docs/security/rules.md). This list is not
exhaustive; behaviors not listed here are evaluated against those global
Chromium security policies.

- **Multi-account selection during Gaia remote consent**:
  - **Out of scope**: Accepting an approved `GaiaId` in
    [gaia_remote_consent_flow.h](/chrome/browser/extensions/api/identity/gaia_remote_consent_flow.h)
    and
    [identity_get_auth_token_function.h](/chrome/browser/extensions/api/identity/identity_get_auth_token_function.h)
    that differs from the initial candidate account and minting a token for
    that signed-in profile account. Gaia intentionally renders an account
    chooser during interactive remote consent so multi-account users can pick a
    secondary account, and `IssueToken` cryptographically verifies the
    encrypted approval payload against the selected user on the server (see
    [oauth2_mint_token_consent_result.proto](/google_apis/gaia/oauth2_mint_token_consent_result.proto),
    [/google_apis/gaia/SECURITY.md](/google_apis/gaia/SECURITY.md), and
    [/chrome/browser/signin/SECURITY.md](/chrome/browser/signin/SECURITY.md)).
  - **In scope**: Minting tokens or persisting extension account bindings for
    web-only accounts when the profile has no Chrome primary account (including
    after mid-flow Chrome sign-out), or disclosing cached tokens to a different
    extension.
- **Other extensions with host permissions on `accounts.google.com` scripting the consent popup**:
  - **Out of scope**: A separate installed extension that holds `<all_urls>` or
    `https://accounts.google.com/*` host permissions injecting content scripts
    (including `MAIN`-world scripts) into a remote-consent popup. Host
    permission on `accounts.google.com` already grants full access to read and
    automate the Gaia consent DOM (see
    [/extensions/docs/security_faq.md](/extensions/docs/security_faq.md)).
  - **In scope**: An extension without host permissions on
    `accounts.google.com` injecting script into, reading data from, or invoking
    the private consent API inside the consent popup.

## Design Justifications & Accepted Risks

*(None currently identified.)*
