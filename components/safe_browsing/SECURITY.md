# Security Model for Safe Browsing URL Checking and Lookups

Safe Browsing checks top-level document navigations against local hash-prefix
databases and real-time lookup services to warn users before loading known
phishing, malware, or unwanted-software pages (the local databases also serve
other Safe Browsing lookups such as downloads and extensions). All code covered
here runs in the Browser process and reaches Safe Browsing services through the
Network Service (including via an OHTTP relay for hash-prefix real-time lookups)
and, on Android, GMSCore. Safe Browsing is a best-effort warning system rather
than a process-isolation boundary. See
[/docs/security/safe_browsing/safe_browsing_navigation.md](/docs/security/safe_browsing/safe_browsing_navigation.md)
for how URL checks interact with navigation.

## Scope

This security model covers Safe Browsing URL checking, local databases, and
real-time lookups in:

- [/components/safe_browsing/content/browser/url_checker/](/components/safe_browsing/content/browser/url_checker/)
- [/components/safe_browsing/core/browser/url_checker/](/components/safe_browsing/core/browser/url_checker/)
- [/components/safe_browsing/core/browser/db/](/components/safe_browsing/core/browser/db/)
- [/components/safe_browsing/core/browser/hashprefix_realtime/](/components/safe_browsing/core/browser/hashprefix_realtime/)
- [/components/safe_browsing/core/browser/realtime/](/components/safe_browsing/core/browser/realtime/)
- [/components/safe_browsing/android/](/components/safe_browsing/android/)
  (Safe Browsing URL-checking and allowlist parts only)

Other files and directories under `/components/safe_browsing/` are outside this
contract and remain governed by global Chromium security policies.

## Security Boundaries & Threat Model

### Process type & sandbox

Runs in the Browser process on all platforms. On Android, Chrome and Android
WebView delegate hash-database and hash-prefix real-time URL checks to GMSCore
(Android WebView's embedder trust model is covered in
[/android_webview/SECURITY.md](/android_webview/SECURITY.md)).

### Inputs

- **Untrusted:** Navigation URLs and redirect chains from web content; network
  responses via the Network Service for Safe Browsing URL lookups, list updates,
  and OHTTP key configs; and network-derived values persisted from those
  responses into local stores or preferences (treated as untrusted for
  Browser-process memory safety on both ingest and read-back).
- **Trusted:** Other browser-managed preferences, Android bundled and Component
  Updater allowlist configs, Browser-owned on-disk storage framing in profile
  and user-data directories, and Safe Browsing verdicts returned by GMSCore on
  Android.

### Trust relationships

**Defends against a compromised Renderer:** No. Safe Browsing warning and check
enforcement do not defend against a compromised renderer (see
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)),
though Browser-process memory safety on attacker-controlled inputs remains in
scope. These directories expose no Mojo interfaces to renderers (the legacy
`mojom::SafeBrowsingUrlChecker` inheritance in `SafeBrowsingUrlCheckerImpl` is
unbound).

### Rule of Two

Under [/docs/security/rule-of-2.md](/docs/security/rule-of-2.md), this
Browser-process C++ code does not parse untrusted web document bodies. URL
handling uses `GURL` (a Rule-of-Two safe type) and SHA-256 hashing, and backend
responses use Protobuf (a Rule-of-Two container exception). Threat-list updates
and OHTTP key configs also use C++ Rice-Golomb decoding and QUICHE key-config
parsing in the Browser process, where memory safety remains in scope.

## Security Boundaries & Non-Vulnerabilities

### In scope

- **Blocking interstitial enforcement:** Web content bypassing Safe Browsing
  checks or blocking interstitials on a checkable top-level document navigation
  flagged with a Safe Browsing blocking verdict (for example, a blocklisted site
  loading without explicit user action on the interstitial).
- **Synchronous and asynchronous check enforcement:** Allowing navigation commit
  before a synchronous Safe Browsing check completes or times out; failing to
  display a blocking interstitial after an asynchronous check returns a blocking
  unsafe verdict while that navigation or its committed page remains active; or
  client bugs that let an attacker force timeouts, backoff, or lookup errors to
  evade blocking.
- **Browser-process memory safety and privilege boundaries:** Browser-process
  memory corruption or privilege escalation when processing inputs or Safe
  Browsing network responses (including from a compromised Network Service or
  persisted network-derived values).

### Out of scope (non-vulnerabilities)

This section is **additive** to
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and [/docs/security/rules.md](/docs/security/rules.md). This list is not
exhaustive; behaviors not listed here are evaluated against those global
Chromium security policies.

- **Unlisted malicious sites (false negatives):** Malicious phishing or malware
  sites not blocked by Safe Browsing because they are not yet on Safe Browsing
  blocklists (see
  [/docs/security/faq.md](/docs/security/faq.md#i-found-a-phishing-or-malware-site-not-blocked-by-safe-browsing_is-this-a-security-vulnerability)).
- **Subresource, iframe, embed, `fetch()`, and same-document URL checks:** Safe
  Browsing not checking or blocking malicious URLs loaded via iframes,
  `<embed>`, `<object>`, JavaScript, `fetch()`, WebSockets, same-document
  navigations, or other non-top-level navigations or subresources. Navigation
  URL checks intentionally apply only to top-level document navigations (for
  example, `BrowserURLLoaderThrottle::WillStartRequest()`).
- **Asynchronous real-time check windows and fail-open behavior:** Network
  requests or redirects proceeding in parallel before deferral; brief page
  rendering or script execution before an asynchronous consumer real-time lookup
  (URT/HPRT) finishes; real-time lookups falling back to the local database on
  high-confidence allowlist matches (including when the allowlist is unavailable
  or too small), backoff, or network/backend errors; or failing open due to
  bounded timeouts, unavailable local stores, or local-database/Android GMSCore
  lookup errors.
- **Compromised Network Service suppressing Safe Browsing URL lookups or list
  updates:** A compromised Network Service causing Safe Browsing URL lookups,
  OHTTP key fetches, or threat-list updates to fail open, return stale results,
  or be skipped (for example, by dropping requests, forging `SAFE` verdicts or
  empty list updates, or returning unbounded cache or minimum wait durations).
  The Network Service handles HTTPS and OHTTP traffic for Safe Browsing network
  requests, so an attacker who controls it can already modify Safe Browsing
  responses directly. Safe Browsing verdict enforcement and list freshness are
  not a security boundary against a compromised Network Service (memory
  corruption and privilege escalation remain in scope).

## Design Justifications & Accepted Risks

### Top-level document navigation checks only

Skipping subresource and subframe URL checks reduces check overhead and reflects
Chrome's decision to block malicious hosting pages at the top-level navigation
(see the
[Chromium blog announcement](https://blog.chromium.org/2024/02/optimizing-safe-browsing-checks-in.html)).

### Asynchronous real-time lookups and bounded timeouts

To avoid delaying page loads, consumer real-time URL lookups (URT and HPRT) for
standard top-level navigations run asynchronously without blocking navigation
commit, mitigated by running a synchronous local hash-prefix database check in
parallel to block known local-list threats before response-body parsing.
Navigation URL checks enforce a bounded fail-open timeout so synchronous checks
do not hang navigation indefinitely and asynchronous checks do not remain
pending indefinitely.

## Reporting

Report security vulnerabilities through
[Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and [/docs/security/faq.md](/docs/security/faq.md).
