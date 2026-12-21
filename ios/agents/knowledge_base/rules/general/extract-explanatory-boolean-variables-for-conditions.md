---
name: ios/extract-explanatory-boolean-variables-for-conditions
description: Extract complex or non-obvious checks from compound conditions and ternaries into named local boolean variables.
rubric: readability
severity: should_fix
citations:
  - path: docs/documentation_guidelines.md
    heading: Implementation documentation
    quote: Code should be as self documenting as possible, but sometimes that isn't enough.
---

**Rule.** Extract complex or non-obvious checks from compound conditions and
ternaries into named local boolean variables. This includes nested or negated
compound sub-expressions (`!(a && b)`), container lookups combined with other
checks (`std::ranges::contains`, `std::ranges::any_of`), and multi-part ternary
conditions. Keep simple, self-explanatory checks inline, and do not extract a
variable whose name only repeats the expression. Do not evaluate a local boolean
before a guard when short-circuiting avoids unsafe access, side effects, or
expensive work.

**Why.** Named local boolean variables state what each check means, so the
condition is self-documenting without extra comments. Separating complex checks
from an `if`, boolean `return`, or ternary keeps the expression short and makes
operator precedence easy to verify.

## Examples

Bad:

```cpp
// Variant 1: Container lookup combined with a nested sub-expression.
void FooService::MaybeIndexItem(const FooItem& item) {
  if (std::ranges::contains(kIndexableTypes, item.type) &&
      (item.has_local_edits || item.pending_retry)) {
    IndexItem(item);
  }
}

// Variant 2: Null guard combined with nested session state checks.
- (BOOL)shouldRefreshSession {
  return _sessionClient && (_sessionClient->IsStale() || _retryCount > 0) &&
         _sessionClient->IsAuthenticated();
}

// Variant 3: Compound condition embedded in a ternary.
base::TimeDelta GetPollDelay(const FooConfig& config,
                             const FooClient& client) {
  return config.allow_fast_poll && client.HasActiveSession() ? kFastDelay
                                                             : kDefaultDelay;
}
```

Good:

```cpp
// Variant 1: Name the lookup and nested sub-expression before branching.
void FooService::MaybeIndexItem(const FooItem& item) {
  const bool is_indexable = std::ranges::contains(kIndexableTypes, item.type);
  const bool needs_reindex = item.has_local_edits || item.pending_retry;
  if (is_indexable && needs_reindex) {
    IndexItem(item);
  }
}

// Variant 2: Guard for null before evaluating the extracted local boolean.
- (BOOL)shouldRefreshSession {
  if (!_sessionClient) {
    return NO;
  }
  const BOOL needsRefresh = _sessionClient->IsStale() || _retryCount > 0;
  return needsRefresh && _sessionClient->IsAuthenticated();
}

// Variant 3: Extract the compound ternary condition into a named boolean.
base::TimeDelta GetPollDelay(const FooConfig& config,
                             const FooClient& client) {
  const bool use_fast_poll =
      config.allow_fast_poll && client.HasActiveSession();
  return use_fast_poll ? kFastDelay : kDefaultDelay;
}
```
