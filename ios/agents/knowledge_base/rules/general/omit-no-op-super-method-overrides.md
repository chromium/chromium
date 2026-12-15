---
name: ios/omit-no-op-super-method-overrides
description: Omit Objective-C overrides and initializer redeclarations that do not change superclass behavior
rubric: readability
severity: should_fix
citations:
  - path: ios/architecture/coordinators.md
    heading: Subclassing `ChromeCoordinator`
    quote: The `-start` and `-stop` template methods for subclasses to override (their base implementations are no-ops).
---

**Rule.** Omit Objective-C overrides and initializer redeclarations that do not
change superclass behavior. Do not override a method (such as `-viewDidLoad`,
`-setUp`, or `-init`) only to call the same method on `super` with the same
arguments. Omit empty overrides of template methods, such as `-start` and
`-stop` on `ChromeCoordinator`. Do not redeclare
`- (instancetype)init NS_DESIGNATED_INITIALIZER;` on a direct `NSObject`
subclass that neither overrides `-init` nor declares another initializer.

**Why.** A subclass inherits every superclass method, and it inherits the
superclass's designated initializers when it declares none of its own. Relying
on inheritance makes real overrides stand out and avoids churn when superclass
signatures change.

## Examples

Bad:

```cpp
// Variant 1: Method override that only calls super.
@implementation FooViewController

- (void)viewDidLoad {
  [super viewDidLoad];
}

@end

// Variant 2: Empty override of a template method (-stop).
@implementation FooCoordinator

- (void)stop {
}

@end

// Variant 3: Redeclaration and super-only override of NSObject's -init, the
// only initializer of the class.
@interface FooItem : NSObject

- (instancetype)init NS_DESIGNATED_INITIALIZER;

@end

@implementation FooItem

- (instancetype)init {
  return [super init];
}

@end
```

Good:

```cpp
// Variant 1: Omit -viewDidLoad when the subclass adds no setup.
@implementation FooViewController
@end

// Variant 2: Omit -stop when no teardown is needed.
@implementation FooCoordinator
@end

// Variant 3: Inherit NSObject's designated -init.
@interface FooItem : NSObject
@end

@implementation FooItem
@end
```
