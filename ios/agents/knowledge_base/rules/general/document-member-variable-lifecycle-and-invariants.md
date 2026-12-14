---
name: ios/document-member-variable-lifecycle-and-invariants
description: Document member variables, ivars, and Objective-C properties with their role, lifecycle, defaults, and non-nil invariants using concise noun phrases
rubric: readability
severity: should_fix
citations:
  - path: https://google.github.io/styleguide/cppguide.html#Variable_Comments
    heading: Variable Comments > Class Data Members
    quote: Each class data member (also called an instance variable or member variable) should have a comment describing its purpose.
  - path: ios/best_practices.md
    heading: Managing C++ Lifetimes and Pointers
    quote: For unowned references, use `const raw_ref<T>` (from `base/memory/raw_ref.h`) when the reference can never be null, `raw_ptr<T>` (from `base/memory/raw_ptr.h`) when it may be null or reassigned, and `base::WeakPtr<T>` when the pointee may be destroyed asynchronously.
  - path: styleguide/objective-c/objective-c.md
    heading: Nullability annotations in the `ios/` directory
    quote: Nullability annotations, such as `nonnull` and `nullable`, may not be used in the `ios/` directory. This differs from the Google Objective-C Style Guide, which permits these annotations.
  - path: docs/documentation_guidelines.md
    heading: Interface / class documentation
    quote: Class and function declarations in header files describe to the world how a piece of code should be used.
---

**Rule.** Precede non-obvious class data members, Objective-C ivars, and
`@property` declarations in `.h`, `.cc`, and `.mm` files with comments stating
their role, scope, units, and cache invalidation invariants. Document ownership
and non-obvious lifecycle contracts for non-owning pointers (`raw_ptr`,
`raw_ref`, `__weak`) and service or observer members. On Objective-C properties,
document default values, pre-presentation timing constraints, and
`CHECK`-enforced non-`nil` invariants. Use concise noun phrases describing the
stored state (`// Service used to...`, `// Whether...`) rather than getter
phrasing (`Returns...`), caller meta-phrasing (`Enables the caller...`), or
verbose auxiliary clauses. It is not necessary to add comments stating that
private `.mm` ivars are cleared in `-stop` or `-disconnect`.

**Why.** Member and property comments form the state contract for a class.
Because `//ios/` disallows `nonnull` and `nullable` annotations, prose comments
are how callers learn non-`nil` invariants, defaults, and pre-presentation
timing constraints. Explicit ownership, identifier scope, and cache invalidation
notes keep lifetime invariants clear across files, without requiring boilerplate
`-stop` or `-disconnect` notes when cleanup is already visible in the same `.mm`
file. Concise noun phrases accurately describe stored data rather than method
calls.

## Examples

Bad:

```cpp
struct FooExtractionContext {
  // Bad: Ambiguous entity token and undocumented cache invalidation.
  std::optional<FooFrameToken> frame_token;
  std::map<CGFloat, Callback> icon_callbacks;
  // Bad: Verbose clause and accessor phrasing.
  // The Service is used to get the user's sign-in status.
  raw_ptr<FooAuthService> auth_service;
};

@interface FooBadgeView : UIView
// Bad: Undocumented role, default value, and non-nil CHECK precondition.
@property(nonatomic, weak) id<FooBadgeMutator> mutator;
@property(nonatomic, strong) UIColor* badgeColor;
// Bad: Caller meta-phrasing ('Enables the caller...') and getter phrasing
// ('Returns...').
// Enables the caller to customize the font.
@property(nonatomic, strong) UIFont* badgeFont;
// Returns a recommended title to display.
@property(nonatomic, copy, readonly) NSString* dialogTitle;
@end
```

Good:

```cpp
struct FooExtractionContext {
  // Token identifying the target frame being extracted.
  std::optional<FooFrameToken> frame_token;
  // Map of icon sizes to callbacks; cleared when the active provider changes.
  std::map<CGFloat, Callback> icon_callbacks;
  // Service used to check the user's sign-in status. Managed by
  // KeyedServiceFactory.
  raw_ptr<FooAuthService> auth_service;
};

@interface FooBadgeView : UIView
// Mutator for receiving user interaction events from the badge view.
@property(nonatomic, weak) id<FooBadgeMutator> mutator;
// Background color for empty state badges; cannot be nil.
@property(nonatomic, strong) UIColor* badgeColor;
// Changing this after the view is presented does not re-render live subviews.
// Default is `[UIFont preferredFontForTextStyle:UIFontTextStyleFootnote]`.
@property(nonatomic, strong) UIFont* badgeFont;
// Recommended title to display to the user.
@property(nonatomic, copy, readonly) NSString* dialogTitle;
@end

@implementation FooMediator {
  // Service used to update user preferences.
  raw_ptr<FooService> _fooService;
}
@end
```
