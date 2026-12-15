---
name: ios/avoid-speculative-null-checks-on-invariant-dependencies
description: Omit speculative null checks, including ternary and && guards, on guaranteed non-null members, required dependencies, newly created objects, and string conversions
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Null Checks and Assertions (`CHECK`)
    quote: "Following Chromium's `CHECK()`, `DCHECK()`, and `NOTREACHED()` guidance, assert preconditions and invariants with `CHECK` rather than silently hiding broken invariants. Because Chrome on iOS has a small pre-stable population, choose between a fatal `CHECK` and `base::NotFatalUntil` based on whether execution can safely continue if the invariant is violated:"
  - path: styleguide/c++/checks.md
    heading: CHECK(), DCHECK() and NOTREACHED()
    quote: '`CHECK()`, `DCHECK()` and `NOTREACHED()` are all used to ensure that invariants hold. They document (and verify) programmer expectations that either some statement *always* holds true at the point of `(D)CHECK`ing or that a piece of code is unreachable (for `NOTREACHED`). `CHECK` failures and reachable `NOTREACHED`s result in an application crash (generating a crash report).'
---

**Rule.** Omit speculative null checks, including ternary and `&&` guards, on
guaranteed non-null members, required dependencies, newly created objects, and
string conversions. This covers unconditionally initialized members,
non-failable initializers, and a `KeyedService` injected non-null into a
mediator, which stays valid until `-disconnect`. It also covers
guaranteed-non-nil conversions (`base::SysUTF16ToNSString`,
`+[NSString cr_fromString16:]`, and `base::SysUTF8ToNSString` on canonical ASCII
`GURL::spec()`), though `base::SysUTF8ToNSString` returns `nil` on invalid
UTF-8. Keep checks where `nullptr` or `nil` is valid: optional or
Incognito-absent services, `__weak` references, `base::WeakPtr`, or members
accessed after `-disconnect`, directly or in asynchronous callbacks. Assert
non-obvious invariants with `CHECK()` rather than silent guards, keeping a
fallback only after `CHECK(cond, base::NotFatalUntil::M...)`.

**Why.** A null check tells the reader that `nullptr` or `nil` is an expected
state. On a guaranteed non-null value, the check is a dead branch that misstates
the contract. If the invariant breaks, the fallback hides the bug `CHECK()`
would report. See `ios/best_practices.md#null-checks-and-assertions-check` and
`styleguide/c++/checks.md`.

## Examples

Bad:

```cpp
// Variant 1: Ternary and early return on mediator dependencies that the
// initializer asserts with `CHECK()` and that stay valid until `-disconnect`.
web::WebState* webState =
    _webStateList ? _webStateList->GetActiveWebState() : nullptr;
if (_fooService == nullptr) {
  return;
}
BOOL enabled =
    webState && _fooService->IsEligibleForURL(webState->GetVisibleURL());
[_consumer setFeatureEnabled:enabled];

// Variant 2: `&&` guard on a `std::unique_ptr` member that the constructor
// always initializes.
if (foo_client_ && foo_client_->IsReady()) {
  foo_client_->Flush();
}

// Variant 3: Nil checks on a non-failable initializer and UTF-16 conversion.
_headerView = [[FooHeaderView alloc] init];
if (!_headerView) {
  return;
}
NSString* title = [NSString cr_fromString16:rawTitle];
if (title) {
  _headerView.title = title;
}
[self addSubview:_headerView];
```

Good:

```cpp
// Variant 1: Direct access to the mediator dependencies. The `webState` guard
// stays because `GetActiveWebState()` returns `nullptr` when no tab is active.
web::WebState* webState = _webStateList->GetActiveWebState();
BOOL enabled =
    webState && _fooService->IsEligibleForURL(webState->GetVisibleURL());
[_consumer setFeatureEnabled:enabled];

// Variant 2: Direct dereference of the `std::unique_ptr` member.
if (foo_client_->IsReady()) {
  foo_client_->Flush();
}

// Variant 3: Direct use of the non-failable initializer and UTF-16 conversion.
_headerView = [[FooHeaderView alloc] init];
_headerView.title = [NSString cr_fromString16:rawTitle];
[self addSubview:_headerView];
```
