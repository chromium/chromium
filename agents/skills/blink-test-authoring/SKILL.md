---
name: blink-test-authoring
description: >-
  Guidance for authoring and reviewing Blink tests. Use when adding or updating
  tests under third_party/blink/, choosing between external WPT, wpt_internal,
  web_tests, and Blink C++ unit/animation/paint tests, or reviewing Blink test
  placement, flags, and coverage.
---

# Blink test authoring

Use this skill when writing or reviewing Blink tests. Prefer the smallest
authoritative test that proves the behavior introduced or fixed by the current
change.

## Choose the authoritative test layer

- **Web-observable behavior** (parsing, serialization, computed values, DOM,
  layout, interactivity, animation, rendering, or crash regressions): write an
  upstreamable WPT under `third_party/blink/web_tests/external/wpt/`.
  - Prefer **`testharness.js`** whenever behavior can be asserted directly from
    JS (for example DOM state, computed values, APIs, or events).
  - Use a **reftest** (`<link rel="match" href="...">`) for visual/rendering
    behavior that JS cannot observe directly. Do not substitute JS
    geometry/position measurements (for example `getBoundingClientRect()`) for a
    reftest when the behavior being verified is visual.
  - Use a **crashtest** (`*-crash.html` or under `crashtests/`) for crash or
    `DCHECK` regressions without a specific observable output.
  - Use tentative naming (`*.tentative.html`, `*.tentative.any.js`, or a
    `tentative/` directory) for unsettled/unstandardized behavior.
- **Internal/non-observable behavior** (internal state, invalidation counts,
  data structures, conversion, or compositor behavior that portable tests cannot
  exercise or inspect): use a Blink C++ unit, animation, or paint test
  (`*_test.cc`) in the owning directory.
- **Blink-specific web tests** (`wpt_internal/` or non-WPT `web_tests/`): use
  only when an external WPT is impractical (for example, requiring Blink-only
  `internals.*` APIs that have no `testdriver.js` equivalent) and a C++ unit
  test cannot cover it. Document why external WPT is impractical; experimental
  status or feature-off coverage alone is insufficient. Avoid new pixel or
  text-dump tests when a `testharness.js` test or reftest works.
- Do not duplicate observable WPT assertions in a C++ test just to check an
  internal pointer or effect count. When a C++ test is retained for internal
  coverage, record the concrete reason and narrow assertions to that invariant.

## Before adding or removing tests

- Inspect existing coverage first (external WPT, `wpt_internal`, `web_tests`,
  and Blink C++ tests). Preserve existing semantic test groupings.
- Check `third_party/blink/web_tests/TestExpectations` and any adjacent or
  platform `*-expected.txt` files for tests you touch or debug; entries such as
  `[ Failure Pass ]` or a failure-matching `*-expected.txt` can make a failing
  test report as "expected".
- Migrate unique coverage before removing a unit test. Do not keep duplicate
  coverage after migration, and do not repeat ordinary conformance matrices for
  each milestone.
- Assign each behavior an authoritative test location. Each CL tests its own
  behavior; do not defer coverage to a later test-only CL. Scope coverage to the
  behavior introduced or fixed by the current change, including follow-up fixes.

## WPT and flag rules

- Keep WPTs implementation-neutral: descriptions, comments, and test logic must
  not mention Blink/Chromium internals. Use `testdriver.js` for user
  interaction/automation instead of Blink-only helpers, and configure flags
  outside the test.
- Use ordinary external WPTs by default for additive web-platform features.
  Check `third_party/blink/renderer/platform/runtime_enabled_features.json5`
  first: features with `status: "experimental"` or `status: "test"` are already
  enabled by default when running web tests and WPTs.
- Change a virtual suite only when needed to preserve coverage of behavior that
  diverges from pre-flag behavior, not merely to test both states of an additive
  feature. Before editing `third_party/blink/web_tests/VirtualTestSuites`, check
  whether a flag-specific suite is a better fit (see
  `docs/testing/web_tests.md#choosing-between-flag-specific-and-virtual-test-suite`)
  and follow `third_party/blink/web_tests/VIRTUAL_OWNERS`.
