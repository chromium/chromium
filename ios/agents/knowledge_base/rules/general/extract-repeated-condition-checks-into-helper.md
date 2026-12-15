---
name: ios/extract-repeated-condition-checks-into-helper
description: Extract repeated compound conditions into a named predicate helper, or reuse an existing one
rubric: design
severity: should_fix
---

**Rule.** Extract repeated compound conditions (such as multi-member state
checks or enum subset checks) into a named predicate helper. A predicate is a
function or method that returns a boolean and has no side effects. Share one
helper between a condition and its negation (`A || B` and `!A && !B`), and name
it as a positive query (`Is...`, `Has...`, `Can...`). Reuse an existing
predicate helper instead of repeating its check inline. Use a local boolean
variable when a condition repeats only in one function; a single-use condition
can stay inline.

**Why.** A repeated condition kept in one predicate helper changes in one place,
so call sites cannot drift apart when the criteria change. The helper's name
states what the condition means at each call site, and a positive name avoids
double negatives such as `!IsNotReady()`. An enum predicate helper can use a
`switch` with no `default:` case, so `-Wswitch` flags each new enumerator.

## Examples

Bad:

```cpp
// Variant 1: View-state check repeated in negated form across methods.
- (void)refreshHeaderLayout {
  if (_leadingButton.hidden && _trailingButton.hidden) {
    _headerSpacingConstraint.constant = 0;
  }
}

- (void)refreshHeaderActions {
  if (!(_leadingButton.hidden && _trailingButton.hidden)) {
    [self enableHeaderActions];
  }
}

// Variant 2: Enum subset check repeated in negated form across functions.
void ConfigureDeleteButton(UIButton* button, FooEntryKind kind) {
  button.hidden =
      !(kind == FooEntryKind::kLocal || kind == FooEntryKind::kSynced);
}

void DeleteEntry(FooEntryKind kind) {
  if (kind != FooEntryKind::kLocal && kind != FooEntryKind::kSynced) {
    return;
  }
  PerformDelete();
}

// Variant 3: Multi-member readiness check repeated across methods.
void FooService::RemoveItem(int64_t item_id) {
  if (store_ && store_ready_) {
    store_->Remove(item_id);
  }
}

void FooService::ClearItems() {
  if (store_ && store_ready_) {
    store_->Clear();
  }
}
```

Good:

```cpp
// Variant 1: Shared positive predicate helper used by both methods.
- (BOOL)hasVisibleHeaderButtons {
  return !_leadingButton.hidden || !_trailingButton.hidden;
}

- (void)refreshHeaderLayout {
  if (![self hasVisibleHeaderButtons]) {
    _headerSpacingConstraint.constant = 0;
  }
}

- (void)refreshHeaderActions {
  if ([self hasVisibleHeaderButtons]) {
    [self enableHeaderActions];
  }
}

// Variant 2: Shared enum predicate helper using an exhaustive switch.
bool CanDeleteEntryKind(FooEntryKind kind) {
  switch (kind) {
    case FooEntryKind::kLocal:
    case FooEntryKind::kSynced:
      return true;
    case FooEntryKind::kManaged:
      return false;
  }
  NOTREACHED();
}

void ConfigureDeleteButton(UIButton* button, FooEntryKind kind) {
  button.hidden = !CanDeleteEntryKind(kind);
}

void DeleteEntry(FooEntryKind kind) {
  if (!CanDeleteEntryKind(kind)) {
    return;
  }
  PerformDelete();
}

// Variant 3: Shared readiness predicate helper used by both methods.
bool FooService::IsStoreReady() const {
  return store_ && store_ready_;
}

void FooService::RemoveItem(int64_t item_id) {
  if (IsStoreReady()) {
    store_->Remove(item_id);
  }
}

void FooService::ClearItems() {
  if (IsStoreReady()) {
    store_->Clear();
  }
}
```
