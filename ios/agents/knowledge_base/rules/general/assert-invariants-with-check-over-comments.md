---
name: ios/assert-invariants-with-check-over-comments
description: Assert preconditions and invariants with CHECK instead of only comments or new DCHECKs, using base::NotFatalUntil with a fallback when execution can safely recover
rubric: correctness
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Null Checks and Assertions (`CHECK`)
    quote: Never add new `DCHECK`s; use `CHECK` instead. (The only exception is `DCHECK_CALLED_ON_VALID_SEQUENCE()` / `DCHECK_CALLED_ON_VALID_THREAD()`, which have no `CHECK` equivalent.)
  - path: styleguide/c++/checks.md
    heading: CHECK(), DCHECK() and NOTREACHED()
    quote: '`CHECK()`, `DCHECK()` and `NOTREACHED()` are all used to ensure that invariants hold. They document (and verify) programmer expectations that either some statement *always* holds true at the point of `(D)CHECK`ing or that a piece of code is unreachable (for `NOTREACHED`).'
---

**Rule.** Assert preconditions and invariants with `CHECK()` instead of only
comments or new `DCHECK()`s. Only `DCHECK_CALLED_ON_VALID_SEQUENCE()` and
`DCHECK_CALLED_ON_VALID_THREAD()` remain permitted. Use bare `CHECK(cond)` when
continuing cannot be made safe. When execution can safely recover, use
`CHECK(cond, base::NotFatalUntil::MXXX)` followed by a fallback such as an early
return. Set `MXXX` to `MAJOR + 3` or `MAJOR + 4` from `//chrome/VERSION`.
Validate data from users, web pages, disk, or servers with control flow instead
of `CHECK()`. Do not require a `CHECK()` in tests, which use GoogleTest or
EarlGrey assertions, or before a call that already asserts the same invariant.

**Why.** `CHECK()` verifies an invariant in every build, whereas a comment only
documents it and `DCHECK()` compiles out of production builds. Chrome on iOS has
a small pre-stable population, so `base::NotFatalUntil` collects non-fatal crash
reports from Stable before the `CHECK()` turns fatal, while the fallback keeps
users from crashing. See
`ios/best_practices.md#null-checks-and-assertions-check`.

## Examples

Bad:

```cpp
// Variant 1: Invariant left to a comment and a DCHECK.
// `item_id` must be the ID of an entry in `entries_`.
const FooEntry& FooModel::GetEntry(int item_id) const {
  auto it = entries_.find(item_id);
  DCHECK(it != entries_.end());
  return it->second;
}

// Variant 2: Bare CHECK when execution can safely recover.
- (void)updateBadgeForItem:(const FooItem*)item {
  CHECK(item);
  [_consumer setBadgeCount:item->unread_count()];
}
```

Good:

```cpp
// Variant 1: Bare CHECK when continuing cannot be made safe.
const FooEntry& FooModel::GetEntry(int item_id) const {
  auto it = entries_.find(item_id);
  CHECK(it != entries_.end());
  return it->second;
}

// Variant 2: CHECK with base::NotFatalUntil and a fallback when execution can
// safely recover.
- (void)updateBadgeForItem:(const FooItem*)item {
  // Set MXXX to MAJOR + 3 or MAJOR + 4 from //chrome/VERSION.
  CHECK(item, base::NotFatalUntil::MXXX);
  if (!item) {
    return;
  }
  [_consumer setBadgeCount:item->unread_count()];
}
```