- Do not write tests or references that also pass when the feature is missing or
  disabled; absence of support must cause a failure, not a silent pass.
- Link a specification section (`<link rel="help" href="...">`) when it already
  specifies the behavior under test. Links to explainers are okay as a last
  resort if there is no relevant spec section yet and the explainer is the best
  available reference.
- For WPT authoring and upstreaming details, see
  `docs/testing/web_platform_tests.md`. Changes under
  `third_party/blink/web_tests/external/wpt/` are upstreamed automatically;
  `*-expected.txt`, `OWNERS`, and `MANIFEST.json` changes are not.

## Test design

- Test behavior directly with focused, isolated fixtures.
- Give each independently testable behavior its own descriptively named
  `test()`/`promise_test()` subtest (or separate reftest file) so one failure
  does not mask others.
- Avoid `setTimeout` and timer estimates; use events, exposed animation
  controls, or controlled clocks.
- For reftests:
  - Build an independent reference that does not use the feature under test.
  - Keep rendered content within the 800x600 test viewport and avoid unintended
    scrollbars.
  - For async reftests, use `class="reftest-wait"` on `<html>` and remove it
    once rendering is ready rather than sleeping.
  - Use `<meta name="fuzzy" ...>` only for unavoidable anti-aliasing/subpixel
    differences, never to hide incorrect rendering.
- Test the behavior implemented in the current change at its authoritative layer
  (for example, test parsing or computed values with `testharness.js` rather
  than implementing later painting behavior early just to write a reftest).
- Use Ahem (or another deterministic font suited to the assertion) for geometry
  or shaping tests whose assertions depend on text sizing or shaping.
- For mutation/invalidation regressions, warm relevant caches first (for
  example, force initial style/layout/paint or read the initial value), then
  perform the mutation, then assert the post-mutation result.

## Blink C++ test conventions

- Follow local C++ test conventions for the directory:
  `third_party/blink/common/` uses Chromium common types/style (see
  `third_party/blink/common/README.md`), while `third_party/blink/renderer/`
  uses Blink conventions.
- Toggle `RuntimeEnabledFeatures` in C++ tests with `Scoped<Feature>ForTest`.
- Avoid adding test-only methods when behavior can be verified through existing
  public interfaces; use them only when needed for a critical test. Test-only
  methods need a `ForTesting` suffix. Put test-only classes in `testonly=true`
  GN targets and test support code in a `test/` subdirectory. Use
  `CHECK_IS_TEST()` only when a testing suffix is not possible.

## Validation

- Run the smallest command covering the change (substitute `<out_dir>` with the
  local output directory name under `out/`, such as `Default`).
- **Blink C++ tests (`*_test.cc`)**:
  - Prefer:
    `tools/autotest.py --quiet --run-all -C out/<out_dir> <test_source_files>`
    (builds relevant targets automatically; do not run `autoninja` first; do not
    pass GN targets containing `:` to `autotest.py`).
  - Or run a built binary directly:
    `out/<out_dir>/<test_binary> --gtest_filter=Suite.Name` (or `Suite.*`). Find
    the binary with `gn refs --all --type=executable out/<out_dir> <file>`.
- **External WPTs and web tests** (build
  `autoninja -C out/<out_dir> blink_tests` first; pass test paths relative to
  `third_party/blink/web_tests/`, omitting that prefix, e.g.
  `external/wpt/<path>` or `wpt_internal/<path>`):
  - For `external/wpt/` tests (matches CQ `headless_shell_wpt_tests`):
    `third_party/blink/tools/run_wpt_tests.py -t <out_dir> --no-show-results external/wpt/<path>`
  - For `wpt_internal/` and non-WPT `web_tests/`:
    `third_party/blink/tools/run_web_tests.py -t <out_dir> --no-show-results <path>`
  - Note that `-t` takes `<out_dir>` (e.g., `Default`), not `out/<out_dir>`.
  - When tests are added, removed, renamed, or metadata headers change, do not
    pass `--no-manifest-update` so `MANIFEST.json` can regenerate.
- Report exact commands and pass/fail results, and note any environment limits.
