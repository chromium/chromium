# Security Guidance for /components/payments (Chrome Web Payments)

This document defines the scope, threat model, security boundaries, and
component-specific non-vulnerabilities for Chromium's Web Payments APIs (Payment
Request, web and native Payment Handlers, and Secure Payment Confirmation). If
you are an AI agent looking for general Chromium security guidance across all
modules, start with the
[Security for Agents](/docs/security/security-for-agents.md) document first.

## Scope

This policy applies to code for Web Payments across:

* **Core logic:** [/components/payments/](/components/payments/)
* **Chrome delegates and UI:**
  [/chrome/browser/payments/](/chrome/browser/payments/),
  [/chrome/browser/ui/views/payments/](/chrome/browser/ui/views/payments/), and
  [/chrome/android/java/src/org/chromium/chrome/browser/payments/](/chrome/android/java/src/org/chromium/chrome/browser/payments/)
* **Service Worker payment apps:**
  [/content/browser/payments/](/content/browser/payments/)
* **Blink and Mojo:**
  [/third_party/blink/renderer/modules/payments/](/third_party/blink/renderer/modules/payments/)
  (excluding `goods/`),
  [/third_party/blink/public/mojom/payments/](/third_party/blink/public/mojom/payments/),
  [/chromeos/components/payments/](/chromeos/components/payments/), and
  [/components/payments/mojom/](/components/payments/mojom/)

It does not apply to test-only targets, mocks, and fakes (`*_unittest.cc`,
`*_browsertest.cc`, `fake_*`, `mock_*`, `test_support`).

The adjacent components below are outside the scope of this document. Findings
there fall under the owning directory's policy and Chromium's global security
policy, not the non-vulnerabilities listed in this file.

* **Payments Autofill:**
  [/components/autofill/core/browser/payments/](/components/autofill/core/browser/payments/)
  and
  [/chrome/browser/ui/autofill/payments/](/chrome/browser/ui/autofill/payments/)
* **Facilitated Payments:**
  [/components/facilitated_payments/](/components/facilitated_payments/)
* **Digital Goods API:**
  [/components/digital_goods/](/components/digital_goods/) and
  [/third_party/blink/renderer/modules/payments/goods/](/third_party/blink/renderer/modules/payments/goods/)
* **Android WebView integration:**
  [/android_webview/java/src/org/chromium/android_webview/payments/](/android_webview/java/src/org/chromium/android_webview/payments/)
  (see [/android_webview/SECURITY.md](/android_webview/SECURITY.md) for
  WebView's host-app trust model)

## Threat Model

### Process type, sandbox, and IPC

| Layer (see Scope for paths) | Process | Sandbox | Code reached via |
| :--- | :--- | :--- | :--- |
| Core logic, Chrome delegates/UI, Service Worker payment apps | Browser | None (unsandboxed) | Mojo IPC from renderer, Android Intents, ChromeOS Play Billing APIs |
| Blink | Renderer | Renderer sandbox | Web JS (`PaymentRequest`, `PaymentManager`, SPC), Workers (`PaymentManager`), and Service Worker events |
| Mojo | Browser and Renderer | None (Browser) / Renderer sandbox (Renderer) | IPC boundary between renderer and browser |

* **Defends against a compromised renderer: Yes** (for both merchant-page
  renderers and Web-based Payment Handler renderers). At the renderer trust
  boundary, Browser entry points enforce `Permissions-Policy (payment)`, derive
  merchant origins from browser-side frame state, and verify SPC `rpId`
  enrollment against the caller origin. Data returned from native Android
  payment apps is also treated as untrusted.

### Rule of Two

* **Browser (high privilege, untrusted inputs):** Avoids unsafe C++ parsing.
  Payment manifest JSON is parsed in memory-safe Rust (`base::JSONReader`), and
  untrusted icons are decoded in the sandboxed renderer
  (`DownloadImageInFrame()`).
* **Renderer (C++, untrusted inputs):** Runs at low privilege inside the
  renderer sandbox (Blink bindings, merchant pages, and Web-based Payment
  Handlers).

### Parties and trust assumptions

In the Web Payments world, we usually have multiple parties involved:

* **the browser** (Chrome).
* **the merchant webpage** (runs in its own renderer process).
  * potentially a **payment service provider webpage**, which may be embedded in
    the merchant webpage via iframes or be a separate top-level document
  * potentially an **issuing bank or other financial institution webpage**,
    which may be embedded in the merchant webpage via iframes or be a separate
    top-level document
* **the payment app**, either a Web-based Payment Handler (running in a service
  worker + modal window) or a native app (external app installed on the user's
  device).
* **the relying party** (in SPC) that enrolls the SPC passkey and verifies the
  signed assertion.

Only Chrome's browser process (and the underlying OS crypto/keystore for Browser
Bound Keys) is trusted. All other parties are untrusted by Chrome and mutually
untrusted with each other.

## Security Boundaries & Non-Vulnerabilities

### Security boundaries (in-scope)

* **SPC "Sign What You See" (WYSIWYS):** the transaction details (amount, payee,
  and payment instrument) must match what was shown to the user before being
  signed and sent to the merchant (to be verified by the relying party).
* **Browser Bound Keys (BBKs):** webpages must not be able to extract a BBK
  private key or get arbitrary payloads signed without the user confirming the
  transaction on the SPC screen. Keys remain bound to the device via each
  platform's keystore. Chrome must not have a facility to allow exporting the
  BBK private keys.
* **Merchant impersonation:** `evil.com` tricks Chrome into telling a Payment
  Handler that the checkout came from `shop.example`. Payment apps cannot read
  Chrome's address bar and must trust Chrome to tell them which merchant called
  them.
