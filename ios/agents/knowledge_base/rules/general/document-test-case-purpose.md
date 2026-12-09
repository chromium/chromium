---
name: ios/document-test-case-purpose
description: Precede GoogleTest and EarlGrey test methods with a third-person indicative sentence stating the scenario, non-trivial preconditions, and verified outcome
rubric: readability
severity: should_fix
citations:
  - path: docs/documentation_guidelines.md
    heading: Implementation documentation
    quote: A good rule of thumb is that if a code reviewer had a clarifying question about something during review and the code couldn't be simplified to answer the question then a comment is probably appropriate.
  - path: styleguide/objective-c/objective-c.md
    heading: Objective-C++ style matches the language
    quote: '`TEST` and `TEST_F` macros expand to C++ methods, so even if a unit test is mostly testing Objective-C objects and methods, the test should be written using C++ style.'
---

**Rule.** Precede each GoogleTest (`TEST`, `TEST_F`, `TEST_P`, `TYPED_TEST`,
`IN_PROC_BROWSER_TEST`) or EarlGrey (`test*`) test definition with a complete
third-person indicative sentence (`// Tests that ...`, `// Verifies that ...`)
rather than imperative phrasing (`// Test ...`). State the specific scenario and
verified outcome instead of repeating the test name. Expand non-obvious
abbreviations and use official capitalized UI surface names. Document
non-trivial preconditions—such as feature flags, mock setups, or parameterized
variations—while omitting incidental fixture defaults and ambient setup.

**Why.** Complete third-person indicative comments match Chromium declaration
style and summarize the test contract at a glance. Focused comments covering
only the scenario, required preconditions, and expected outcome speed up failure
triage without implying that incidental fixture defaults are prerequisites.

## Examples

Bad:

```cpp
// Bad: Imperative phrasing, unexpanded abbreviation, and incidental defaults.
// Test that the title updates when 'kExampleFeature' is on and DSE is default.
TEST_F(FooMediatorTest, UpdatesTitleWhenFeatureEnabled) { ... }

// Bad: Imperative mood and lowercase UI surface name in EarlGrey test.
// Test that the cancel button dismisses the foo details page.
- (void)testCancelButtonDismissesDetailsPage { ... }

// Bad: Parameterized or mock test missing explanatory comment for
// preconditions.
TEST_P(FooBannerMediatorMetricsTest, RecordsBannerPresentationMetric) {
  InitBanner(GetParam().is_remote, GetParam().banner_mode);
  ...
}
```

Good:

```cpp
// Good: Third-person sentence stating verified behavior and preconditions.
// Tests that the consumer receives the updated title when `kExampleFeature` is
// enabled.
TEST_F(FooMediatorTest, UpdatesTitleWhenFeatureEnabled) { ... }

// Good: Complete third-person sentence using capitalized official page name.
// Tests that the cancel button dismisses the Foo Details page.
- (void)testCancelButtonDismissesDetailsPage { ... }

// Good: Documents parameterized scenario and expected outcome using
// descriptive mood.
// Tests that the presentation metric is recorded for the configured banner mode
// when the banner is presented.
TEST_P(FooBannerMediatorMetricsTest, RecordsBannerPresentationMetric) {
  InitBanner(GetParam().is_remote, GetParam().banner_mode);
  ...
}
```
