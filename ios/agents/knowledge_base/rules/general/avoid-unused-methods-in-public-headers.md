---
name: ios/avoid-unused-methods-in-public-headers
description: Declare methods, properties, and categories in public headers only when external production callers use them
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Modifying Existing and Legacy Code
    quote: Fix small issues in code you touch—typos in comments or identifiers, method grouping, or dead methods and classes. When deleting dead code, also delete any newly unreferenced helpers, `#import` directives, and `BUILD.gn` dependencies.
  - path: ios/best_practices.md
    heading: Ordering Stacked CLs
    quote: When splitting a feature across a chain of CLs, start from the integration point in existing code and build inward.
  - path: docs/cl_tips.md
    heading: Encapsulate complexity, but don’t over-abstract
    quote: Allowing for extensibility when it’s not necessary, creating abstractions where something concrete would suffice, or reaching for a design pattern when something simpler would work equally well adds unnecessary complexity to the codebase. The codebase is inherently mutable and additional abstractions can be added _if and when_ they are needed.
---

**Rule.** Declare a method, function, `@property`, or category in a public
header only when external production callers (non-test code outside its
implementation file) use it. Keep file-internal helpers in `@implementation`, an
anonymous namespace, or a C++ `private:` section. Move test-only hooks to a
dedicated testing header (`+testing.h`) or mark them `ForTesting` instead of
exposing them as general public API. When a CL removes the last caller, delete
the declaration and its definition. Allow a companion that completes a utility
API (such as a width accessor next to a height accessor) and base test-fixture
methods that subclasses call. Skip a declaration when the CL description says
its callers are in a stacked CL or a downstream repository.

**Why.** A public header is the contract a component offers its callers. Readers
learn the component from it, and owners must keep every declaration in it
working. An API is easy to add in the CL that introduces its first caller. See
`ios/best_practices.md#ordering-stacked-cls` and
`ios/best_practices.md#modifying-existing-and-legacy-code`.

## Examples

Bad:

```cpp
// Variant 1: Unused @property in a public header:
@interface FooViewController : UIViewController
@property(nonatomic, weak) id<FooMutator> mutator;
// Unused; no external caller reads or sets this property.
@property(nonatomic, copy) NSString* subtitle;
@end

// Variant 2: Speculative C++ virtual method with no callers:
class FooService {
 public:
  virtual ~FooService() = default;
  virtual bool IsEnabled() const = 0;
  // Speculative; no callers exist yet.
  virtual void ResetCache() = 0;
};

// Variant 3: Internal helper declared in the public header:
// foo_coordinator.h
@interface FooCoordinator : ChromeCoordinator
// Only called from foo_coordinator.mm.
- (void)stopChildCoordinator;
@end

// Variant 4: Unreferenced category left behind after cleanup:
// foo_item+formatting.h
@interface FooItem (Formatting)
- (NSString*)formattedTitle;
@end

// Variant 5: Test-only method declared in a public header:
// foo_mediator.h
@interface FooMediator : NSObject
// Only called by foo_mediator_unittest.mm.
- (NSUInteger)cachedItemCount;
@end
```

Good:

```cpp
// Variant 1: Omit the unused @property from the public header:
@interface FooViewController : UIViewController
@property(nonatomic, weak) id<FooMutator> mutator;
@end

// Variant 2: Add the method in the CL that introduces its first caller:
class FooService {
 public:
  virtual ~FooService() = default;
  virtual bool IsEnabled() const = 0;
};

// Variant 3: Keep the internal helper in @implementation:
// foo_coordinator.h
@interface FooCoordinator : ChromeCoordinator
@end

// foo_coordinator.mm
@implementation FooCoordinator {
  ChromeCoordinator* _childCoordinator;
}

#pragma mark - Private

// Stops and clears the active child coordinator.
- (void)stopChildCoordinator {
  [_childCoordinator stop];
  _childCoordinator = nil;
}

@end

// Variant 4: Delete the category once its last caller is gone:
// (Delete foo_item+formatting.h and foo_item+formatting.mm.)

// Variant 5: Move test-only hooks to a dedicated testing header:
// foo_mediator.h
@interface FooMediator : NSObject
@end

// foo_mediator+testing.h
@interface FooMediator (Testing)
- (NSUInteger)cachedItemCount;
@end
```
