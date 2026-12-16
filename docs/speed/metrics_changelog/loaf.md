# Long Animation Frames Changelog

This is a list of changes to [Long Animation Frames (LoAF)](https://developer.chrome.com/docs/web-platform/long-animation-frames).

* Chrome 161
  * Metric definition improvement: [Coarsen LoAF task, style, and layout duration intervals at the source](2027_01_loaf.md)
  * Metric bug fix: [Origin-filter firstUIEventTimestamp across local-root subframes](2027_01_loaf.md)
* Chrome 160
  * Metric bug fix: Attribute `resolve-promise` and `reject-promise` `PerformanceScriptTiming` entries to the resolver's realm and origin rather than the enclosing task's frame ([8815787](https://chromium-review.googlesource.com/c/chromium/src/+/8815787)).
  * Metric bug fix: Do not expose `//# sourceURL=` comments in `PerformanceScriptTiming.sourceURL` for opaque (no-CORS cross-origin) scripts ([8860153](https://chromium-review.googlesource.com/c/chromium/src/+/8860153)).
* Chrome 159
  * Metric bug fix: Return `null` from `PerformanceScriptTiming.window` after the script's window is detached, matching the W3C specification ([8693605](https://chromium-review.googlesource.com/c/chromium/src/+/8693605)).
* Chrome 158
  * Launch feature: [Expose styleDuration, layoutDuration, forcedStyleDuration, and forcedLayoutDuration](2026_11_loaf.md)
* Chrome 157
  * Metric bug fix: Redact `sourceCharPosition` for opaque cross-origin scripts in promise attribution ([8421802](https://chromium-review.googlesource.com/c/chromium/src/+/8421802)).
* Chrome 152
  * Metric bug fix: Clamp timestamp resolution of `duration` for non-rendering LoAF entries ([8040052](https://chromium-review.googlesource.com/c/chromium/src/+/8040052)).
* Chrome 150
  * Metric bug fix: Unwrap nested `.bind()` chains so opaque double-bound functions do not expose `sourceFunctionName` ([7864061](https://chromium-review.googlesource.com/c/chromium/src/+/7864061)).
* Chrome 149
  * Metric bug fix: Clamp LoAF and script duration attributes (`blockingDuration`, `forcedStyleAndLayoutDuration`, `pauseDuration`, and `PerformanceScriptTiming.duration`) to standard timer resolution ([7749166](https://chromium-review.googlesource.com/c/chromium/src/+/7749166)).
* Chrome 145
  * Launch feature: [Ship PaintTimingMixin exposing paintTime and presentationTime](2026_02_fcp_lcp_loaf.md)
  * Launch feature: [Expose sourceCharPosition for promise-resolver script entries](2026_02_loaf.md)
* Chrome 134
  * Metric bug fix: Attribute `requestIdleCallback` idle tasks as frame tasks in LoAF reporting ([6185900](https://chromium-review.googlesource.com/c/chromium/src/+/6185900)).
  * Metric bug fix: Correctly attribute cross-origin `postMessage` message event tasks in LoAF reporting ([6190632](https://chromium-review.googlesource.com/c/chromium/src/+/6190632)).
* Chrome 133
  * Metric definition improvement: [Measure LoAF rendering end time before paint](2025_02_loaf.md)
  * Metric bug fix: Measure promise-resolver script attribution while a rendering update is pending ([6023486](https://chromium-review.googlesource.com/c/chromium/src/+/6023486)).
  * Metric bug fix: Convert LoAF timestamps to `DOMHighResTimeStamp` at entry creation for consistent values across repeated property reads ([6097466](https://chromium-review.googlesource.com/c/chromium/src/+/6097466)).
* Chrome 132
  * Metric definition improvement: Remove unused `"execute-script"` value from the `ScriptInvokerType` WebIDL enum to match the specification ([5969043](https://chromium-review.googlesource.com/c/chromium/src/+/5969043)).
* Chrome 131
  * Metric bug fix: Filter out non-web script URL schemes (such as `chrome-extension://`) for `event-listener` entries consistently with other invoker types ([5929844](https://chromium-review.googlesource.com/c/chromium/src/+/5929844)).
* Chrome 129
  * Metric definition improvement: Expose pre-redirect `sourceURL` for `no-cors` cross-origin scripts per the W3C specification ([5790364](https://chromium-review.googlesource.com/c/chromium/src/+/5790364)).
* Chrome 128
  * Metric bug fix: Report Long Animation Frames for input handling tasks even when they do not schedule a render ([5677195](https://chromium-review.googlesource.com/c/chromium/src/+/5677195)).
* Chrome 123
  * Launch feature: [Launch Long Animation Frames API](2024_03_loaf.md)
