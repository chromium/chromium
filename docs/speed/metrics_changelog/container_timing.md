# Container Timing Changelog

This is a list of changes to [Container Timing](https://w3c.github.io/container-timing/).

* Chrome 161
  * Metric definition improvement: [Align Container Timing image reporting with Paint Timing](2027_01_container_timing_2.md)
* Chrome 160
  * Metric definition improvement: [Attribute paints and create PerformanceContainerTiming entries at paint time](2027_01_container_timing.md)
  * Metric definition improvement: [Stop recording paints per container root after user input or scroll](2027_01_container_timing.md)
  * Metric definition improvement: [Restrict container roots to HTML elements and align PerformanceContainerTiming.size type](2027_01_container_timing.md)
  * Metric bug fix: Count `container` entries dropped when the performance timeline buffer is full in `droppedEntriesCount` ([8794789](https://chromium-review.googlesource.com/c/chromium/src/+/8794789)).
* Chrome 159
  * Metric definition improvement: Emit `PerformanceContainerTiming` entries once per presented frame and buffer them regardless of whether a `PerformanceObserver` is registered ([8677963](https://chromium-review.googlesource.com/c/chromium/src/+/8677963)).
  * Metric bug fix: Drop a container root's painted region record when the element is disconnected so reinserted roots emit fresh entries ([8677582](https://chromium-review.googlesource.com/c/chromium/src/+/8677582)).
  * Metric definition improvement: Remove the deprecated `containertiming-ignore` attribute spelling; only `containertimingignore` is recognized ([8704876](https://chromium-review.googlesource.com/c/chromium/src/+/8704876)).
* Chrome 158
  * Metric bug fix: Return `null` from `PerformanceContainerTiming.rootElement` and `lastPaintedElement` if the node belongs to or was adopted into a different document ([8575497](https://chromium-review.googlesource.com/c/chromium/src/+/8575497)).
* Chrome 155
  * Metric definition improvement: Report the largest element painted since the previous entry (by clipped visual area) in `lastPaintedElement`, rather than the last element processed ([8274795](https://chromium-review.googlesource.com/c/chromium/src/+/8274795)).
* Chrome 153
  * Metric definition improvement: Change `PerformanceContainerTiming.name` from `"container-paints"` to the empty string `""` to align with the specification ([8138964](https://chromium-review.googlesource.com/c/chromium/src/+/8138964)).
  * Metric definition improvement: Rename the `containertiming-ignore` HTML attribute to `containertimingignore`, deprecating the dashed spelling with a console warning ([8166600](https://chromium-review.googlesource.com/c/chromium/src/+/8166600)).
* Chrome 148
  * Launch feature: Enable third-party Origin Trial support for Container Timing ([7705034](https://chromium-review.googlesource.com/c/chromium/src/+/7705034)).
* Chrome 147
  * Launch feature: [Enable Origin Trial for Container Timing](2026_04_container_timing.md)
* Chrome 146
  * Metric definition improvement: Report paints of images declared in CSS pseudo-element `content` properties, attributing `lastPaintedElement` to the originating element ([6656960](https://chromium-review.googlesource.com/c/chromium/src/+/6656960)).
* Chrome 145
  * Launch feature: Implement `PaintTimingMixin` (`paintTime` and `presentationTime`) on `PerformanceContainerTiming` ([7150902](https://chromium-review.googlesource.com/c/chromium/src/+/7150902)).
* Chrome 144
  * Metric definition improvement: Expose `rootElement` on `PerformanceContainerTiming` entries ([7150899](https://chromium-review.googlesource.com/c/chromium/src/+/7150899)).
  * Metric definition improvement: Remove `containertiming-nesting` so nested container roots always propagate paints transparently to ancestor container roots ([7150900](https://chromium-review.googlesource.com/c/chromium/src/+/7150900)).
  * Metric definition improvement: Allow combining `containertiming` and `containertiming-ignore` on the same element to record paints for that container while blocking upward propagation to ancestor container roots ([7150901](https://chromium-review.googlesource.com/c/chromium/src/+/7150901)).
* Chrome 142
  * Metric bug fix: Drop existing container timing records when an element's `containertiming` attribute is removed or changed to a different identifier ([6516691](https://chromium-review.googlesource.com/c/chromium/src/+/6516691)).
* Chrome 141
  * Launch feature: Add experimental `containertiming-nesting` attribute supporting non-propagating, transparent, and shadowed nesting policies ([6270778](https://chromium-review.googlesource.com/c/chromium/src/+/6270778); later removed in Chrome 144).
* Chrome 139
  * Launch feature: Add experimental `containertiming-ignore` attribute to exclude subtrees from ancestor container timing propagation ([6270777](https://chromium-review.googlesource.com/c/chromium/src/+/6270777)).
* Chrome 137
  * Launch feature: Add `buffered: true` `PerformanceObserver` buffering support for `container` entries ([6270776](https://chromium-review.googlesource.com/c/chromium/src/+/6270776)).
* Chrome 136
  * Launch feature: Add experimental `PerformanceContainerTiming` API (`entryType: "container"`) with image and text paint tracking behind the `ContainerTiming` experimental flag ([5713794](https://chromium-review.googlesource.com/c/chromium/src/+/5713794), [6268796](https://chromium-review.googlesource.com/c/chromium/src/+/6268796), [6268797](https://chromium-review.googlesource.com/c/chromium/src/+/6268797), [6268798](https://chromium-review.googlesource.com/c/chromium/src/+/6268798)).
* Chrome 135
  * Launch feature: Introduce the experimental `containertiming` HTML attribute behind the `ContainerTiming` flag ([6268795](https://chromium-review.googlesource.com/c/chromium/src/+/6268795)).
