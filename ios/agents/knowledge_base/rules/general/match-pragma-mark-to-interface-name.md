---
name: ios/match-pragma-mark-to-interface-name
description: 'Group Objective-C and Objective-C++ method implementations under #pragma mark - <Name> in header declaration order, with private helpers in private or protocol-helper sections'
rubric: readability
severity: should_fix
citations:
  - path: styleguide/objective-c/objective-c.md
    heading: Delineate interface implementations with `#pragma mark -`
    quote: To keep implementation files organized and navigable, method implementations should be clearly grouped by the interfaces they implement, and each such group should be marked with a `#pragma mark -`, followed by the interface name (see examples below). This kind of grouping should happen for the implementations's public methods, superclass methods, private methods, and each protocol the implementation conforms to. In each group, methods should appear in the same order they are defined in the corresponding interface declaration.
---

**Rule.** Group Objective-C and Objective-C++ method implementations under
`#pragma mark - <Name>` sections matching each interface, superclass, or
protocol name (such as `#pragma mark - UIViewController` or
`#pragma mark - FooConsumer`). Avoid generic umbrella marks like
`#pragma mark - Protocols`, arbitrary subdivided marks, or duplicate sections.
Keep each protocol or superclass section limited to methods it declares, and
match the header's declaration order (relaxed for UIKit subclass overrides).
Place public methods under `#pragma mark - Public`, and custom accessors under
`#pragma mark - Properties` or `#pragma mark - Public Properties`. Place private
helpers under `#pragma mark - Private` or `#pragma mark - Private methods`, or
group protocol-specific helpers under `#pragma mark - <Protocol> helpers`
directly after that protocol section.

**Why.** Exact `#pragma mark -` sections keep implementation files navigable and
show which interface, superclass, or protocol each method implements. Matching
header declaration order makes implementations easy to compare against headers
during code review. Grouping each interface into a single section keeps related
methods together. See `styleguide/objective-c/objective-c.md`.

## Examples

Bad:

```cpp
// In header (foo_consumer.h), FooConsumer declares:
// - (void)displayFooSummary;
// - (void)setFooItems:(NSArray<NSString*>*)items;

@implementation FooViewController

#pragma mark - Initialization
- (instancetype)initWithConfig:(FooConfig*)config { ... }
// Bad: Property setter and private initializer placed in Initialization.
- (void)setFooExpanded:(BOOL)fooExpanded { _fooExpanded = fooExpanded; }
- (instancetype)initWithStyle:(NSInteger)style { ... }

#pragma mark - Public
- (void)reloadFooData { ... }
// Bad: Protocol divider inserted between related public methods.
#pragma mark - FooBannerDelegate
- (void)focusFirstFooField { ... }

// Bad: Subdivided protocol mark and undeclared helper inside protocol section.
#pragma mark - FooBannerDelegate (Links)
- (void)fooBanner:(FooBannerView*)banner didTapLinkURL:(NSURL*)linkURL { ... }
- (void)applyFooBannerAppearance { ... }

// Bad: Generic umbrella mark and method order inverted from header.
#pragma mark - Protocols
- (void)setFooItems:(NSArray<NSString*>*)items { ... }
- (void)displayFooSummary { ... }

#pragma mark - Private
// Bad: Superclass override placed under Private instead of UIViewController.
- (void)viewSafeAreaInsetsDidChange {
  [super viewSafeAreaInsetsDidChange];
}

// Bad: Duplicate Private section.
#pragma mark - Private
- (void)resetFooState { ... }

@end
```

Good:

```cpp
// In header (foo_consumer.h), FooConsumer declares:
// - (void)displayFooSummary;
// - (void)setFooItems:(NSArray<NSString*>*)items;

@implementation FooViewController

#pragma mark - Initialization

- (instancetype)initWithConfig:(FooConfig*)config { ... }

#pragma mark - Public Properties

- (void)setFooExpanded:(BOOL)fooExpanded { _fooExpanded = fooExpanded; }

#pragma mark - Public

- (void)reloadFooData { ... }
- (void)focusFirstFooField { ... }

#pragma mark - UIViewController

- (void)viewSafeAreaInsetsDidChange {
  [super viewSafeAreaInsetsDidChange];
}

#pragma mark - FooBannerDelegate

- (void)fooBanner:(FooBannerView*)banner didTapLinkURL:(NSURL*)linkURL { ... }

#pragma mark - FooBannerDelegate helpers

- (void)applyFooBannerAppearance { ... }

#pragma mark - FooConsumer

// Good: Method definition order matches header declaration order.
- (void)displayFooSummary { ... }
- (void)setFooItems:(NSArray<NSString*>*)items { ... }

#pragma mark - Private

- (instancetype)initWithStyle:(NSInteger)style { ... }
- (void)resetFooState { ... }

@end
```
