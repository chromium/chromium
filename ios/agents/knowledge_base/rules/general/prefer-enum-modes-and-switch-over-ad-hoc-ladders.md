---
name: ios/prefer-enum-modes-and-switch-over-ad-hoc-ladders
description: Use an exhaustive switch instead of if/else branches or catch-all != checks on Chromium-defined enums, and fold mutually exclusive modes into one enum
rubric: readability
severity: should_fix
---

**Rule.** Use an exhaustive `switch` instead of `if`/`else` branches or
catch-all `!=` checks when branching across values of a Chromium-defined enum.
Fold mutually exclusive modes into one enum and dispatch with `switch` rather
than mixing enum checks with ad-hoc boolean flags. A single `==` or `!=` check
(such as an early-return or `continue` guard) is fine when testing against one
enumerator, provided it does not assume a specific remaining case.

**Why.** An exhaustive `switch` with no `default` case lets `-Wswitch` report
every newly added enumerator that it does not handle. One enum for mutually
exclusive modes makes conflicting flag combinations unrepresentable and lets the
same `switch` cover every mode.

## Examples

Bad:

```cpp
// Variant 1: if/else silently routes future enumerators into the else branch.
void RecordPickerResult(FooPickerResult result) {
  if (result == FooPickerResult::kFinished) {
    base::RecordAction(base::UserMetricsAction("MobileFooPickerFinished"));
  } else {
    base::RecordAction(base::UserMetricsAction("MobileFooPickerCancelled"));
  }
}

// Variant 2: Catch-all != silently treats future enumerators as dismissals.
void RecordSheetClose(FooCloseReason reason) {
  if (reason != FooCloseReason::kCompleted) {
    base::RecordAction(base::UserMetricsAction("MobileFooSheetDismissed"));
  }
}

// Variant 3: A boolean flag beside the enum allows conflicting states, such as
// `_showNativePreview` set while `_mode` is `kSummary`.
- (void)presentPreview {
  if (_showNativePreview) {
    [self presentNativePreview];
  } else if (_mode == FooPreviewMode::kSummary) {
    [self presentSummarySheet];
  } else {
    [self presentWebPreview];
  }
}
```

Good:

```cpp
// Variant 1: Exhaustive switch gives every enumerator its own case.
void RecordPickerResult(FooPickerResult result) {
  switch (result) {
    case FooPickerResult::kCancelled:
      base::RecordAction(base::UserMetricsAction("MobileFooPickerCancelled"));
      break;
    case FooPickerResult::kFinished:
      base::RecordAction(base::UserMetricsAction("MobileFooPickerFinished"));
      break;
  }
}

// Variant 2: Exhaustive switch lists each dismissal reason.
void RecordSheetClose(FooCloseReason reason) {
  switch (reason) {
    case FooCloseReason::kSwipedAway:
    case FooCloseReason::kTappedClose:
      base::RecordAction(base::UserMetricsAction("MobileFooSheetDismissed"));
      break;
    case FooCloseReason::kCompleted:
      // Completed flows are recorded separately, not as dismissals.
      break;
  }
}

// Variant 3: One enum holds every mode, so a single switch dispatches them.
- (void)presentPreview {
  switch (_mode) {
    case FooPreviewMode::kNativePreview:
      [self presentNativePreview];
      break;
    case FooPreviewMode::kSummary:
      [self presentSummarySheet];
      break;
    case FooPreviewMode::kWebPreview:
      [self presentWebPreview];
      break;
  }
}
```
