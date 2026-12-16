# Largest Contentful Paint and Soft Navigation Heuristics Changes in Chrome 156

## Bypass LCP and `InteractionContentfulPaint` minimum entropy check for non-CORS cross-origin images

Chrome 156 limits the Largest Contentful Paint (LCP) and `InteractionContentfulPaint` low-entropy image filter to resources that pass a CORS same-origin check.

Since Chrome 112, Chrome ignored low-entropy images (at or below 0.05 bits per pixel, such as solid-color placeholders or simple gradients) when selecting LCP candidates. Because entropy is computed from the encoded image byte size divided by its display area, applying this filter to cross-origin `no-cors` images could allow a page to infer cross-origin resource sizes by observing whether an image became an LCP candidate.

Starting in Chrome 156, Chrome applies the minimum entropy check only to CORS-same-origin images and videos. Cross-origin images and videos loaded without CORS bypass the entropy check and remain eligible as LCP and `InteractionContentfulPaint` candidates regardless of bits per pixel.

References:

- Source change: [crrev.com/c/8423520](https://chromium-review.googlesource.com/c/chromium/src/+/8423520)
- Issue: [crbug.com/502288792](https://crbug.com/502288792)

### How does this affect a site's metrics?

- **Potential CrUX and RUM LCP / `InteractionContentfulPaint` shifts on pages with large low-entropy non-CORS cross-origin images**: Sites whose largest cross-origin image is loaded without CORS and has low entropy (<= 0.05 bpp) will now see that image qualify as an LCP and `InteractionContentfulPaint` candidate in both CrUX/UKM and RUM `PerformanceObserver`.
  - **Decrease (improve)**: If an early-loading large low-entropy cross-origin placeholder or banner now qualifies as LCP instead of a later-loading smaller element, reported LCP decreases.
  - **Increase (regress)**: If a slow-loading large low-entropy cross-origin image (such as a large simple background graphic) now displaces an earlier text or image candidate, reported LCP increases.
- **No change for same-origin or CORS-enabled images**: Sites serving same-origin images or cross-origin images with `crossorigin` / CORS headers continue to apply the existing low-entropy filter and are unaffected.

---

## Exclude Android WebView default video poster images from Paint Timing

Chrome 156 excludes Android WebView's default `<video>` poster image from Paint Timing, preventing it from being reported as an LCP, `InteractionContentfulPaint`, or Element Timing candidate.

Previously, when a `<video>` element inside Android WebView lacked an explicit `poster` attribute, WebView painted an internal default poster resource that could qualify as an LCP or `InteractionContentfulPaint` candidate and expose an internal poster URL. Starting in Chrome 156, Paint Timing filters out default video poster images. Chrome 160 ([crrev.com/c/8804264](https://chromium-review.googlesource.com/c/chromium/src/+/8804264)) further preserves this suppression when a `<video>` element is adopted into another document.

References:

- Source changes: [crrev.com/c/8422585](https://chromium-review.googlesource.com/c/chromium/src/+/8422585), [crrev.com/c/8804264](https://chromium-review.googlesource.com/c/chromium/src/+/8804264) (adoption follow-up in Chrome 160)
- Issue: [crbug.com/497433155](https://crbug.com/497433155)

### How does this affect a site's metrics?

- **No change to CrUX field scores on Chrome desktop or Android browser**: Chrome's standard desktop and mobile browsers do not inject WebView default poster images.
- **Potential LCP increase (regression) in Android WebView RUM**: On pages rendered in Android WebView where the largest element is a `<video>` without a `poster` attribute, `LargestContentfulPaint` and `InteractionContentfulPaint` will no longer trigger on the default poster placeholder and will instead wait for the first video frame or another visible element. Reported LCP values may increase while better reflecting actual visible content.
