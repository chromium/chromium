# Container Timing Changes in Chrome 161

## Align Container Timing image reporting with Paint Timing

Chrome 161 moves Container Timing from observing Element Timing to reading directly from Chrome's shared Paint Timing pipeline. Text reporting is unchanged, while image and video reporting now follows Paint Timing's shared image-tracking rules:

- **Video first frames and broken images**: The first painted frame of a `<video>` element now counts toward container timing, and broken images are dropped.
- **Hidden-document reveals**: When an `<html>` element transitions from `opacity: 0` to visible, only the largest previously ignored image counts, matching existing text behavior.
- **Document background images**: A `<body>` background image (when `<html>` has its own background) and `<body>` or `<html>` pseudo-element background images are no longer reported.
- **Initially invisible images**: An image painted with no visible area is no longer consumed with an empty rectangle; it counts once it becomes visible.

References:

- Source change: [crrev.com/c/8802118](https://chromium-review.googlesource.com/c/chromium/src/+/8802118)
- Issue: [crbug.com/559075199](https://crbug.com/559075199)

### How does this affect a site's metrics?

- **No change to CrUX field scores**: Container Timing is an experimental / Origin Trial API and does not affect CrUX Core Web Vitals.
- **Updated image and video reporting in RUM**: Enrolled origins may see new `PerformanceContainerTiming` entries for first `<video>` frames and images that start invisible before becoming visible. Broken images, non-largest images revealed when `<html>` leaves `opacity: 0`, `<body>` background images when `<html>` has its own background, and `<body>` or `<html>` pseudo-element background images no longer trigger entries, which can lower reported `size` or change `lastPaintedElement` on affected containers.
