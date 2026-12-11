# WebView GuestView Security Notes (`//extensions/browser/guest_view/web_view`)

This document supplements [Security for Agents][sec-agents],
[Extensions Security][ext-sec], and the
[Extensions Security FAQ][ext-sec-faq] with component-specific threat model
guidance for `<webview>` and `<controlledframe>`.

## Content Script Visibility Is Not a Security Boundary

The content script visibility guidance in [Extensions Security][ext-sec] applies
to `<webview>` and `<controlledframe>` content scripts (including scripts
registered via `addContentScripts()`). In particular, content script delivery
does **not** isolate separate `<webview>` or `<controlledframe>` instances from
each other or keep guest script source code or metadata confidential from any
renderer process in the same `BrowserContext` (guest or non-guest).

[sec-agents]: /docs/security/security-for-agents.md
[ext-sec]: /extensions/SECURITY.md
[ext-sec-faq]: /extensions/docs/security_faq.md
