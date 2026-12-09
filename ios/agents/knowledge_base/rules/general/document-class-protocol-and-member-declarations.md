---
name: ios/document-class-protocol-and-member-declarations
description: Comment every non-trivial interface, method, function, and property before its declaration, omit duplicate implementation comments, and comment non-trivial undeclared helpers
rubric: readability
severity: nit
citations:
  - path: docs/documentation_guidelines.md
    heading: Interface / class documentation
    quote: Non-trivial classes or sets of function declarations in header files should include comments with a brief description of the purpose of the class or set of functions as well as examples of expected usage.
  - path: styleguide/objective-c/objective-c.md
    heading: Delineate interface implementations with `#pragma mark -`
    quote: Remember that any method which isn't declared in an interface needs a full method comment.
---

**Rule.** Every non-trivial interface, public or private, needs a comment
describing its purpose. Comment classes before every Objective-C `@interface`
declaration or C++ `class` declaration. Comment protocols before their
`@protocol` declaration. Comment every non-trivial method, function, and
property before its declaration. Omit duplicate comments on implementations of
declared interfaces, including protocol implementations and superclass
overrides. Comment non-trivial undeclared methods and functions before their
implementations. A declaration or helper is trivial only when its signature and
context already state its complete contract, such as simple getters, setters, or
short test helpers.

**Why.** Declarations define each interface's contract where callers read it.
Omitting duplicate comments on implementations of declared interfaces keeps that
contract in one place so comments do not drift. For non-trivial undeclared
methods and functions, the implementation is the only place to state that
contract. Documenting non-trivial contracts while leaving trivial
self-explanatory signatures uncommented keeps comments informative. See
`docs/documentation_guidelines.md`.

## Examples

Bad:

```cpp
// In foo_assistant_mediator.h:
// Bad: Undocumented Objective-C class, non-trivial property, C++ class, and
// non-trivial method.
@interface FooAssistantMediator : NSObject
@property(nonatomic, assign, readonly, getter=isCollapsible) BOOL collapsible;
@end

class FooStateTracker final {
 public:
  int EvictStaleSessions(base::TimeDelta max_age);
};

// Bad: Undocumented protocol and non-trivial method declaration.
@protocol FooSurfaceUpdating <NSObject>
- (void)applyTintColor:(UIColor*)tintColor;
@end

// In foo_presenter.mm:
// Bad: Non-trivial undeclared helper function without a comment.
namespace {
NSTimeInterval EffectiveTransitionDuration(NSTimeInterval duration) {
  return std::clamp(duration, 0.1, 1.0);
}
}  // namespace

@implementation FooPresenter

#pragma mark - FooChildPresenterDelegate

// Bad: Duplicate comment on a declared protocol implementation.
// Called when the presentation completes.
- (void)fooChildPresenter:(FooChildPresenter*)presenter
    didCompleteWithResult:(BOOL)result {
  [self handleCompletionWithResult:result];
}

#pragma mark - Private

// Bad: Non-trivial undeclared private method without a comment.
- (void)updateLayoutWithDuration:(NSTimeInterval)duration {
  [self applyLayoutDuration:EffectiveTransitionDuration(duration)];
}

@end
```

Good:

```cpp
// In foo_assistant_mediator.h:
// Manages menu state and item data for the Foo Assistant.
@interface FooAssistantMediator : NSObject
// YES when the menu can collapse into a compact pill; NO while pinned.
@property(nonatomic, assign, readonly, getter=isCollapsible) BOOL collapsible;
@end

// Tracks Foo sessions for the current profile.
class FooStateTracker final {
 public:
  // Purges sessions inactive longer than `max_age` and returns how many were
  // evicted.
  int EvictStaleSessions(base::TimeDelta max_age);
};

// Receives visual updates for a Foo display surface.
@protocol FooSurfaceUpdating <NSObject>
// Applies `tintColor` to chrome controls, or restores the default theme when
// `tintColor` is `nil`.
- (void)applyTintColor:(UIColor*)tintColor;

// OK: trivial self-explanatory setter left uncommented.
- (void)setBackgroundColor:(UIColor*)color;
@end

// In foo_presenter.mm:
namespace {
// Normalizes `duration` to the [0.1, 1.0]s range so reduced-motion transitions
// stay legible without blocking rapid state changes.
NSTimeInterval EffectiveTransitionDuration(NSTimeInterval duration) {
  return std::clamp(duration, 0.1, 1.0);
}
}  // namespace

@implementation FooPresenter

#pragma mark - FooChildPresenterDelegate

- (void)fooChildPresenter:(FooChildPresenter*)presenter
    didCompleteWithResult:(BOOL)result {
  [self handleCompletionWithResult:result];
}

#pragma mark - Private

// Cancels any in-flight transition and animates the active scene layout over
// the clamped `duration` in seconds.
- (void)updateLayoutWithDuration:(NSTimeInterval)duration {
  [self applyLayoutDuration:EffectiveTransitionDuration(duration)];
}

@end
```
