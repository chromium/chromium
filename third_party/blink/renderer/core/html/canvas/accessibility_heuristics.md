# HTML Canvas Accessibility Heuristics

`HTMLCanvasAccessibilityManager::ComputeHeuristicResult()` determines whether
a `<canvas>` element needs automatic accessibility support (2D rendered text
run extraction and/or visual annotation) or already has author-managed
accessibility semantics.

The rules below are evaluated in precedence order. These heuristics and their
initial thresholds are still under study and will be improved based on
collected metrics. See Section 8 and `crbug.com/475512055` for details.

## 1. Ignored in the Accessibility Tree (`kIsIgnored`)

If the canvas `AXObject` is ignored (for example, `aria-hidden="true"`,
`display: none`, or `visibility: hidden`), automatic accessibility support is
suppressed.

## 2. Too Small (`kTooSmall`)

Canvases smaller than `10 x 10` CSS pixels in either width or height are
treated as decorative icons, spacers, or tracking pixels and are skipped.

The `10 x 10` threshold (`kMinPixelSizeForTextVisibility`) is an initial ad hoc
estimate for minimum readable text size. Unlabeled canvases below this size are
also marked ignored by `AXNodeObject::ComputeIsIgnored()` when
`kAccessibilityCanvas` is enabled.

## 3. HTML-in-Canvas (`kHasContentDrawable`)

Canvases using `content="drawable"` expose live DOM children directly in the
accessibility tree and do not need synthesized annotations.

## 4. Author Fallback DOM (`kHasFallbackContent`)

If the canvas contains child elements (such as `<button>`, `<a>`, or `<div>`),
those elements provide an author-supplied accessible fallback subtree. Plain
child text nodes (such as `"Your browser does not support canvas."`) are
legacy boilerplate and do not suppress automatic support.

## 5. Explicit and Reverse ARIA Semantics (`kHasAriaAttributes`)

Automatic support is suppressed when the canvas has non-empty, non-whitespace
values for `role`, `aria-label`, `aria-labeledby`, `aria-labelledby`,
`aria-describedby`, `aria-details`, `aria-roledescription`, or `title`, or when
another element targets the canvas with a reverse ARIA relation (`aria-owns`,
`aria-labeledby`, `aria-labelledby`, `aria-describedby`, `aria-controls`, or
`aria-details`).

Empty or whitespace-only attribute values (common in framework templates such as
`aria-label=""`) do not suppress automatic support.

## 6. Application-Managed Canvas Surfaces (`kManagedByApplication`)

Complex canvas-based editors and productivity suites (such as Google Docs,
Google Sheets, or similar custom-app canvas editors) often render their own
accessibility layer outside the `<canvas>` using an offscreen or visually
hidden active live region (`aria-live`) paired with an offscreen, visually
hidden, or focused text-input proxy (sometimes hosted in a same-origin child
`<iframe>`).

When `AXObjectCacheImpl::HasCustomAppA11yMechanism()` detects both signals in
the same-origin document tree, automatic canvas annotation is suppressed if
either:
- The `<canvas>` has an ancestor with `role="application"`, or
- The `<canvas>` is non-focusable and has `pointer-events: none` (indicating
  the canvas is a visual surface whose input and accessibility are routed
  through the app's own overlay/proxy).

### 6.1 Possible False Positives

This rule can suppress a canvas that still needs automatic accessibility:
- **Unrelated page-wide widgets:** `HasCustomAppA11yMechanism()` is scoped to
  the document tree, not to a single `<canvas>`. An unrelated offscreen active
  `aria-live` region (such as a status or toast announcer) paired with an
  unrelated focused or visually hidden text input (such as a focused search box)
  sets this flag for every canvas in the document. Any unrelated inaccessible
  canvas inside a `role="application"` wrapper, or any non-focusable canvas
  with `pointer-events: none`, is then skipped.
- **Broad `role="application"` wrappers:** Pages that put `role="application"`
  on `<body>` or a large container without making every canvas accessible can
  hide an inaccessible canvas when the two signals above are also present.
- **Non-proxy hidden controls:** A custom-styled input or an idle live region
  with `opacity: 0` or clipped to `<= 2px` matches
  `IsLayoutObjectOffscreenOrVisuallyHidden()` even when it is not used for
  canvas accessibility.

### 6.2 Possible False Negatives

This rule can miss a canvas that an application already makes accessible:
- **Missing one of the two signals:** Read-only viewers or mirror-DOM apps that
  do not keep both an active offscreen `aria-live` region and a text-field proxy
  are not matched.
- **Interactive canvas without `role="application"`:** A canvas that is
  focusable or receives pointer events is not matched unless it also has a
  `role="application"` ancestor.
- **Frame boundaries:** `ComputeHasCustomAppA11yMechanism()` only walks the
  canvas's frame and same-origin descendant frames. If either signal lives in a
  parent, sibling, or cross-origin `<iframe>`, it is missed.
- **Other CSS hiding styles:** `IsLayoutObjectOffscreenOrVisuallyHidden()` only
  checks `opacity: 0`, negative coordinates (off the top or left edge), and
  clipped boxes of `<= 2px`. Elements hidden off the right or bottom edge, or
  with `clip-path: inset(100%)` on a box larger than `2px`, are missed.
- **Timing and active cache requirement:** The `pointer-events: none` branch is
  skipped while style or layout is dirty during synchronous DOM updates. Also,
  `HasCustomAppA11yMechanism()` is only evaluated when an `AXObjectCache` is
  active.

## 7. Automatic Accessibility Support (`kNeedsA11ySupport`)

Canvases that pass all checks above receive automatic accessibility support:
captured 2D text runs (`fillText()`, `strokeText()`, `fillTextCluster()`,
`strokeTextCluster()`, `fillGlyphRun()`, and `strokeGlyphRun()`) when `1` to
`10` runs are present, or visual annotation on origin-clean canvases when `0`
or more than `10` runs are captured.

## 8. Validation and Metrics

Current metrics track aggregate heuristic outcomes rather than direct
false-positive or false-negative rates:
- `Accessibility.Canvas.HeuristicResult` (UMA) logs the final outcome, including
  `TooSmall` and `ManagedByApplication`, when accessibility is active.
- `Accessibility.Canvas.2DTextRunsCount` (UMA) logs the captured 2D text run
  count when `kAccessibilityCanvas` is enabled and the result is
  `NeedsA11ySupport`.
- `Accessibility.Canvas` (UKM) logs `NeedsAccessibilitySupport` as a boolean,
  along with `HasText`, `HasKeyboardListener`, `HasMouseListener`,
  `IsOffscreen`, and `RenderingContext`. It does not log the full heuristic
  enum, individual custom-app sub-signals, or canvas dimensions.
  `HasCustomAppA11yMechanism()` is also only reflected when an `AXObjectCache`
  is active.

Validating and tuning these heuristics in production (tracked under
`crbug.com/475512055`) requires recording finer-grained metrics (such as canvas
dimensions and heuristic outcomes or sub-signals in UKM) and combining a
parameter-optimization study with manual audits of affected origins and dogfood
feedback.
