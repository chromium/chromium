---
name: blink/core/prefer-wpt-over-unit-tests
description: >-
  Write Web Platform Tests (WPTs) instead of C++ unit tests for web-exposed
  behavior in Blink, and do not duplicate WPT coverage in unit tests.
rubric: testing
severity: should_fix
citations:
  - path: third_party/blink/renderer/core/AGENTS.md
    heading: Building and Running tests
    quote: >-
      Whenever you need to write a new test for web-exposed behavior (including
      DOM, CSS, layout, rendering, JS APIs, or crash regressions), write a WPT
      instead of a unit test or web test.
  - path: docs/testing/writing_web_tests.md
    heading: Overview
    quote: >-
      The entire surface of Blink that is exposed to the Web should be covered
      by tests that we contribute to web-platform-tests (WPT).
---

**Rule.** For any web-exposed behavior in `third_party/blink/renderer/core/`
(including DOM, CSS, layout, rendering, JS APIs, and crash regressions), write a
Web Platform Test (WPT) under `third_party/blink/web_tests/external/wpt/`
instead of a C++ unit test (`*_test.cc` or `*_unittest.cc`):

For any web-exposed behavior in `third_party/blink/renderer/core` that requires
a test, the test should be a Web Platform Test (WPT) under
`third_party/blink/web_tests/external/wpt/` instead of a C++ unit test
(`*_test.cc` or `*_unittest.cc`):

1. **DO NOT add a C++ unit test for web-observable behavior**: If the behavior
   can be asserted through web APIs, rendering output, or a crashtest (via
   `testharness.js`, a reftest, or a `-crash.html` test), a WPT test should be
   written instead of a C++ unit test.
2. **DO NOT duplicate coverage between WPTs and unit tests**: Never add a C++
   unit test that tests the same web-exposed behavior already covered by a WPT
   in the same CL or in the existing WPT suite.

**Why.** WPTs run across browser engines to verify interoperable web platform
behavior end-to-end. See `third_party/blink/renderer/core/AGENTS.md` and
`docs/testing/writing_web_tests.md`.

## Examples

Bad:

```cpp
// Testing web-exposed CSS/layout geometry in a Blink C++ unit test instead of
// a WPT (or duplicating a WPT in the same CL).
TEST_F(LayoutBoxTest, FlexItemWidthMatchesSpec) {
  SetBodyInnerHTML(R"HTML(
    <div style="display: flex; width: 200px;">
      <div id="target" style="flex: 1;"></div>
    </div>
  )HTML");
  EXPECT_EQ(GetElementById("target")->OffsetWidth(), 200);
}
```

Good:

```html
<!-- third_party/blink/web_tests/external/wpt/css/css-flexbox/... -->
<script src="/resources/testharness.js"></script>
<script src="/resources/testharnessreport.js"></script>
<div style="display: flex; width: 200px;">
  <div id="target" style="flex: 1;"></div>
</div>
<script>
test(() => {
  assert_equals(document.getElementById('target').offsetWidth, 200);
}, 'Flex item expands to fill available width.');
</script>
```

```cpp
// Valid C++ unit test: asserts an internal style-invalidation count (how many
// elements had style recalculated), which is not observable from web APIs.
TEST_F(StyleEngineTest, ClassChangeRecalculatesOnlyMatchingDescendant) {
  SetBodyInnerHTML(R"HTML(
    <style>
      .active .target { color: green; }
    </style>
    <div id="root">
      <div></div>
      <div></div>
      <div class="target"></div>
    </div>
  )HTML");
  UpdateAllLifecyclePhases();

  unsigned start_count = GetStyleEngine().StyleForElementCount();
  GetElementById("root")->classList().Add(AtomicString("active"));
  UpdateAllLifecyclePhases();

  // Only `.target` should recalculate style, not `#root` or its other children.
  EXPECT_EQ(1u, GetStyleEngine().StyleForElementCount() - start_count);
}
```
