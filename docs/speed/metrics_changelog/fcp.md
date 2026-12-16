# First Contentful Paint Changelog

This is a list of changes to [First Contentful Paint](https://web.dev/fcp).

* Chrome 160
  * Metric definition improvement: Use `SurfaceControl` completion callbacks for more accurate presentation timestamps on Android WebView (no CrUX impact) ([8816065](https://chromium-review.googlesource.com/c/chromium/src/+/8816065)).
* Chrome 159
  * Metric bug fix: Clear buffered `first-paint` and `first-contentful-paint` entries when a same-origin navigation reuses an initial empty `about:blank` document's `Window` ([8688069](https://chromium-review.googlesource.com/c/chromium/src/+/8688069)).
* Chrome 156
  * Metric bug fix: Defer reporting content previously ignored under `opacity: 0` on the document root until the start of paint so nodes removed before painting do not trigger FCP ([8464216](https://chromium-review.googlesource.com/c/chromium/src/+/8464216)).
* Chrome 154
  * Metric bug fix: Ignore out-of-lifecycle paints (such as printing and drag-image rendering) during paint timing so they do not trigger FCP ([8262301](https://chromium-review.googlesource.com/c/chromium/src/+/8262301)).
* Chrome 145
  * Launch feature: [Ship PaintTimingMixin exposing paintTime and presentationTime](2026_02_fcp_lcp_loaf.md)
* Chrome 144
  * Metric bug fix: Record FCP for images when document opacity transitions from `0` to non-zero even after user input, matching text behavior ([7164696](https://chromium-review.googlesource.com/c/chromium/src/+/7164696)).
* Chrome 126
  * Launch feature: [Enable NewPresentationFeedbackTimeStamps on Mac to improve the accuracy of the frame display time](2024_06_inp_lcp_fcp.md)
* Chrome 111
  * Implementation optimizations: [Changes related to LCP, FCP and Paint Holding](2023_03_lcp_fcp.md)
* Chrome 102
  * Implementation issue: [Changes related to FCP and document opacity](2022_04_fcp.md)
* Chrome 99
  * Implementation optimizations: [Navigation optimizations and timeOrigin changes](2022_03_lcp_fcp.md)
* Chrome 94
  * Metric definition improvement: [Paint timing is only reported when the painted content
  is not under opacity:0](2021_07_fcp.md)
* Chrome 89
  * Metric definition improvement: [First Contentful Paint reported for quick tab switches](2020_11_fcp.md)
* Chrome 86
  * Metric definition improvements: [First Contentful Paint reported for videos, webgl2 canvases, and non-contentful SVG](2020_07_fcp.md)
* Chrome 84
  * Metric definition improvement: [First Contentful Paint not reported for opacity:0](2020_06_fcp.md)
* Chrome 77
  * Metric definition improvement: [First Contentful Paint ending switches from swap time to presentation time](2019_12_fcp.md)
  * Chrome performance regression: [First Contentful Paint regression (recovered in Chrome 78)](2019_12_fcp.md)
* Chrome 60
  * Metric exposed via API: [First Contentful Paint](https://web.dev/first-contentful-paint/) available via [Paint Timing API](https://w3c.github.io/paint-timing/#first-contentful-paint)
