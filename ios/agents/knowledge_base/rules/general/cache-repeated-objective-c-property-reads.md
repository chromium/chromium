---
name: ios/cache-repeated-objective-c-property-reads
description: Store a repeatedly read Objective-C property in a local variable and reuse it across the method
rubric: design
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Properties and Instance Variables
    quote: Avoid repeatedly calling the same property in a method. Instead, use a local variable to store the value and reuse it over the rest of the method (see the Google Objective-C Style Guide).
  - path: docs/mac/arc.md
    heading: The basics of ARC
    quote: Objective-C objects are accessed via pointer. The most straightforward way of thinking about ARC is that, while in classic manual reference counting, those pointers are raw pointers and the programmer is in charge of writing the appropriate retain and release messages, with ARC, all pointers to Objective-C objects are smart pointers
---

**Rule.** Avoid repeatedly reading the same Objective-C property within a
method; store its value in a local variable and reuse that local. This includes
chained Objective-C properties such as `self.view.window.rootViewController`.
When `self.profile` or `self.browser` is already stored in a local variable,
reuse that local instead of reading the Objective-C property again.

This rule does not apply to test code (unit tests, EarlGrey tests, fakes, and
test utilities), where repeated reads such as `self.viewController.view` keep
setup and expectations readable and the performance cost is irrelevant.

**Why.** Each Objective-C property read uses dynamic message dispatch and can
introduce ARC retain and release calls that the compiler cannot optimize away.
Storing a repeatedly read Objective-C property in a local variable reduces
generated code, keeps the value consistent across the method, and simplifies
repeated expressions. See
`ios/best_practices.md#properties-and-instance-variables`.

## Examples

Bad:

```cpp
// Variant 1: Re-reading self.baseViewController and self.browser repeatedly.
- (void)start {
  _firstCoordinator = [[FooFirstCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser];
  _secondCoordinator = [[FooSecondCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser];
  [_firstCoordinator start];
  [_secondCoordinator start];
}

// Variant 2: Repeating a chained Objective-C property read.
- (void)attachChildViewController:(UIViewController*)childViewController
               fromViewController:(UIViewController*)hostViewController {
  [hostViewController.view.window.rootViewController
      addChildViewController:childViewController];
  childViewController.view.frame =
      hostViewController.view.window.rootViewController.view.bounds;
  [hostViewController.view.window.rootViewController.view
      addSubview:childViewController.view];
  [childViewController
      didMoveToParentViewController:hostViewController.view.window
                                        .rootViewController];
}
```

Good:

```cpp
// Variant 1: Store self.baseViewController and self.browser in local variables.
- (void)start {
  UIViewController* baseViewController = self.baseViewController;
  Browser* browser = self.browser;
  _firstCoordinator = [[FooFirstCoordinator alloc]
      initWithBaseViewController:baseViewController
                         browser:browser];
  _secondCoordinator = [[FooSecondCoordinator alloc]
      initWithBaseViewController:baseViewController
                         browser:browser];
  [_firstCoordinator start];
  [_secondCoordinator start];
}

// Variant 2: Store the chained Objective-C property in a local variable.
- (void)attachChildViewController:(UIViewController*)childViewController
               fromViewController:(UIViewController*)hostViewController {
  UIViewController* rootViewController =
      hostViewController.view.window.rootViewController;
  [rootViewController addChildViewController:childViewController];
  UIView* rootView = rootViewController.view;
  UIView* childView = childViewController.view;
  childView.frame = rootView.bounds;
  [rootView addSubview:childView];
  [childViewController didMoveToParentViewController:rootViewController];
}
```
