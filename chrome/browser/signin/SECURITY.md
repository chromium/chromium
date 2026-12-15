# Security Model for Chrome Browser Sign-In (`/chrome/browser/signin`)

This directory integrates cross-platform identity management from
[/components/signin/](/components/signin/) into the Chrome browser on desktop
platforms and Android, coordinating web-to-browser account consistency (DICE
and Mirror), device-bound session credentials, and the private Mojo bridge
exposed to Google Accounts pages. All code in this directory runs in the
Browser process and interacts with Gaia web content hosted in Renderer
processes and HTTP traffic handled by the Network Service. Its core security
invariant is restricting privileged sign-in headers and private Gaia Mojo APIs
to authenticated Gaia origins and isolated Gaia renderer processes, while
keeping sign-in credentials isolated from untrusted web origins and extensions.
See [/components/signin/SECURITY.md](/components/signin/SECURITY.md) for
`IdentityManager` invariants and
[/google_apis/gaia/SECURITY.md](/google_apis/gaia/SECURITY.md) for the Gaia
server trust model.

## Scope

This security model covers [/chrome/browser/signin/](/chrome/browser/signin/)
and its subdirectories (excluding unit and browser tests).

## Security Boundaries & Threat Model

### Process type & sandbox

Runs in the un-sandboxed Browser process on desktop platforms (Windows, macOS,
Linux, ChromeOS) and Chrome on Android, with access to user profile state,
`IdentityManager`, and Browser-side navigation and URL loader hooks.

### Inputs

- **Trusted (first-party HTTPS backend and isolated Gaia renderer):** HTTP
  account-consistency headers (`X-Chrome-ID-Consistency-Response`,
  `X-Chrome-Manage-Accounts`, `Google-Accounts-SignOut`,
  `Google-Accounts-RemoveLocalAccount`) on responses from Gaia URLs (see
  [chrome_signin_helper.h](/chrome/browser/signin/chrome_signin_helper.h) and
  [/google_apis/gaia/SECURITY.md](/google_apis/gaia/SECURITY.md)), and
  remote-consent strings sent over
  [google_accounts_private_api_extension.mojom](/chrome/common/google_accounts_private_api_extension.mojom)
  from a dedicated renderer process locked to the Gaia origin. Per
  [/content/SECURITY.md](/content/SECURITY.md), `accounts.google.com` is an
  isolated special origin whose renderer process is not assumed compromised as
  an attack precondition.
- **Untrusted:** Mojo requests over `BoundSessionRequestThrottledHandler` in
  [renderer_configuration.mojom](/chrome/common/renderer_configuration.mojom)
  from arbitrary renderers carrying `untrusted_request_url`, navigation and
  subresource requests from non-Gaia web renderers, and installed browser
  extensions (including extensions granted host permissions on
  `accounts.google.com`).

### Trust relationships

**Defends against a compromised Renderer:** Yes. At the renderer trust
boundary, Chrome isolates the Gaia origin (`https://accounts.google.com`) in a
dedicated renderer process at the exact host level on desktop platforms and on
Android devices meeting the Site Isolation memory threshold (see
[chrome_content_browser_client.h](/chrome/browser/chrome_content_browser_client.h)),
and
[google_accounts_private_api_host.h](/chrome/browser/signin/google_accounts_private_api_host.h)
binds `GoogleAccountsPrivateApiExtension` only for committed, non-error primary
main-frame documents whose `SiteInstance` requires a dedicated process locked
to that exact Gaia host (see
[google_accounts_private_api_util.h](/chrome/browser/signin/google_accounts_private_api_util.h)).
On low-memory Android devices where Gaia does not receive a dedicated process,
this Mojo interface is not exposed. For bound-session throttling IPCs received by
[bound_session_cookie_refresh_service.h](/chrome/browser/signin/bound_session_credentials/bound_session_cookie_refresh_service.h),
the Browser process matches renderer-supplied URLs only against existing
Browser-registered bound sessions.

### Rule of Two

Browser-side header helpers and bound-session handlers process bounded URLs,
structured Mojo types, and key-value consistency headers on HTTPS Gaia
responses, delegating JSON parsing to the memory-safe Rust parser in
[json_reader.h](/base/json/json_reader.h) and cryptographic key operations to
[/components/unexportable_keys/](/components/unexportable_keys/).

## Security Boundaries & Non-Vulnerabilities

### Security boundaries

- Processes DICE, Mirror, and local-account-removal response headers in
  [chrome_signin_helper.h](/chrome/browser/signin/chrome_signin_helper.h) only
  on non-Off-The-Record responses whose URL matches the configured Gaia scheme,
  host, and port (restricting Mirror headers and DICE sign-out headers to
  outermost main frames), and strips `X-Chrome-ID-Consistency-Response` from
  Gaia responses on navigations and subresource requests from Gaia frames and
  extension contexts (non-Gaia web subresources rely on CORS; non-extension
  workers and guest `<webview>` contexts are not proxied by
  [chrome_signin_proxying_url_loader_factory.h](/chrome/browser/signin/chrome_signin_proxying_url_loader_factory.h)).
