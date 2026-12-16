# Container Timing Changes in Chrome 160

## Attribute paints and create PerformanceContainerTiming entries at paint time

Chrome 160 moves Container Timing paint attribution and `PerformanceContainerTiming` entry creation from presentation time to paint time, matching Element Timing and the updated [Container Timing specification](https://github.com/w3c/container-timing/pull/88).

Previously, paints were attributed through the container tree when presentation feedback arrived, so DOM mutations, attribute edits, or element removals between paint and presentation could alter or drop the entry, and entries captured the `navigationId` active at presentation rather than paint. Starting in Chrome 160, Chrome resolves container roots, updates painted regions, and creates entries at the end of paint, then fills in `paintTime`, `presentationTime`, and the paint-time `navigationId` when presentation completes. Removing or changing `containertiming`, or disconnecting a container root after paint, no longer alters entries already created for that paint.

References:

- Spec discussion and PR: [w3c/container-timing#87](https://github.com/w3c/container-timing/issues/87), [w3c/container-timing#88](https://github.com/w3c/container-timing/pull/88)
- Source change: [crrev.com/c/8713905](https://chromium-review.googlesource.com/c/chromium/src/+/8713905)
- Issue: [crbug.com/535107494](https://crbug.com/535107494)

### How does this affect a site's metrics?

- **No change to CrUX field scores**: Container Timing remains an experimental / Origin Trial web-exposed API.
- **More accurate RUM entries under dynamic DOM updates**: Container paints committed before a rapid DOM or attribute mutation are now consistently reported with their painted state at paint time instead of being altered or dropped at presentation.

---

## Stop recording paints per container root after user input or scroll

Chrome 160 aligns Container Timing with the [specification's input-stopping behavior](https://github.com/w3c/container-timing/pull/79): each container root stops recording new paints after the first user input or scroll that occurs following that container root's first paint.

Previously, Container Timing continued emitting entries for a container root throughout the lifetime of the page, including for updates caused by later scrolling or user interactions. Starting in Chrome 160:

- Once a user interacts or scrolls after a container root's first paint, subsequent paints within that container root are ignored.
- Container roots that first paint *after* an earlier interaction still record normally until the next user input or scroll after their own first paint.
- Paints committed before an input or scroll remain reported even if the frame is presented afterward.

References:

- Spec discussion and PR: [w3c/container-timing#79](https://github.com/w3c/container-timing/pull/79), [w3c/container-timing#13](https://github.com/w3c/container-timing/issues/13)
- Source changes: [crrev.com/c/8631557](https://chromium-review.googlesource.com/c/chromium/src/+/8631557), [crrev.com/c/8713907](https://chromium-review.googlesource.com/c/chromium/src/+/8713907)
- Issue: [crbug.com/469984386](https://crbug.com/469984386)

### How does this affect a site's metrics?

- **No change to CrUX field scores**: Container Timing is not part of CrUX Core Web Vitals.
- **Lower final container paint timestamps and fewer late entries in RUM**: Pages with post-interaction or post-scroll visual updates inside a container will no longer receive late `PerformanceContainerTiming` entries for that container after user input, bringing container load completion timestamps in line with LCP's stop-on-input semantics while still supporting containers mounted after earlier interactions.

---

## Restrict container roots to HTML elements and align PerformanceContainerTiming.size type

Chrome 160 makes two WebIDL and specification conformance updates to Container Timing:

- **HTML-only container roots**: The `containertiming` and `containertimingignore` attributes are now reflected on `HTMLElement` rather than `Element`, and `PerformanceContainerTiming.rootElement` is typed as `HTMLElement?`. Only HTML elements act as container roots or ignore boundaries (for example, `<svg containertiming>` is no longer treated as a container root), while SVG and MathML descendants still contribute paints to enclosing HTML container roots (`lastPaintedElement` remains `Element?`).
- **Integer `size` type**: `PerformanceContainerTiming.size` changes from `double` to `unsigned long long` in WebIDL and `toJSON()`, matching the specification and `LargestContentfulPaint.size`.

References:

- Specification: [w3c.github.io/container-timing/](https://w3c.github.io/container-timing/)
- Source changes: [crrev.com/c/8793434](https://chromium-review.googlesource.com/c/chromium/src/+/8793434), [crrev.com/c/8794608](https://chromium-review.googlesource.com/c/chromium/src/+/8794608)
- Issues: [crbug.com/582381734](https://crbug.com/582381734), [crbug.com/582409899](https://crbug.com/582409899)

### How does this affect a site's metrics?

- **No change to CrUX field scores**: Container Timing is an experimental / Origin Trial API.
- **RUM coverage for non-HTML roots**: Pages that placed `containertiming` directly on non-HTML elements such as `<svg>` will no longer receive container entries for those roots; wrap them in an HTML element with `containertiming` instead. `entry.size` continues to report the same integer pixel area, now strictly typed as `unsigned long long`.
