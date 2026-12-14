# Security Model for Blink Timing APIs (`//third_party/blink/renderer/core/timing`)

Security boundaries, threat model, and explicit non-bugs for Blink's web
performance APIs (HR-Time, Performance Timeline, Resource Timing, Navigation
Timing, Event Timing, Long Animation Frames).

## Scope

Applies to `//third_party/blink/renderer/core/timing/` (excluding `*_test.cc`),
and to timing collection / filtering interactions in:

- `//third_party/blink/renderer/core/frame/animation_frame_timing_monitor.{cc,h}`
- `//third_party/blink/renderer/core/html/html_frame_owner_element.cc`
- `//third_party/blink/renderer/core/loader/document_loader.cc`
- `//third_party/blink/renderer/platform/loader/fetch/resource_timing_utils.cc`
- `//content/browser/renderer_host/navigation_request.cc`
  (`parent_resource_timing_access`)

## Threat Model

- **Process & Sandbox:** Runs C++ in the sandboxed Renderer process (lowest
  privilege) on untrusted web inputs (JS calls, `PerformanceObserver`, DOM/frame
  mutations), consuming trusted timing metadata and `ParentResourceTimingAccess`
  decisions from the Browser process and Network Service.
- **Compromised Renderer:** Does **not** defend against a compromised Renderer.
  This code enforces web-exposed same-origin and `Timing-Allow-Origin` (TAO)
  boundaries; process isolation is enforced by Site Isolation and the Browser.

## Spec Alignment & Evaluation

Before filing or fixing a timing security issue, **check the implementation
branch against the relevant specification**
([Resource Timing](https://w3c.github.io/resource-timing/),
[Long Animation Frames](https://w3c.github.io/long-animation-frames/),
[Fetch](https://fetch.spec.whatwg.org/#create-an-opaque-timing-info),
[HTML](https://html.spec.whatwg.org/), [HR-Time](https://w3c.github.io/hr-time/)):

- **Implementation diverges from spec:** Fix the implementation bug in Chromium.
- **Implementation matches spec:** Any web-observable security fix requires
  checking the spec and, where appropriate, a corresponding spec PR rather than
  landing Chromium-only ad-hoc heuristics (and non-tentative WPTs must match
  specified behavior).

## Core Security Mechanisms (In Scope)

- **Timing-Allow-Origin (TAO):** Cross-origin fetches default to opaque timing
  info (zeroed network timestamps, body/transfer sizes, `nextHopProtocol`,
  `serverTiming`, and Service Worker static router fields). Detailed timing is
  exposed only when the response (and any cross-origin redirect chain) passes
  the Fetch timing allow check via `Timing-Allow-Origin`. Exposing TAO-gated
  fields when the check fails is in scope.
- **Time coarsening (`TimeClamper`):** Web-exposed monotonic timestamps are
  coarsened and jittered (100 µs by default; 5 µs when cross-origin isolated) to
  mitigate microarchitectural and cross-origin timing attacks. Durations must not
  be coarsened directly; instead, coarsen the underlying timestamps before
  computing differences (e.g., via `Performance::ClampTimeResolution()` or
  `Performance::MonotonicTimeToDOMHighResTimeStamp()`). Bypassing `TimeClamper`
  or coarsening durations directly instead of their underlying timestamps is in
  scope.
- **Cross-origin `no-cors` resources and scripts:** Cross-origin `no-cors`
  responses (classic `<script>`, `<img>`, `<link>`, `<iframe>`, etc.) are opaque
  and must not expose response metadata (`responseStatus`, `contentType`,
  redirect target URLs, body sizes) or internal script details (such as source
  locations, function names, or `sourceURL` in Long Animation Frames /
  `PerformanceScriptTiming`, or stack frames/URLs in JS Self-Profiling /
  `Profiler`) without CORS opt-in (or TAO where specified by Fetch / Resource
  Timing). Leaking such details for opaque resources or scripts is in scope.
- **Cross-origin image `renderTime` (LCP / Element Timing):** Cross-origin
  images without TAO must not expose `renderTime` (`PaintTimingMixin`), to avoid
  leaking paint/decode timing of opaque images.
- **Cross-origin frame boundaries (LoAF, Long Tasks, BFCache, Navigation
  Timing):**
  - Long Tasks and LoAF must not expose cross-origin frame URLs or cross-origin
    script attribution, even when frames share a renderer process.
  - BFCache `NotRestoredReasons` must mask cross-origin subframe URLs, `id`,
    `name`, and specific blocking reasons per the HTML spec.
  - Navigation Timing must not expose `unloadEventStart`/`unloadEventEnd` or
    redirect timings across cross-origin previous documents or redirect hops.

## Out of Scope (Non-Bugs)

Additive to
[//docs/security/security-for-agents.md](https://chromium.googlesource.com/chromium/src/+/HEAD/docs/security/security-for-agents.md)
and
[//docs/security/rules.md](https://chromium.googlesource.com/chromium/src/+/HEAD/docs/security/rules.md):

- **Cross-origin `iframe.src` probing and iframe fallback vs. TAO asymmetry:**
  Mutating `iframe.src` (e.g., with a `#fragment`) to infer a cross-origin
  iframe's URL or same-document vs. cross-document outcome via differences
  between a zero-detail fallback entry
  (`HTMLFrameOwnerElement::ReportFallbackResourceTimingIfNeeded()`) and a
  TAO-enabled entry (`HTMLFrameOwnerElement::AddResourceTiming()`) is **not** an
  actionable vulnerability. Probing via `iframe.src` is inherently unreliable
  and already distinguishable through many unrelated signals (caching,
  redirects, network latency, destructive navigation on a miss, `window.length`,
  or the 100 ms synthetic `load` delay in `DocumentLoader`). Detailed timing
  also requires a cross-origin frameable document that explicitly opts in via
  TAO, whereas a same-document navigation performs no fetch and therefore has no
  response/TAO header to evaluate.
- **Absence of a `load` event or Resource Timing entry for an iframe:**
  Distinguishing cross-origin iframe responses by whether a `load` event or
  `PerformanceResourceTiming` entry is emitted at all (e.g., `204 No Content`,
  `205 Reset Content`, `Content-Disposition: attachment` downloads, or
  aborted/canceled navigations) is out of scope. Fallback timing is tied to
  `DispatchLoad()`, so a missing entry only mirrors the already-observable
  absence of the DOM `load` event.
- **Coarse DOM-observable timing:** `startTime` and `responseEnd` on opaque or
  fallback entries mirror the interval already observable via `performance.now()`
  around `load`/`error` events and are accepted residual risks.
- **Main-thread contention in Long Tasks / LoAF:** Observing coarse task or
  frame delays when two frames happen to share a renderer process is already
  observable via `requestAnimationFrame` / `setTimeout` and is out of scope as
  long as cross-origin attribution and metadata are not leaked.
- **Compromised renderer bypasses:** Bypassing TAO filtering,
  `ParentResourceTimingAccess`, or `TimeClamper` from an already-compromised
  renderer process.

## Reporting

Review
[Security for Agents](https://chromium.googlesource.com/chromium/src/+/HEAD/docs/security/security-for-agents.md)
and
[Severity Guidelines](https://chromium.googlesource.com/chromium/src/+/HEAD/docs/security/severity-guidelines.md)
before filing. Report in-scope issues via
[Chrome VRP](https://bughunters.google.com/report/vrp) under
[Blink>PerformanceAPIs](https://issues.chromium.org/issues?q=status:open%20componentid:1456231&s=created_time:desc).
