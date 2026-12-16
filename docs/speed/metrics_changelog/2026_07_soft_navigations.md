# Soft Navigation Heuristics Changes in Chrome 151

## Enable Soft Navigation Heuristics and InteractionContentfulPaint by default

Chrome 151 enables Soft Navigation Heuristics and related web performance APIs by default, promoting them out of Origin Trial and experimental flags.

Sites can now observe single-page application (SPA) soft navigations and interaction-driven contentful paints directly via `PerformanceObserver` without an Origin Trial token or command-line flag:

- `PerformanceSoftNavigation` (`entryType: "soft-navigation"`): emitted when a user interaction triggers a same-document URL change (including `pushState`, `replaceState`, and Navigation API / history traversals) and a contentful DOM paint meeting the heuristic threshold. Exposes `navigationType`, `interactionId`, `getLargestInteractionContentfulPaint()`, and `PaintTimingMixin` (`paintTime`, `presentationTime`).
- `InteractionContentfulPaint` (`entryType: "interaction-contentful-paint"`): emitted for contentful paints attributable to any user interaction (even without a URL change), wrapping the corresponding `LargestContentfulPaint` entry on `largestContentfulPaint` alongside `interactionId` and `PaintTimingMixin`.
- `PerformanceEntry.navigationId`: numeric identifier linking performance entries to the initial document navigation or a subsequent soft navigation.

References:

- Intent to Ship: [blink-dev thread](https://groups.google.com/a/chromium.org/g/blink-dev/c/BfSsaY2b_y8)
- Source changes: [crrev.com/c/8012372](https://chromium-review.googlesource.com/c/chromium/src/+/8012372) (enable by default), [crrev.com/c/8375761](https://chromium-review.googlesource.com/c/chromium/src/+/8375761) (flag cleanup in Chrome 155)
- Issues: [crbug.com/527074426](https://crbug.com/527074426), [crbug.com/40229587](https://crbug.com/40229587)

### How does this affect a site's metrics?

- **No change to hard-navigation CrUX field scores**: Enabling these web-exposed APIs does not change existing hard-navigation CrUX LCP, INP, CLS, or FCP scores.
- **Full RUM availability**: RUM libraries and analytics scripts can observe `"soft-navigation"` and `"interaction-contentful-paint"` entries and group entries by `PerformanceEntry.navigationId` across all Chrome users without enrolling in an Origin Trial.
