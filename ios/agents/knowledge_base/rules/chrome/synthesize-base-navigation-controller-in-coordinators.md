---
name: ios/synthesize-base-navigation-controller-in-coordinators
description: Synthesize baseNavigationController in ChromeCoordinator subclasses that push onto an existing navigation stack instead of downcasting baseViewController or declaring an unsynthesized ivar. Omit the synthesis in other coordinators.
rubric: readability
severity: should_fix
citations:
  - path: ios/architecture/coordinators.md
    heading: Subclassing `ChromeCoordinator`
    quote: A subclass may define a custom designated initializer when it needs invocation-specific configuration that cannot be obtained from `Browser` (such as an entry point or the item to act on), or when it pushes onto an existing navigation stack via `-initWithBaseNavigationController:browser:`
  - path: ios/architecture/coordinators.md
    heading: Modal Presentation and Navigation Stacks
    quote: If each screen is an independent feature, the flow coordinator starts a child coordinator for each one, passing it the navigation controller. Each screen coordinator pushes its view controller in `-start` and pops it in `-stop`
---

**Rule.** In `ChromeCoordinator` subclasses that push onto an existing
navigation stack, add
`@synthesize baseNavigationController = _baseNavigationController;` and assign
`_baseNavigationController` in `-initWithBaseNavigationController:browser:`. If
the coordinator only pushes, mark that initializer `NS_DESIGNATED_INITIALIZER`
and `-initWithBaseViewController:browser:` `NS_UNAVAILABLE`. Use
`baseNavigationController` instead of downcasting `self.baseViewController`, and
do not declare an unsynthesized `_baseNavigationController` ivar. Omit
`@synthesize baseNavigationController` in modal, contained, or other
coordinators without a parent navigation stack.

**Why.** `ChromeCoordinator` declares `baseNavigationController` as a read-only
`weak` property whose inherited getter always returns `nil`. Taking a
`UINavigationController*` in a designated initializer with
`-initWithBaseViewController:browser:` `NS_UNAVAILABLE` checks the type at
compile time instead of casting at runtime. Synthesizing
`baseNavigationController` creates a `weak` backing ivar and overrides that
getter. An unsynthesized `_baseNavigationController` ivar leaves
`self.baseNavigationController` `nil` and retains the navigation controller
unless marked `__weak`. Coordinators without a parent stack have nothing to
store, so `@synthesize` adds an unused ivar and getter. See
ios/architecture/coordinators.md#subclassing-chromecoordinator.

## Examples

Bad:

```cpp
// Variant 1: Downcasting self.baseViewController instead of taking a
// UINavigationController and synthesizing baseNavigationController.
@implementation PushedCoordinator {
  FooViewController* _viewController;
}

- (void)start {
  _viewController = [[FooViewController alloc] init];
  UINavigationController* navigationController =
      base::apple::ObjCCastStrict<UINavigationController>(
          self.baseViewController);
  [navigationController pushViewController:_viewController animated:YES];
}
@end

// Variant 2: Unsynthesized _baseNavigationController ivar leaves
// self.baseNavigationController nil and retains the navigation controller.
@implementation DetailCoordinator {
  FooViewController* _viewController;
  UINavigationController* _baseNavigationController;
}

- (instancetype)initWithBaseNavigationController:
                    (UINavigationController*)navigationController
                                         browser:(Browser*)browser {
  self = [super initWithBaseViewController:navigationController
                                   browser:browser];
  if (self) {
    _baseNavigationController = navigationController;
  }
  return self;
}

- (void)start {
  _viewController = [[FooViewController alloc] init];
  [_baseNavigationController pushViewController:_viewController animated:YES];
}
@end

// Variant 3: Modal coordinator synthesizing unused baseNavigationController.
@implementation ModalCoordinator {
  FooViewController* _viewController;
}

@synthesize baseNavigationController = _baseNavigationController;

- (void)start {
  _viewController = [[FooViewController alloc] init];
  [self.baseViewController presentViewController:_viewController
                                        animated:YES
                                      completion:nil];
}
@end
```

Good:

```cpp
// Variants 1 and 2: Declare the designated initializer, synthesize
// baseNavigationController instead of downcasting or declaring a manual ivar,
// assign it in init, and push via self.baseNavigationController.
@interface PushedCoordinator : ChromeCoordinator
- (instancetype)initWithBaseNavigationController:
                    (UINavigationController*)navigationController
                                         browser:(Browser*)browser
    NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser NS_UNAVAILABLE;
@end

@implementation PushedCoordinator {
  FooViewController* _viewController;
}

@synthesize baseNavigationController = _baseNavigationController;

- (instancetype)initWithBaseNavigationController:
                    (UINavigationController*)navigationController
                                         browser:(Browser*)browser {
  self = [super initWithBaseViewController:navigationController
                                   browser:browser];
  if (self) {
    _baseNavigationController = navigationController;
  }
  return self;
}

- (void)start {
  _viewController = [[FooViewController alloc] init];
  [self.baseNavigationController pushViewController:_viewController
                                           animated:YES];
}
@end

// Variant 3: Modal coordinator omits unused baseNavigationController synthesis.
@implementation ModalCoordinator {
  FooViewController* _viewController;
}

- (void)start {
  _viewController = [[FooViewController alloc] init];
  [self.baseViewController presentViewController:_viewController
                                        animated:YES
                                      completion:nil];
}
@end
```
