---
name: ios/delegate-methods-pass-sender-as-first-parameter
description: Conform Objective-C delegate and observer protocols to NSObject, pass the delegating object first in delegates (usually in observer bridges), and use qualified Cocoa selector names
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Protocol Naming and Design Conventions
    quote: Every method in a delegate protocol must pass the delegating object (`self`) as its first parameter, and should not pass additional parameters that are already available from the delegating object's public API.
  - path: ios/architecture/coordinators.md
    heading: Coordinator Delegates
    quote: A coordinator delegate protocol should follow standard Objective-C delegation conventions, including passing the delegating coordinator as the first argument.
  - path: styleguide/objective-c/objective-c.md
    heading: Objective-C++ style matches the language
    quote: Within an Objective-C++ source file, follow the style for the language of the function or method you're implementing.
---

**Rule.** Declare Objective-C delegate (`<Sender>Delegate`) and observer-bridge
(`<Service>Observing`) protocols conforming to `<NSObject>`. Pass the delegating
object (`self`) as the first parameter in delegate methods. `<Service>Observing`
bridges usually pass the sender first as well. Prefix event and decision
selectors with the specific delegating class or service name plus
`did`/`will`/`should`—never bare UIKit names or generic prefixes. Reserve
imperative actions for `*Commands` protocols, and lead value-returning queries
with the returned noun phrase (such as `-viewForZoomingInScrollView:`).

**Why.** Objective-C selectors share one global dispatch namespace without
parameter-type overloading. Specific class prefixes prevent selector collisions
when one coordinator or mediator implements several protocols, and `<NSObject>`
conformance provides runtime checks like `respondsToSelector:`. The
first-parameter sender convention lets multi-instance receivers identify the
source and query its state. Event, decision, and query names keep delegation
distinct from imperative `*Commands` dispatch.

## Examples

Bad:

```cpp
// Imperative command, missing <NSObject>, or colliding with UIKit lifecycle:
@protocol FooEditDelegate
- (void)displayEditMenu;
- (void)viewDidDisappear;
@end

// Generic class prefix and missing delegating object parameter:
@protocol FooCardViewDelegate <NSObject>
- (void)viewControllerDidTapClose;
@end

// Coordinator delegate with bare keyword or sender not passed first:
@protocol FooCoordinatorDelegate <NSObject>
- (void)fooCoordinatorCompletion:(FooCoordinator*)coordinator;
- (void)fooDidCompleteWithResult:(FooCoordinatorResult)result
                     coordinator:(FooCoordinator*)coordinator;
@end
```

Good:

```cpp
// Conforms to <NSObject>, prefixed with delegating class, passes sender:
@protocol FooHeaderDelegate <NSObject>
- (void)fooHeaderDidTapTitle:(FooHeader*)header;
- (void)fooHeaderViewDidDisappear:(FooHeader*)header;
@end

// Specific class prefix and passes the delegating object first:
@protocol FooCardViewDelegate <NSObject>
- (void)fooCardViewDidTapClose:(FooCardView*)cardView;
@end

// Coordinator delegate in standard delegate grammar, coordinator first:
@protocol FooCoordinatorDelegate <NSObject>
- (void)fooCoordinatorDidComplete:(FooCoordinator*)coordinator;
- (void)fooCoordinator:(FooCoordinator*)coordinator
 didCompleteWithResult:(FooCoordinatorResult)result;
@end
```
