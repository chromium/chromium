---
name: ios/use-objc-cast-strict-for-objective-c-downcasting
description: 'Use base::apple::ObjCCastStrict<T> or ObjCCast<T> for Objective-C downcasts instead of raw casts or isKindOfClass: checks, and base/apple/bridging.h or __bridge casts for CoreFoundation bridging'
rubric: readability
severity: should_fix
citations:
  - path: docs/ios/style.md
    heading: Use ObjCCast<T> and ObjCCastStrict<T>
    quote: 'As the C++ style guide tells you, we never use C casts and prefer `static_cast<T>` and `dynamic_cast<T>`. However, for Objective-C casts we have two specific casts: `base::apple::ObjCCast<T>arg` is similar to `dynamic_cast<T>`, and `ObjCCastStrict` `DCHECKs` against that class.'
---

**Rule.** Downcast Objective-C pointers in Objective-C++ with
`base::apple::ObjCCastStrict<T>` or `base::apple::ObjCCast<T>` instead of
`static_cast<T*>`, C-style casts (`(Type*)obj`), or manual `isKindOfClass:`
checks followed by casts. Use `ObjCCastStrict<T>` when internal invariants
guarantee type `T` or `nil` (such as internal collections or trait stores). Use
`ObjCCast<T>` for polymorphic or untrusted inputs (such as IPC or JavaScript
results) and handle `nil` safely; never use `ObjCCastStrict<T>` on untrusted
inputs. For CoreFoundation toll-free bridging under ARC, use
`base/apple/bridging.h` helpers (`CFToNSPtrCast`, `NSToCFPtrCast`) or
`(__bridge ...)` casts, paired with `CFCast`/`ObjCCast` when downcasting.

**Why.** Raw C-style casts and `static_cast` skip Objective-C runtime type
verification, whereas `ObjCCastStrict<T>` enforces internal invariants with
`CHECK` while tolerating `nil`. For polymorphic or untrusted inputs,
`ObjCCast<T>` checks the runtime class in one expression and returns `nil` on
mismatch without terminating the process. `base/apple/bridging.h` helpers and
ARC `__bridge` casts make CoreFoundation ownership transfers explicit. See
`docs/ios/style.md`.

## Examples

Bad:

```cpp
// C-style cast or static_cast bypassing runtime verification:
auto* label = static_cast<UILabel*>(subview);
FooCellContentView* cell = (FooCellContentView*)[config makeContentView];

// Silent ObjCCast swallowing bugs on internal trait store or collection:
FooColorPalette* palette = base::apple::ObjCCast<FooColorPalette>(
    [self.mutableTraits objectForTrait:[FooTrait class]]);

// Redundant isKindOfClass before downcasting instead of conditional ObjCCast:
if ([item isKindOfClass:[FooItem class]]) {
  FooItem* fooItem = (FooItem*)item;
  [fooItem performAction];
}

// ObjCCastStrict crashes process via CHECK on untrusted JS / IPC input:
std::move(callback).Run(base::apple::ObjCCastStrict<NSString>(result), error);
```

Good:

```cpp
// Strict downcast asserting expected type for internal objects and traits:
UILabel* label = base::apple::ObjCCastStrict<UILabel>(subview);
FooCellContentView* cell =
    base::apple::ObjCCastStrict<FooCellContentView>([config makeContentView]);
FooColorPalette* palette = base::apple::ObjCCastStrict<FooColorPalette>(
    [self.mutableTraits objectForTrait:[FooTrait class]]);

// Conditional downcast safely combined in a single ObjCCast expression:
if (FooItem* fooItem = base::apple::ObjCCast<FooItem>(item)) {
  [fooItem performAction];
}

// Safe dynamic cast returning nil on mismatch for external or untrusted inputs:
std::move(callback).Run(base::apple::ObjCCast<NSString>(result), error);
```
