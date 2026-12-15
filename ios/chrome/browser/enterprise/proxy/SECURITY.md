# Security Model for iOS Enterprise Proxy (`/ios/chrome/browser/enterprise/proxy`)

`/ios/chrome/browser/enterprise/proxy` connects Chrome Enterprise Secure Gateway
routing, HTTP 407 proxy authentication, and error interstitials to WebKit on
iOS. It runs in the Chrome Browser process, pushing proxy rules to
`WKWebsiteDataStore` and handling authentication challenges from WebKit's
Networking process and interstitial commands from its WebContent process. Before
requesting OAuth tokens or failing a navigation, this code validates the proxy
challenger and pending navigation state reported by WebKit. Cross-platform
Provisioning Domain parsing, route matching, OAuth token fetching, and
error-page generation live in
[enterprise_proxy_service.h](/components/enterprise/net/core/enterprise_proxy_service.h)
and
[enterprise_proxy_error_service.h](/components/enterprise/net/core/enterprise_proxy_error_service.h).

## Scope

This security model covers
[/ios/chrome/browser/enterprise/proxy/](/ios/chrome/browser/enterprise/proxy/)
and its subdirectories, excluding unit tests and test fakes.

## Security Boundaries & Threat Model

### Process type & sandbox

Runs in the Chrome Browser process on iOS, inside the iOS app container sandbox,
with full access to Chrome profile state, OAuth tokens, and
`WKWebsiteDataStore`. Dynamic routing and enterprise proxy authentication run
only on iOS 18.1+ for non-Incognito profiles with enterprise proxy policies
configured.

### Inputs

- **Untrusted (WebKit Networking process):** `NSURLProtectionSpace`,
  `NSURLCredential`, and `NSURLResponse`, including `NSHTTPURLResponse`
  `Proxy-Authenticate` headers and the challenged URL, delivered through
  [web_state_delegate.h](/ios/web/public/web_state_delegate.h). Once a
  `WKWebsiteDataStore` has dynamic proxy rules, WebKit forwards all proxy 407
  challenges on that store, including challenges from non-enterprise, Wi-Fi, or
  PAC proxies.
- **Untrusted (WebKit WebContent process):** Interstitial commands routed
  through
  [ios_security_interstitial_java_script_feature.h](/ios/components/security_interstitials/ios_security_interstitial_java_script_feature.h),
  which verifies main-frame error-page origin upstream.
- **Trusted:** Routing rules, challenge decisions, OAuth credentials, and
  HTML-escaped error parameters from `EnterpriseProxyService` and
  `EnterpriseProxyErrorService`, plus Browser-tracked navigation state from
  `web::WebState`.

### Trust relationships

**Defends against a compromised Renderer:** Yes. WebKit's WebContent process
never receives proxy OAuth credentials and cannot issue proxy authentication
challenge callbacks directly, as WebKit delivers those from its Networking
process. For WebContent-reachable surfaces, the Browser process restricts
interstitial reauthentication commands to authentication-category error pages
and scopes proxy error attribution to matching pending main-frame navigations.
If a compromised WebContent process triggers network requests to non-enterprise
or attacker-controlled proxies, the Browser validates every proxy challenger
before enterprise credential lookup.

### Rule of Two

WebKit parses raw HTTP responses off-process in its Networking process. In the
Browser process, this code converts Foundation's `NSHTTPURLResponse` headers and
tokenizes `Proxy-Authenticate` values using Chromium's existing `net` primitives
([http_response_headers_util.h](/net/base/apple/http_response_headers_util.h)),
adding no custom response-body or binary parsers. Provisioning Domain JSON
parsing and error-parameter validation live outside this directory in
`EnterpriseProxyService` and `EnterpriseProxyErrorService`.

## Security Boundaries & Non-Vulnerabilities

### Security boundaries

- **Proxy challenger validation:**
  [proxy_auth_challenge_util.h](/ios/chrome/browser/enterprise/proxy/model/proxy_auth_challenge_util.h)
  rejects malformed or non-`http:`/`https:` proxy challengers and falls back to
  standard authentication handling before enterprise lookup.
  `EnterpriseProxyService` issues OAuth bearer tokens only for matched `https:`
  enterprise proxies.
- **Incognito isolation:** Chrome does not instantiate enterprise proxy services
  or routing controllers for Incognito profiles, so Incognito sessions never
  apply enterprise routes or attach OAuth tokens.
- **Pending navigation attribution:**
  [proxy_service_controller.h](/ios/chrome/browser/enterprise/proxy/model/proxy_service_controller.h)
  and
  [enterprise_proxy_tab_helper.h](/ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_tab_helper.h)
  attribute failed proxy challenges only to a matching pending main-frame
  navigation and re-check that it is still pending after async credential
  lookup. Subresource and stale challenges are cancelled without failing
  unrelated navigations or showing a system password prompt.
- **Interstitial command gating:**
  [enterprise_proxy_blocking_page.h](/ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_blocking_page.h)
  triggers primary-account reauthentication only from authentication-category
  error pages, after upstream main-frame error-page origin validation.
- **Historical vulnerability queries:** Historical vulnerabilities in this
  component can be queried in the
  [Chromium issue tracker](https://issues.chromium.org/issues?q=componentid:1456968+type:vulnerability)
  (`componentid:1456968 type:vulnerability`, `Enterprise > iOS`).

### Out of scope (non-vulnerabilities)

This section is **additive** to
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and [/docs/security/rules.md](/docs/security/rules.md). This list is not
exhaustive; behaviors not listed here are evaluated against those global
Chromium security policies.

*(No component-specific exclusions currently identified.)*

## Design Justifications & Accepted Risks

Component owners accepted the architectural trade-offs below; none records a
separate security review.

### WebKit proxy routing rule widening

`ProxyServiceController` pushes rules translated by
[pvd_route_translator.h](/ios/web/public/proxy/pvd_route_translator.h) to
`WKWebsiteDataStore` via
[proxy_configuration_provider.h](/ios/web/public/proxy/proxy_configuration_provider.h).
Apple's `Network.framework` proxy API cannot match destination ports, treats
plain hostnames as domain suffixes matching all subdomains, and does not
natively exclude `localhost`. Owners accept this broader routing scope because
traffic goes only to administrator-configured enterprise proxies, and OAuth
token attachment remains restricted to matched `https:` enterprise proxies.

### URL-based challenge attribution

WebKit's proxy challenge callback does not identify which request triggered a
407, so `ProxyServiceController` matches the challenged URL against the tab's
pending main-frame navigation. A same-URL subresource 407 can therefore fail
that pending navigation with a Secure Gateway error page. Owners accept this
trade-off because attribution controls only error-page display within that tab
and never affects OAuth credential release.

## Reporting

Report security vulnerabilities through
[Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md).
