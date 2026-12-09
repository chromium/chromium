---
name: ios/guard-unsupported-legacy-methods-under-feature-flags
description: Assert feature-flag preconditions with CHECK (or CHECK with base::NotFatalUntil when recoverable) in feature-gated and obsolete legacy paths instead of redundant branching or DCHECK
rubric: correctness
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Null Checks and Assertions (`CHECK`)
    quote: 'Because Chrome on iOS has a small pre-stable population, choose between a fatal `CHECK` and `base::NotFatalUntil` based on whether execution can safely continue if the invariant is violated:'
  - path: styleguide/c++/checks.md
    heading: Invariant-verification mechanisms
    quote: Prefer `CHECK()` and `NOTREACHED()` over `DCHECK()`s as they ensure that if an invariant fails, the program does not continue in an unexpected state, and we hear about the failure either through a test failure or a crash report.
  - path: styleguide/c++/checks.md
    heading: More cautious CHECK() / NOTREACHED() rollouts and DCHECK() upgrades
    quote: If you're not confident that an unexpected situation can't happen in practice, an additional `base::NotFatalUntil::FatalMilestone` (e.g. `base::NotFatalUntil::M120`) argument after the condition may be used to gather non-fatal diagnostics before turning fatal in a future FatalMilestone.
---

**Rule.** In feature-gated methods, callbacks, and deprecated legacy paths,
assert the expected feature-flag state with `CHECK` (such as
`CHECK(IsFooFeatureEnabled())` or
`CHECK(!base::FeatureList::IsEnabled(kFooFeature))`), never `DCHECK`. Do not
branch redundantly on a flag that caller dispatch already guarantees, return
defensive errors for a wrong flag state, or invert assertion polarity on active
paths. Use bare `CHECK(cond)` when continuing cannot be made safe. When
execution can safely recover, use `CHECK(cond, base::NotFatalUntil::M<n>)`
(setting `M<n>` to `MAJOR` in `//chrome/VERSION` plus 3 or 4) followed by an
early return.

**Why.** A call to a feature-gated or obsolete legacy path under the wrong flag
state is a caller routing bug, not a recoverable runtime error. `CHECK()`
enforces that contract in release builds and keeps legacy paths discoverable
during flag cleanup, while `base::NotFatalUntil` gathers non-fatal diagnostics
on recoverable paths before turning fatal.

## Examples

Bad:

```cpp
// Variant 1: Defensive error return instead of asserting the flag precondition.
void FooFeatureService::Execute(ExecuteCallback callback) {
  if (!IsFooFeatureEnabled()) {
    std::move(callback).Run(base::unexpected(FooError::kFeatureOff));
    return;
  }
}

// Variant 2: Redundant branching inside callee or obsolete fallback branch.
bool FooAuthService::HandleLegacyError(FooAccountID account_id,
                                       FooAuthError error) {
  if (base::FeatureList::IsEnabled(kUseModernFooErrorHandling)) {
    return false;
  }
  return auth_backend_->HandleErrorNotification(account_id, error);
}

// Variant 3: Inverted assertion polarity on active feature setter.
- (void)setFooSubtitleText:(NSString*)subtitleText {
  CHECK(!IsModernFooSubtitleEnabled());
  _fooSubtitleText = [subtitleText copy];
}

// Variant 4: Guarding a legacy path with a DCHECK (not enforced in release
// builds, never added).
- (void)showLegacyFooPromo {
  DCHECK(!IsNewFooPromoEnabled());
  [self presentLegacyFooPromo];
}
```

Good:

```cpp
// Variant 1: Bare CHECK when continuing cannot be made safe (required callback
// or feature-only dependency dereference).
void FooFeatureService::Execute(ExecuteCallback callback) {
  CHECK(IsFooFeatureEnabled());
}

// Variant 2: Assert expected flag precondition directly with CHECK instead of
// branching.
bool FooAuthService::HandleLegacyError(FooAccountID account_id,
                                       FooAuthError error) {
  CHECK(!base::FeatureList::IsEnabled(kUseModernFooErrorHandling));
  return auth_backend_->HandleErrorNotification(account_id, error);
}

// Variant 3: Correct assertion polarity; NotFatalUntil + early return when
// recoverable.
- (void)setFooSubtitleText:(NSString*)subtitleText {
  CHECK(IsModernFooSubtitleEnabled(), base::NotFatalUntil::M161);
  if (!IsModernFooSubtitleEnabled()) {
    return;
  }
  _fooSubtitleText = [subtitleText copy];
}

// Variant 4: Legacy method guarded with NotFatalUntil (MAJOR + 3/4) and a
// graceful early-return fallback.
- (void)showLegacyFooPromo {
  CHECK(!IsNewFooPromoEnabled(), base::NotFatalUntil::M161);
  if (IsNewFooPromoEnabled()) {
    return;
  }
  [self presentLegacyFooPromo];
}
```
