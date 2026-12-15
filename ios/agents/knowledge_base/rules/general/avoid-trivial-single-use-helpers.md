---
name: ios/avoid-trivial-single-use-helpers
description: Inline trivial single-use helpers unless they break a long method into sub-steps, name a non-obvious condition or operation, or are called on weakSelf from an asynchronous or stored block
rubric: design
severity: should_fix
citations:
  - path: docs/cl_tips.md
    heading: Encapsulate complexity, but don’t over-abstract
    quote: Allowing for extensibility when it’s not necessary, creating abstractions where something concrete would suffice, or reaching for a design pattern when something simpler would work equally well adds unnecessary complexity to the codebase.
---

**Rule.** Inline trivial single-use helpers: private methods and file-local
functions with one call site, such as one-line wrappers around a single call,
property, or ternary. Keep a single-use helper when it breaks a long method into
clearer sub-steps or names a non-obvious condition or operation. Also keep a
private method called on `weakSelf` from an asynchronous or stored block.

**Why.** A helper earns its indirection when several callers share it or when it
clarifies complex logic. Inlining a trivial single-use helper lets readers
follow the code without jumping to a second definition.

## Examples

Bad:

```cpp
// Variant 1: Single-use forwarding wrapper.
size_t ItemCount(const FooModel& model) { return model.item_count(); }

void UpdateBadge(const FooModel& model) {
  SetBadgeCount(ItemCount(model));
}

// Variant 2: Single-use property forwarding wrapper.
- (NSString*)headerTitle {
  return self.title;
}

- (void)updateHeader {
  _titleLabel.text = [self headerTitle];
}

// Variant 3: Single-use helper wrapping a simple ternary.
FooMode ModeForState(bool enabled) {
  return enabled ? FooMode::kActive : FooMode::kInactive;
}

void StartFooFlow(bool enabled) {
  RunFooWithMode(ModeForState(enabled));
}
```

Good:

```cpp
// Variant 1: Call the accessor directly.
void UpdateBadge(const FooModel& model) {
  SetBadgeCount(model.item_count());
}

// Variant 2: Read the property directly.
- (void)updateHeader {
  _titleLabel.text = self.title;
}

// Variant 3: Inline the ternary.
void StartFooFlow(bool enabled) {
  RunFooWithMode(enabled ? FooMode::kActive : FooMode::kInactive);
}
```