- Hides `X-Chrome-ID-Consistency-Response` and `X-Chrome-Manage-Accounts`
  response headers on Gaia hosts from extension network APIs (`webRequest` and
  `declarativeNetRequest`) in
  [chrome_extensions_api_client.h](/chrome/browser/extensions/api/chrome_extensions_api_client.h)
  so extensions with host permissions on `accounts.google.com` cannot read
  authorization codes or inject account-consistency headers.
- Sanitizes Gaia URLs when moving intercepted sign-in tabs into a new or
  switched profile in
  [dice_intercepted_session_startup_helper.h](/chrome/browser/signin/dice_intercepted_session_startup_helper.h)
  so login pages are replaced with an allowed HTTPS Google or YouTube `continue`
  destination or the New Tab Page.

### Out of scope (non-vulnerabilities)

This section is **additive** to
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and [/docs/security/rules.md](/docs/security/rules.md). This list is not
exhaustive; behaviors not listed here are evaluated against those global
Chromium security policies.

- **Assumed compromise of an isolated `accounts.google.com` renderer process**:
  - **Out of scope**: Reports that assume arbitrary code or script execution
    inside a renderer process legitimately locked to `accounts.google.com` (for
    example, registering a ServiceWorker to synthesize account-consistency
    headers, spoofing subresource request flags, or invoking the private OAuth
    consent API) without demonstrating a separate vulnerability that compromises
    `accounts.google.com` or bypasses its process lock (see
    [/content/SECURITY.md](/content/SECURITY.md)).
  - **In scope**: Exposing `GoogleAccountsPrivateApiExtension` to any non-Gaia
    origin (including sibling `*.google.com` origins) or to an unlocked
    renderer process, Site Isolation bypasses, or XSS on `accounts.google.com`
    reachable from untrusted content.
- **Forged or non-production Gaia HTTP headers (compromised Network Service or simulated Gaia)**:
  - **Out of scope**: Reports that assume a compromised Network Service process
    or a malicious/simulated Gaia server (for example, using `--gaia-url`,
    `--host-resolver-rules`, or `--ignore-certificate-errors`) to fabricate
    `X-Chrome-ID-Consistency-Response`, `X-Chrome-Manage-Accounts`, or
    `Google-Accounts-SignOut` headers on requests where production Gaia does not
    emit them (such as issuing a `SIGNIN` authorization code on an
    unauthenticated or cookie-only background request without interactive
    sign-in). Because Gaia is trusted and TLS termination resides in the Network
    Service, attacks that require Gaia itself to misbehave are out of scope.
  - **In scope**: Vulnerabilities exploitable by an untrusted **non-Gaia**
    website or extension against production Gaia behavior—including a non-Gaia
    site triggering DICE or Mirror account-consistency state changes (such as
    sign-out CSRF) via subframes, cross-origin preloads (such as `103 Early
    Hints`), or subresource requests; processing DICE or Mirror response headers
    from non-Gaia origins; or exposing `X-Chrome-ID-Consistency-Response` (or
    allowing header injection) to untrusted renderers or extensions (even
    extensions holding `accounts.google.com` host permissions).

## Design Justifications & Accepted Risks

These entries give design rationale with citations. A risk called accepted here
was accepted by the component owners.

### Subframe DICE sign-in response headers

While DICE sign-out headers (`Google-Accounts-SignOut`) and Mirror headers are
restricted to outermost main frames in
[chrome_signin_helper.h](/chrome/browser/signin/chrome_signin_helper.h), DICE
`SIGNIN` response headers remain permitted from subframes to support embedded
first-party sign-in flows (such as Desktop Ambient Passkeys framed on
`https://www.google.com`). Because production Gaia is trusted and emits
`X-Chrome-ID-Consistency-Response` authorization codes only after interactive
user authentication completes (rather than on passive cross-site requests),
permitting subframe `SIGNIN` headers does not expose a zero-interaction
non-Gaia-website exploit; any non-Gaia site able to trigger DICE sign-in or
sign-out against production Gaia remains in scope.

### Legacy prototype DBSC cookie-binding implementation

The legacy prototype Device Bound Session Credentials (DBSC) cookie-binding
implementation under
[/chrome/browser/signin/bound_session_credentials/](/chrome/browser/signin/bound_session_credentials/)
(such as
[bound_session_cookie_refresh_service.h](/chrome/browser/signin/bound_session_credentials/bound_session_cookie_refresh_service.h)
and
[bound_session_request_throttled_handler_browser_impl.h](/chrome/browser/signin/bound_session_credentials/bound_session_request_throttled_handler_browser_impl.h),
as distinct from active shared utilities like
[unexportable_key_service_factory.h](/chrome/browser/signin/bound_session_credentials/unexportable_key_service_factory.h))
is deprecated and slated for removal. Low-severity and defense-in-depth issues
in this legacy cookie-binding code path are accepted risks pending removal;
memory corruption and Browser-process privilege escalation remain in scope until
the code is deleted.
