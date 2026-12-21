---
name: ios/wrap-base-features-in-is-enabled-helper
description: Call existing Is<Feature>Enabled() helpers instead of base::FeatureList::IsEnabled(), and wrap header-declared iOS Chrome base::Feature flags with global preconditions or cross-file production checks in helpers matching k<Feature>.
rubric: readability
severity: should_fix
citations:
  - path: docs/chrome_browser_design_principles.md
    heading: Feature design details
    quote: Global functions that wrap global state are allowed, e.g. `IsFooFeatureEnabled()` wraps the global variable `BASE_FEATURE(kFooFeature,...)`
---

**Rule.** When an `Is<Feature>Enabled()` helper exists for a `base::Feature`,
call it instead of `base::FeatureList::IsEnabled()`. Add a
`bool Is<Feature>Enabled()` helper for a header-declared iOS Chrome
`base::Feature` with global preconditions (parent flags, OS checks), or when
adding one with cross-file production checks. Name the helper to match
`k<Feature>` without extra words, synonyms, or typos, omitting only redundant
prefixes or suffixes such as `IOS`, `Enable`, or `Enabled`. Otherwise
(file-private flags, single-file flags without global preconditions, or
unwrapped flags outside `ios/chrome`), direct `base::FeatureList::IsEnabled()`
calls are allowed.

**Why.** An `Is<Feature>Enabled()` helper keeps a feature's flag check and
global preconditions in one place, so current and future conditions apply at
every call site without editing callers. Matching the helper name to
`k<Feature>` lets readers map directly between a flag and its call sites without
searching headers.

## Examples

Bad:

```cpp
// Variant 1: Bypassing an existing Is<Feature>Enabled() helper.
// In features.h (existing):
BASE_DECLARE_FEATURE(kFooFeature);
bool IsFooFeatureEnabled();
// In foo_service.mm:
if (base::FeatureList::IsEnabled(kFooFeature)) {
  StartFoo();
}

// Variant 2: Header feature with a global precondition checked inline.
// In features.h:
BASE_DECLARE_FEATURE(kFooSync);
// In foo_service.mm:
if (IsParentFeatureEnabled() && base::FeatureList::IsEnabled(kFooSync)) {
  StartFooSync();
}

// Variant 3: Helper name adds an extra word ("Local").
// In features.h:
BASE_DECLARE_FEATURE(kFooCacheCleanup);
bool IsFooLocalCacheCleanupEnabled();
```

Good:

```cpp
// Variant 1: Call the existing Is<Feature>Enabled() helper.
// In features.h (existing):
BASE_DECLARE_FEATURE(kFooFeature);
bool IsFooFeatureEnabled();
// In foo_service.mm:
if (IsFooFeatureEnabled()) {
  StartFoo();
}

// Variant 2: Wrap the header feature and its global precondition in a helper.
// In features.h:
BASE_DECLARE_FEATURE(kFooSync);
bool IsFooSyncEnabled();
// In features.mm:
bool IsFooSyncEnabled() {
  return IsParentFeatureEnabled() && base::FeatureList::IsEnabled(kFooSync);
}
// In foo_service.mm:
if (IsFooSyncEnabled()) {
  StartFooSync();
}

// Variant 3: Helper name matches k<Feature>.
// In features.h:
BASE_DECLARE_FEATURE(kFooCacheCleanup);
bool IsFooCacheCleanupEnabled();
```
