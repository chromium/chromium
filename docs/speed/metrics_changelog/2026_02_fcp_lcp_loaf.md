# FCP, LCP, and LoAF Changes in Chrome 145

## Ship PaintTimingMixin exposing paintTime and presentationTime

Chrome 145 enables [`PaintTimingMixin`](https://w3c.github.io/paint-timing/#PaintTimingMixin) by default, adding two new timestamp properties across paint-related performance entries:

- `paintTime` (`DOMHighResTimeStamp`): the interoperable timestamp recorded when the rendering update finishes painting, before compositor presentation.
- `presentationTime` (`DOMHighResTimeStamp?`): the implementation-specific timestamp when the painted frame is presented on screen (or `null` when unavailable, such as for non-rendering LoAF entries).

`PaintTimingMixin` applies to `PerformancePaintTiming` (`first-paint` and `first-contentful-paint`), `LargestContentfulPaint`, `PerformanceLongAnimationFrameTiming`, and `PerformanceElementTiming`.

Previously, these entries exposed only Chrome's presentation-based timestamps (`startTime` or `renderTime`), making cross-browser comparisons harder when other engines report pre-presentation paint times. Exposing both `paintTime` and `presentationTime` gives developers a consistent baseline across browsers while preserving Chrome's presentation timestamp visibility.

References:

- ChromeStatus: [chromestatus.com/feature/5162859838046208](https://chromestatus.com/feature/5162859838046208)
- Source change: [crrev.com/c/7224616](https://chromium-review.googlesource.com/c/chromium/src/+/7224616)
- Issue: [crbug.com/378827535](https://crbug.com/378827535)

### How does this affect a site's metrics?

- **No change to CrUX field scores**: CrUX FCP and LCP continue to measure frame presentation timestamps and remain unchanged.
- **No change to existing RUM timestamps**: Existing `startTime`, `renderTime`, and `duration` properties on `PerformancePaintTiming`, `LargestContentfulPaint`, and `PerformanceLongAnimationFrameTiming` entries are unchanged.
- **New diagnostic granularity in RUM**: RUM scripts can read `paintTime` and `presentationTime` directly to compare paint-phase timing across browsers or separate main-thread paint completion from compositor presentation delay.
