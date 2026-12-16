# Container Timing Changes in Chrome 147

## Enable Origin Trial for Container Timing

Chrome 147 enables Origin Trial support for the experimental [Container Timing API](https://w3c.github.io/container-timing/).

Container Timing lets developers measure when an annotated DOM subtree (such as a page section, widget, or UI component) paints its visible content, extending single-element measurement beyond Largest Contentful Paint (LCP) and Element Timing. Sites participating in the Origin Trial can annotate container root elements with the `containertiming="<identifier>"` HTML attribute (and opt subtrees out with `containertiming-ignore`, later renamed to `containertimingignore`) and observe `PerformanceContainerTiming` entries via `PerformanceObserver` with `entryType: "container"`.

At Origin Trial launch, each `PerformanceContainerTiming` entry exposes `identifier`, `rootElement`, `lastPaintedElement`, `size`, `intersectionRect`, `firstRenderTime`, and `PaintTimingMixin` (`paintTime` and `presentationTime`), with `buffered: true` observer support.

Third-party Origin Trial support was added in Chrome 148 ([crrev.com/c/7705034](https://chromium-review.googlesource.com/c/chromium/src/+/7705034)).

References:

- ChromeStatus: [chromestatus.com/feature/5110962817073152](https://chromestatus.com/feature/5110962817073152)
- Specification: [w3c.github.io/container-timing/](https://w3c.github.io/container-timing/)
- Source change: [crrev.com/c/7548784](https://chromium-review.googlesource.com/c/chromium/src/+/7548784)
- Issue: [crbug.com/382422286](https://crbug.com/382422286)

### How does this affect a site's metrics?

- **No change to CrUX field scores**: Container Timing is an experimental web-exposed API available via Origin Trial or flags and does not affect CrUX Core Web Vitals.
- **New RUM capability for enrolled origins**: Sites enrolled in the Container Timing Origin Trial can measure component-level paint completion in the field using `PerformanceObserver({ type: "container", buffered: true })`.
