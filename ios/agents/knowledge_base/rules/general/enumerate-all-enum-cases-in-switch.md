---
name: ios/enumerate-all-enum-cases-in-switch
description: Omit default in switches over project-owned or closed enums to preserve -Wswitch checks, and place NOTREACHED() after exhaustive value-returning switches on trusted values
rubric: readability
severity: should_fix
citations:
  - path: docs/ios/style.md
    heading: NOTIMPLEMENTED and NOTREACHED logging macros
    quote: "`NOTIMPLEMENTED`: This isn't implemented because we don't use it yet. If it's called, then we need to figure out what it should do."
  - path: styleguide/c++/checks.md
    heading: Invariant-verification mechanisms
    quote: '`NOTREACHED()` signals that a piece of code is intended to be unreachable while also terminating if it is in fact reached, as if a `CHECK()` failure.'
---

**Rule.** Omit `default:` in `switch` statements over project-owned or closed
enums so `-Wswitch` catches new enumerators. A `default:` branch is fine for
large external, cross-platform, or open Apple SDK `NS_ENUM` types when only a
small subset applies. Use explicit `case` labels with `NOTREACHED();` for
impossible cases, and place `NOTREACHED();` after exhaustive value-returning
switches. Never use `NOTREACHED();` on untrusted, IPC, disk, or OS-API inputs;
handle those in normal control flow. Use `NOTIMPLEMENTED();` for unimplemented
stubs, and comment intentional `break;` no-ops or `nil`/`nullptr` returns when
non-obvious.

**Why.** Exhaustive switches over project-owned or closed enums keep `-Wswitch`
active when new enumerators are added. Allowing `default:` on large external or
SDK enums avoids boilerplate for unhandled future values. Restricting
`NOTREACHED();` to Chromium invariants prevents crashes on untrusted or OS-API
inputs, while post-switch `NOTREACHED();` guards value-returning switches
without silencing `-Wswitch`. Explicit `NOTIMPLEMENTED();` and brief comments
distinguish stubs and intentional no-ops from accidental omissions.

## Examples

Bad:

```cpp
// Bad: 'default:' inside switch silences -Wswitch when new enum values are
// added.
switch (document_kind) {
  case ExampleDocumentKind::kIdentity:
    ShowDocumentSummary();
    break;
  default:
    break;
}

// Bad: Placing 'default: NOTREACHED()' inside switch suppresses exhaustiveness
// warnings.
NSString* IdentifierForMode(ExampleModeOption option) {
  switch (option) {
    case ExampleModeOption::kStandard:
      return @"standard";
    default:
      NOTREACHED();
  }
}

// Bad: Silent break for an unimplemented stub without NOTIMPLEMENTED().
switch (item_type) {
  case ExampleItemType::kStandard:
    ConfigureStandardItem();
    break;
  case ExampleItemType::kPendingFeature:
    break;
}
```

Good:

```cpp
// Good: Enumerate all cases of a project-owned enum without default; explicit
// NOTREACHED() for impossible cases.
switch (document_kind) {
  case ExampleDocumentKind::kIdentity:
    ShowDocumentSummary();
    break;
  case ExampleDocumentKind::kReceipt:
  case ExampleDocumentKind::kArchive:
    NOTREACHED();  // Invariant: only identity documents reach this mediator.
}

// Good: Exhaustive switch with NOTREACHED() placed after the block for
// out-of-range protection on trusted values.
NSString* IdentifierForMode(ExampleModeOption option) {
  switch (option) {
    case ExampleModeOption::kStandard:
      return @"standard";
    case ExampleModeOption::kNone:
      return nil;
  }
  NOTREACHED();
}

// Good: NOTIMPLEMENTED() for an unimplemented stub, and a brief comment for a
// non-obvious intentional no-op.
switch (item_type) {
  case ExampleItemType::kStandard:
    ConfigureStandardItem();
    break;
  case ExampleItemType::kPendingFeature:
    NOTIMPLEMENTED();
    break;
  case ExampleItemType::kHeaderOnly:
    // Header-only items do not need configuration.
    break;
}

// Good: default: is fine when handling a small subset of an open Apple SDK
// NS_ENUM, and OS-API values are handled without NOTREACHED().
switch (gesture.state) {
  case UIGestureRecognizerStateBegan:
    StartTrackingGesture();
    break;
  case UIGestureRecognizerStateEnded:
    FinishTrackingGesture();
    break;
  default:
    break;
}
```
