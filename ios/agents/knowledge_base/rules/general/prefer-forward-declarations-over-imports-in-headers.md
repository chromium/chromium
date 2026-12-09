---
name: ios/prefer-forward-declarations-over-imports-in-headers
description: 'Prefer forward declarations over #import or #include in headers when types appear only by pointer, reference, or signature'
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Headers, Imports, and Declaration Order
    quote: In `.h` files, forward-declare classes and protocols (`@class`, `@protocol`, `class`) whenever the full definition is not needed (such as for pointer/`id` parameters, properties, and return types), and `#import` the full headers in the `.mm` file. (You must still `#import` the header when subclassing, conforming to a protocol in `@interface`, or using a C++ value type or type alias.)
  - path: styleguide/c++/c++.md
    heading: 'Forward declarations vs. #includes'
    quote: Unlike the Google style guide, Chromium style prefers forward declarations to `#includes` where possible. This can reduce compile times and result in fewer files needing recompilation when a header changes.
---

**Rule.** In `.h` files, prefer forward declarations (`class`, `struct`,
`@class`, `@protocol`, `enum class`) over `#import` or `#include` when types
appear only by pointer, reference, protocol (`id<Foo>`), or signature. Move full
`#import` or `#include` directives to the `.mm` or `.cc` file. Import defining
headers in `.h` only when required for inheritance, protocol adoption, by-value
storage, value templates (`std::optional<T>`), or type aliases (`using`,
`typedef`).

**Why.** Chromium style prefers forward declarations over `#import` and
`#include` directives in headers when full definitions are not needed. Forward
declarations keep header interfaces decoupled, shrink translation units, and
limit downstream recompilation when a referenced type changes. See
`ios/best_practices.md#headers-imports-and-declaration-order`.

## Examples

Bad:

```cpp
// Bad: Unnecessary header imports and a forward-declared type alias.
#import "ios/chrome/browser/foo/ui/foo_color_palette.h"
#import "ios/chrome/browser/shared/public/commands/foo_commands.h"

// Error: Type alias (using FooPassKey = base::PassKey<FooHost>) cannot be
// forward-declared.
class FooPassKey;

@interface FooCardView : UIView
@property(nonatomic, strong) FooColorPalette* fooPalette;
@property(nonatomic, weak) id<FooCommands> fooHandler;
- (void)configureWithPassKey:(FooPassKey)passKey;
@end
```

Good:

```cpp
// Good: Forward-declares pointer/protocol types; imports the type alias header.
// Defines `using FooPassKey = base::PassKey<FooHost>;`.
#import "ios/chrome/browser/foo/model/foo_pass_key.h"

@class FooColorPalette;
@protocol FooCommands;

@interface FooCardView : UIView
@property(nonatomic, strong) FooColorPalette* fooPalette;
@property(nonatomic, weak) id<FooCommands> fooHandler;
- (void)configureWithPassKey:(FooPassKey)passKey;
@end
```
