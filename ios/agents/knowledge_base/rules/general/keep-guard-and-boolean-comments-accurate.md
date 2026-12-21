---
name: ios/keep-guard-and-boolean-comments-accurate
description: Keep existing comments on guards, fallback branches, and boolean APIs accurate without omitting conditions or inverting boolean meaning.
rubric: readability
severity: should_fix
citations:
  - path: docs/documentation_best_practices.md
    heading: Documentation is the story of your code
    quote: This documentation details what arguments the method takes, what it returns, any "gotchas" or restrictions, and what exceptions it can throw or errors it can return.
  - path: docs/documentation_guidelines.md
    heading: Implementation documentation
    quote: Code should be as self documenting as possible, but sometimes that isn't enough. Maybe there's a tricky bit of implementation that isn't obvious.
---

**Rule.** Keep existing comments on guards, fallback branches, and boolean APIs
accurate. When a comment spells out the conditions for a branch or boolean API,
cover every checked condition rather than only a subset. Do not describe a
conditional fallback as unconditional or invert what `true`/`YES` and
`false`/`NO` mean for a boolean property or return value. Flag only existing
comments that contradict the code or omit a checked condition, not accurate
high-level summaries. Suggest updating or deleting a misleading inline comment,
and never ask authors to add comments that restate self-explanatory `if`
statements.

**Why.** Boolean API comments define the contract callers rely on without
reading the implementation, while guard and fallback comments document
non-obvious intent for maintainers. Keeping them accurate prevents call-site
bugs and stops refactors from accidentally dropping secondary guards. See
docs/documentation_best_practices.md#documentation-is-the-story-of-your-code.

## Examples

Bad:

```cpp
// Variant 1: Comment inverts the boolean property's meaning.
// YES if the text is fully visible on a single line.
@property(nonatomic, readonly, getter=isExpandable) BOOL expandable;

// Variant 2: Comment omits a condition checked by a boolean method.
// Returns YES if the request payload is valid.
- (BOOL)canSubmitRequest {
  return _payloadValid && !_requestInFlight;
}

// Variant 3: Comment omits a condition in a compound guard.
void UpdateCachedSnapshot(const ExampleService& service, bool is_online) {
  // Preserve the stale snapshot for the widget when the service is not ready.
  if (!is_online || !service.IsReady()) {
    return;
  }
  SaveSnapshot(service.LatestSnapshot());
}

// Variant 4: Comment describes a conditional fallback as unconditional.
DisplayMode ResolveDisplayMode(const ExampleConfig& config,
                               bool compact_width) {
  // Always fall back to the default mode.
  if (compact_width || !config.IsExpandedModeAllowed()) {
    return DisplayMode::kDefault;
  }
  return DisplayMode::kExpanded;
}
```

Good:

```cpp
// Variant 1: Comment matches the boolean property's meaning.
// YES if the text does not fit on a single line.
@property(nonatomic, readonly, getter=isExpandable) BOOL expandable;

// Variant 2: Comment covers every condition checked by the boolean method.
// Returns YES if the request payload is valid and no request is in flight.
- (BOOL)canSubmitRequest {
  return _payloadValid && !_requestInFlight;
}

// Variant 3: Comment keeps the rationale and covers every guard condition.
void UpdateCachedSnapshot(const ExampleService& service, bool is_online) {
  // Preserve the stale snapshot for the widget when offline or when the
  // service is not ready.
  if (!is_online || !service.IsReady()) {
    return;
  }
  SaveSnapshot(service.LatestSnapshot());
}

// Variant 4: Misleading fallback comment removed on a self-explanatory guard.
DisplayMode ResolveDisplayMode(const ExampleConfig& config,
                               bool compact_width) {
  if (compact_width || !config.IsExpandedModeAllowed()) {
    return DisplayMode::kDefault;
  }
  return DisplayMode::kExpanded;
}
```
