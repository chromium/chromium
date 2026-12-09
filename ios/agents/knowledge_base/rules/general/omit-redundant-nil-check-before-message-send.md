---
name: ios/omit-redundant-nil-check-before-message-send
description: Omit redundant nil checks before Objective-C message sends, teardown calls, and scalar or BOOL property reads when argument evaluation is cheap and side-effect-free
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Properties and Instance Variables
    quote: Call a helper method on `weakSelf` instead (which is a safe no-op when `weakSelf` is `nil`).
  - path: ios/architecture/coordinators.md
    heading: Handling UIKit-Driven Dismissals
    quote: 'This is why the `ChildCoordinator` example above messages `_viewController.presentingViewController` rather than `self.baseViewController`: if UIKit has already dismissed `_viewController`, `presentingViewController` is `nil` and the call safely does nothing.'
  - path: styleguide/objective-c/objective-c.md
    heading: Chromium Objective-C and Objective-C++ style guide
    quote: Chromium follows the Google Objective-C style guide unless an exception is listed below.
---

**Rule.** Omit defensive `if (object)`, `if (object != nil)`, and
`if (!object) return;` guards around Objective-C message sends, teardown calls
(`[_coordinator stop]; _coordinator = nil;`), and scalar, struct, or `BOOL`
property reads. Access properties directly instead of writing redundant compound
checks (`a && a.b`) or ternaries (`x ? x.b : NO`). Keep an explicit `nil` check
whenever the call passes `std::move(...)`, evaluates side-effecting or expensive
argument expressions, guards a C++ call, or branches on a non-`nil` receiver.

**Why.** The Objective-C runtime treats messaging `nil` as a no-op that skips
dispatch and returns `nil`, `0`, `NO`, or a zeroed struct, while still
evaluating every argument expression. Checking `nil` is therefore necessary to
avoid consuming a `std::move(...)` argument or running side-effecting argument
calls, and unnecessary otherwise. Omitting redundant guards avoids extra
branching and prevents early returns from skipping later teardown assignments or
completion callbacks. See
`ios/best_practices.md#properties-and-instance-variables` and
`ios/architecture/coordinators.md#handling-uikit-driven-dismissals`.

## Examples

Bad:

```cpp
// Bad: Redundant nil check or early return before message dispatch or teardown.
if (!_overlayCoordinator) {
  return;
}
[_overlayCoordinator dismissAfterDisplay];

if (_coordinator) {
  [_coordinator stop];
  _coordinator = nil;
}

// Bad: Redundant compound check or ternary for nil-safe property access.
if (self.navigationController && self.navigationController.navigationBar) {
  return YES;
}
BOOL allowed = _status ? _status.isEligibleByPolicy : NO;
```

Good:

```cpp
// Good: Direct message dispatch and teardown safely handling nil.
[_overlayCoordinator dismissAfterDisplay];

[_coordinator stop];
_coordinator = nil;

// Good: Direct property access relying on nil-messaging semantics.
if (self.navigationController.navigationBar) {
  return YES;
}
BOOL allowed = _status.isEligibleByPolicy;

// Good: Keep the nil guard when messaging evaluates std::move(...) or
// side-effecting arguments.
if (_consumer) {
  [_consumer handlePayload:std::move(payload)];
}
```
