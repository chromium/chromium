---
name: ios/prefer-assert-for-test-preconditions
description: Use ASSERT_* in GoogleTest unit tests and void helpers for preconditions and invariants, EXPECT_* for independent outcome checks, and GREYAssert* in EarlGrey 2 tests.
rubric: correctness
severity: should_fix
citations:
  - path: third_party/googletest/src/docs/primer.md
    heading: Assertions
    quote: "`ASSERT_*` versions generate fatal failures when they fail, and **abort the current function**. `EXPECT_*` versions generate nonfatal failures, which don't abort the current function. Usually `EXPECT_*` are preferred, as they allow more than one failure to be reported in a test. However, you should use `ASSERT_*` if it doesn't make sense to continue when the assertion in question fails."
---

**Rule.** Use `ASSERT_*` in GoogleTest unit tests and `void` helpers for
preconditions and invariants, such as non-null, bounds, or wait checks. Do not
follow an assertion with a manual `if (!ptr) return;` guard. Use `EXPECT_*` for
independent outcome checks (converting an outcome `ASSERT_*` to `EXPECT_*` is a
`nit`). In EarlGrey 2 tests (`*_egtest.mm`), use `GREYAssert*` instead of
GoogleTest macros.

**Why.** `ASSERT_*` guards test invariants by aborting the current `void`
function on failure. With a broken invariant, the state of the objects under
test or test fixtures is undefined, so any further test results are meaningless.
`EXPECT_*` records a non-fatal failure so one run can report multiple
independent outcomes. EarlGrey 2 tests run under `XCTest`, where GoogleTest
macros do not report failures. See
`third_party/googletest/src/docs/primer.md#assertions`.

## Examples

Bad:

```cpp
// Variant 1: Non-fatal check before dereferencing a pointer.
web::WebState* web_state = web_state_list->GetActiveWebState();
EXPECT_NE(web_state, nullptr);
EXPECT_EQ(web_state->GetVisibleURL(), expected_url);

// Variant 2: Non-fatal check on an async wait before dereferencing the
// awaited frame.
EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
    base::test::ios::kWaitForActionTimeout, /*run_message_loop=*/true, ^{
      return frames_manager->GetMainWebFrame() != nullptr;
    }));
EXPECT_TRUE(
    frames_manager->GetMainWebFrame()->ExecuteJavaScript(u"window.ready();"));

// Variant 3 (nit): Fatal ASSERT_* for independent outcome checks stops after
// the first failure.
ASSERT_FALSE(service->is_active());
ASSERT_EQ(service->item_count(), 0);
```

Good:

```cpp
// Variant 1: Fatal ASSERT_* aborts on null before dereferencing.
web::WebState* web_state = web_state_list->GetActiveWebState();
ASSERT_NE(web_state, nullptr);
EXPECT_EQ(web_state->GetVisibleURL(), expected_url);

// Variant 2: Fatal ASSERT_* aborts on timeout before dereferencing the frame.
ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
    base::test::ios::kWaitForActionTimeout, /*run_message_loop=*/true, ^{
      return frames_manager->GetMainWebFrame() != nullptr;
    }));
EXPECT_TRUE(
    frames_manager->GetMainWebFrame()->ExecuteJavaScript(u"window.ready();"));

// Variant 3 (nit): Non-fatal EXPECT_* reports all failing outcome checks.
EXPECT_FALSE(service->is_active());
EXPECT_EQ(service->item_count(), 0);
```
