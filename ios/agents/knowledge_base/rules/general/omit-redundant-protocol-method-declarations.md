---
name: ios/omit-redundant-protocol-method-declarations
description: Omit Objective-C method, property, and protocol conformance declarations already provided by a superclass, adopted protocol, or the class's public @interface
rubric: readability
severity: should_fix
---

**Rule.** Omit an Objective-C method, property, or protocol conformance
declaration from a class `@interface` or class extension when a superclass,
adopted protocol, or the class's public `@interface` already declares it.
Redeclare a method only to change its return type or attributes, such as marking
a superclass initializer `NS_UNAVAILABLE`. Redeclare a property only to change
its type or attributes, such as from `readonly` to `readwrite`, or to
auto-synthesize a protocol property.

**Why.** An Objective-C class inherits methods, properties, and protocol
conformances from its superclass and adopted protocols. A class extension adds
to the class's public `@interface` instead of replacing it. Declaring each
method, property, and conformance once keeps every `@interface` focused on what
it adds or changes and prevents signature or comment drift.

## Examples

Bad:

```cpp
// Variant 1: Redeclaring methods already declared in FooMutator.
@protocol FooMutator <NSObject>
- (void)reloadItems;
- (void)deleteItemAtIndex:(NSUInteger)index;
@end

@interface FooMediator : NSObject <FooMutator>
- (void)disconnect;
- (void)reloadItems;
- (void)deleteItemAtIndex:(NSUInteger)index;
@end

// Variant 2: Redeclaring a method already declared in ChromeCoordinator.
@interface FooCoordinator : ChromeCoordinator
- (void)start;
@end

// Variant 3: Repeating FooConsumer, already adopted in the public @interface.
// foo_view_controller.h
@interface FooViewController : UIViewController <FooConsumer>
@end

// foo_view_controller.mm
@interface FooViewController () <FooConsumer, UITextFieldDelegate>
@end
```

Good:

```cpp
// Variant 1: Declare only methods FooMediator adds, not FooMutator methods.
@protocol FooMutator <NSObject>
- (void)reloadItems;
- (void)deleteItemAtIndex:(NSUInteger)index;
@end

@interface FooMediator : NSObject <FooMutator>
- (void)disconnect;
@end

// Variant 2: Inherit superclass method declarations without redeclaring them.
@interface FooCoordinator : ChromeCoordinator
@end

// Variant 3: List only private protocol conformances in the class extension.
// foo_view_controller.h
@interface FooViewController : UIViewController <FooConsumer>
@end

// foo_view_controller.mm
@interface FooViewController () <UITextFieldDelegate>
@end
```