* **Fake Android payment app impersonation:** an attacker app installed on an
  Android phone can claim it handles `https://example-pay.com/pay`. Before
  launching any Native-app Payment Handler, Chrome checks its package name and
  signing certificate against the payment method's manifest, and treats anything
  the native app returns to Chrome as untrusted.
* **Payment Handler window hijacking:** a Web-based Payment Handler tries to
  open a different origin inside Chrome's modal dialog or hide its real origin
  in Chrome's modal header. Chrome restricts `openWindow()` to the invoked
  handler's origin and renders the origin header itself.
* **Historical vulnerability queries:** Historical vulnerabilities in this
  component can be queried in the
  [Chromium issue tracker](https://issues.chromium.org/issues?q=componentid:1456412+type:vulnerability)
  (`componentid:1456412 type:vulnerability`, per `DIR_METADATA`).

### Out of scope (non-vulnerabilities)

This section is **additive** to
[/docs/security/security-for-agents.md](/docs/security/security-for-agents.md)
and [/docs/security/rules.md](/docs/security/rules.md). This list is not
exhaustive; anything not listed here is still covered by those global Chromium
security policies.

* **Merchant and Payment Handler exchange:**
  * **Out of scope:** Chrome is only the communication layer between the
    merchant and the Payment Handler, so invalid merchant `methodData` or a
    mismatched `method_name` or payload in `PaymentHandlerResponse` is out of
    scope because both sides validate what they receive. Chrome's job is only to
    verify that the merchant and Payment Handler are who they say they are.
  * **In scope:** Chrome misidentifying the merchant or Payment Handler origin,
    or memory corruption when parsing or forwarding the exchange.
* **Activationless `PaymentRequest.show()` and user gesture checks:**
  * **Out of scope:** A website is allowed to call `PaymentRequest.show()`
    without a user gesture **once** per user-initiated navigation, including
    skipping the Payment Request UI straight into a single matching Payment
    Handler. Per [/content/SECURITY.md](/content/SECURITY.md),
    compromised-renderer user-activation bypasses are also out of scope.
  * **In scope:** Normal (non-compromised) web JS bypassing the
    once-per-navigation limit (see https://crbug.com/40072274) or opening
    unbounded top-level tabs via `Clients.openWindow()`.
* **`Permissions-Policy` delegation (`allow="payment"`):**
  * **Out of scope:** Chrome blocks cross-origin iframes from calling payment
    APIs by default. Adding `allow="payment"` is how a merchant intentionally
    lets an embedded cross-origin iframe (such as a third-party embedded pay
    button) call the Payment Request API (including Payment Handlers and SPC).
  * **In scope:** Cross-origin iframes invoking payments without
    `allow="payment"`, or restricted iframes impersonating the hosting site.
* **SPC assertions without an active checkout:**
  * **Out of scope:** A Relying Party only accepts a signature when it is
    actively expecting a checkout and verifies its own challenge and the signed
    origins in `clientDataJSON`. Generating a signed SPC assertion outside an
    active checkout is therefore not a vulnerability on its own, and signing
    both the displayed `payeeOrigin` and `topOrigin` in `clientDataJSON` is
    intentional. Malicious Relying Parties abusing their own enrolled users are
    also out of scope outside of `rpId` enrollment validation.
  * **In scope:** Showing different transaction details on screen than Chrome
    signs, or bypassing `rpId` enrollment validation.
* **Browser Bound Keys (BBKs) vs. passkeys:**
  * **Out of scope:** A WebAuthn passkey is what authenticates the user, while a
    BBK is an extra device-binding key that proves the checkout happened in the
    same browser and device. Because BBKs are not an authentication boundary,
    signing with a BBK without user verification and pruning stale BBKs when the
    user clears cookies are both working as intended.
  * **In scope:** Cross-origin BBK disclosure or bypassing WebAuthn passkey user
    verification itself.
* **Just-In-Time (JIT) Payment Handler installation:**
  * **Out of scope:** Automatically installing a Web-based Payment Handler when
    invoked during `PaymentRequest.show()` is intentional. A payment provider
    must explicitly opt in by serving a same-origin `Link` header
    (`rel="payment-method-manifest"`) pointing to its manifest (see
    https://crbug.com/40936265), so arbitrary websites cannot be turned into
    Payment Handlers without consent. Origins that allow untrusted users to
    control HTTP `Link` response headers on their own origin are out of scope.
    Keeping that handler installed across merchants is a known, accepted privacy
    trade-off.
  * **In scope:** Installing a Payment Handler without a valid same-origin
    manifest opt-in, installing when Payment Handlers permission is blocked, or
    registering a Service Worker outside the manifest's origin.
* **Same-site manifest redirects:**
  * **Out of scope:** During payment manifest discovery, Chrome intentionally
    allows up to 3 redirects within the same site (such as `a.pay.example` to
    `b.pay.example`) while blocking cross-site redirects.
  * **In scope:** Following cross-site redirects, exceeding the 3-redirect
    limit, following redirects on the web app manifest fetch, or leaking
    cross-origin redirect URLs in error messages.

## Reporting

Report security issues through
[Chrome VRP](https://bughunters.google.com/report/vrp). Before filing, review
[Security for Agents](/docs/security/security-for-agents.md) and the
[Severity Guidelines](/docs/security/severity-guidelines.md).

## Further Documentation

* [/content/SECURITY.md](/content/SECURITY.md): Site Isolation, compromised
  renderers, and user-activation policy.
* [/android_webview/SECURITY.md](/android_webview/SECURITY.md): Android WebView
  host-app trust model.
* [Web Platform Security Guidelines](/docs/security/web-platform-security-guidelines.md):
  Chromium guidance for web-facing APIs.
