---
name: ios/gate-new-features-behind-feature-flag
description: Gate new or experimental behavior, UI elements, and state mutations behind a base::Feature flag or Is<Feature>Enabled() helper while preserving baseline behavior when disabled
rubric: correctness
severity: should_fix
citations:
  - path: docs/flag_guarding_guidelines.md
    heading: When is a flag required?
    quote: Regardless of whether it is a new feature, refactoring, or bug fix, there is no minimum size that dictates whether a flag is required (either for isolated CLs or for many CLs that form a project/feature). A one line change with potential to impact stability, performance, usability is just as required to use a flag as a multi-thousand line feature.
  - path: docs/configuration.md
    heading: Features
    quote: Features are the best way to add runtime conditional behavior.
---

**Rule.** Gate new or experimental behavior behind
`base::FeatureList::IsEnabled()` or an `Is<Feature>Enabled()` helper. In app
extensions, use the extension's `feature_flags.h` helper backed by app-group
defaults. Guard feature-only UI setup, view-hierarchy insertion
(`-addSubview:`), and state or buffer mutations so they remain dormant when
disabled. Preserve exact baseline behavior when disabled without early returns
that skip baseline setup. Keep existing flag checks during refactors until
cleanup. Behavior-preserving refactors and plain bug fixes do not require a
flag. Before flagging a missing feature-flag check, verify whether an enclosing
caller or delegated helper already gates the execution path behind the flag.

**Why.** Feature flags isolate experimental changes to enrolled users, enable
A/B experiment measurement, and provide an emergency remote kill switch. Keeping
experimental UI and state dormant preserves baseline behavior for unflagged
users, prevents regressions, and makes release cherry-picks safe.

## Examples

Bad:

```cpp
// BAD: Early return omits baseline setup when flag is disabled.
if (!IsFooSurfaceColorEnabled()) {
  return;  // Drops baseline _badgeContainer.backgroundColor assignment.
}
_badgeContainer.backgroundColor = customSurfaceColor;

// BAD: Unconditionally injecting experimental UI.
[self.fooContainerView addCustomView:fooBadgeView];

// BAD: New extension behavior executed unconditionally (no flag check).
return requestInput.extendedPayload != nil;

// BAD: Unconditionally accumulating state/buffers for experimental feature.
for (auto& entry : pending_entries_) {
  committed_entries_.push_back(std::move(entry));
}
```

Good:

```cpp
// GOOD: Baseline setup preserved before checking feature flag.
_badgeContainer.backgroundColor = defaultSurfaceColor;
if (IsFooSurfaceColorEnabled()) {
  _badgeContainer.backgroundColor = customSurfaceColor;
}

// GOOD: Gate UI setup behind the flag.
if (IsFooBadgeEnabled()) {
  [self.fooContainerView addCustomView:fooBadgeView];
}

// GOOD: In an app extension, use the plain helper declared in the extension's
// feature_flags.h; it reads the value mirrored into the app-group defaults.
if (!IsFooExtensionPayloadEnabled()) {
  return NO;
}
return requestInput.extendedPayload != nil;

// GOOD: Guard state mutations and buffer accumulation behind feature flag.
if (base::FeatureList::IsEnabled(kAsyncFooCheck)) {
  for (auto& entry : pending_entries_) {
    committed_entries_.push_back(std::move(entry));
  }
}
```
