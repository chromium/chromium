# Annotated Page Content (TypeScript Extractor)

This directory contains the TypeScript Annotated Page Content (APC) extractor
used by Chrome on iOS, mirroring Blink's `AIPageContentAgent`
(`third_party/blink/renderer/modules/content_extraction/ai_page_content_agent.cc`)
and `ai_page_content.mojom`.

It lives in `//components/content_extraction/core` rather than `//ios/chrome` so
engineers modifying Blink APC can update and verify the TypeScript extractor
across Blink platforms without an iOS checkout.

## Files

- `resources/annotated_page_content_extraction.ts`: DOM walk, geometry and
  clipping, visibility pruning, actionable-element signals, open Shadow DOM,
  same-origin iframe recursion, and password redaction.
- `resources/page_content_types.ts`: TypeScript types aligned with
  `third_party/blink/public/mojom/content_extraction/ai_page_content.mojom` and
  `components/optimization_guide/proto/features/common_quality_data.proto`.
- `resources/page_content_constants.ts`: Extraction constants and
  `ApcCrashPhase` enum shared with the iOS wrapper (`NONCE_ATTR`, depth limits,
  and crash phase stages).
- `resources/annotated_page_content_extraction_test_entry.ts`: Test-only ES
  module entry point served by `EmbeddedTestServer` to both the Blink browser
  test and iOS `WKWebView` unit test runners.
- `test/annotated_page_content_extraction_js_test_suite.{h,cc}`: Shared C++
  test suite defining all extractor test cases behind
  `AnnotatedPageContentExtractionJsTestDriver`.

## Host Integration Boundary

The extractor target (`:annotated_page_content_extraction_ts`) has no
compile-time or runtime dependencies on `//ios` or `//components/autofill/ios`.
Platform-specific hooks are passed through the optional
`AnnotatedPageContentDelegate` parameter on `extractAnnotatedPageContent()`:

- `getRemoteFrameToken`: Registers cross-origin/subframe remote tokens.
- `getLocalFrameId`: Reads the host's per-frame local identifier for same-origin
  iframes (`__gCrWeb.getFrameId()` on iOS).
- `getNodeId` and `getOrCreateNodeId`: Persistent DOM node IDs (must be
  provided together or both omitted).
- `hasBeenPassword`: Autofill password-history tracking. Production embedders
  must supply this hook to match Blink's `HasBeenPasswordField()` redaction
  behavior, as the pure-DOM default returns `false`.
- `isActionableOptimizationEnabled`: Enables host actionable optimizations.
- `setCrashPhase`: Reports coarse top-level extraction stages (`ApcCrashPhase`)
  for crash diagnostics.

On iOS, `ios/chrome/browser/intelligence/proto_wrappers/resources/`
`page_context_extractor.ts` supplies the `common.ts` child-frame registration
and crash-key reporting (`crash_keys.js`), `__gCrWeb.getFrameId()` lookup,
`dom_node_ids.ts` node ID hooks, Autofill `HAS_BEEN_PASSWORD_SYMBOL` check, and
`FeatureScript` actionable-optimization placeholder. When no delegate is passed,
the extractor uses pure-DOM defaults (document-scoped `WeakMap` node IDs, cached
per-iframe tokens, `() => false` for `hasBeenPassword` /
`isActionableOptimizationEnabled`, `undefined` local frame IDs, and a no-op
`setCrashPhase`). Keep new extraction logic free of iOS-only globals so
cross-platform tests stay self-contained.

## Maintenance Contracts

- **IFTTT parity guards**: Bidirectional `LINT.IfChange`/`LINT.ThenChange`
  blocks link `annotated_page_content_extraction.ts` with
  `ai_page_content_agent.cc` and `page_content_types.ts` with
  `ai_page_content.mojom`.
- **Src-root imports**: Production TS files here are bundled on iOS via
  `rollup_plugin_src_path_resolver.mjs` and must use `//`-prefixed src-root
  module specifiers.

## Testing Strategy

The TypeScript extractor relies on real browser layout APIs
(`getBoundingClientRect`, `getComputedStyle`, `elementFromPoint`, `ShadowRoot`),
so the shared suite (`test/annotated_page_content_extraction_js_test_suite.cc`)
runs the exact same test cases on both engines:

- **Blink** (`components/content_extraction/content/browser/annotated_page_content_extraction_js_browsertest.cc`
  in `components_browsertests`) for fast local runs on Linux without an iOS
  checkout.
- **WebKit** (`components/content_extraction/ios/annotated_page_content_extraction_js_unittest.mm`
  in `components_unittests`, `WKWebView`) on `ios-simulator` CQ to catch
  WebKit-specific regressions.

Both runners reuse shared HTML fixtures from
`components/test/data/optimization_guide/` and load the compiled `ts_library` ES
modules directly from `EmbeddedTestServer`.

To build and run the Blink suite on Linux:

```bash
autoninja -C out/Default components_browsertests
out/Default/components_browsertests \
  --gtest_filter='*AnnotatedPageContentExtractionJsBrowserTest*'
```

On headless machines, prefix the test command with `testing/xvfb.py` (or
`xvfb-run -a`).

To run the WebKit suite in an iOS build (`out/Debug-iphonesimulator`):

```bash
out/Debug-iphonesimulator/iossim -d 'iPhone 16' \
  -c '--gtest_filter=*AnnotatedPageContentExtractionJsTest*' \
  out/Debug-iphonesimulator/components_unittests.app
```

### What the shared suite covers vs. `//ios/chrome` unit tests

`test/annotated_page_content_extraction_js_test_suite.cc` covers
platform-agnostic extraction behavior across both Blink and WebKit: DOM
structure, layout geometry and overflow clipping, visibility pruning, actionable
mode (clickability, disabled reasons, z-order occlusion, fragment boxes), open
Shadow DOM, same- and cross-origin iframe handling, form controls / password
redaction, and `AnnotatedPageContentDelegate` lifecycle contracts. Add new
extractor tests there by default.

iOS unit tests (`ios/chrome/browser/intelligence/proto_wrappers:unit_tests`,
linked into `ios_chrome_unittests` on `ios-simulator` CQ) remain the source of
truth for `WKWebView` JS-to-native serialization, `gCrWeb` and Autofill hooks,
and browser-side `FrameGrafter` assembly.
