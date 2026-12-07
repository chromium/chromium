---
name: ios/prefer-inline-constexpr-for-header-constants
description: Use inline constexpr for compile-time C++ constants in headers instead of extern const or bare constexpr, and optionally suggest migrating sibling C++ extern const declarations in the same or a follow-up CL
rubric: readability
severity: nit
citations:
  - path: ios/best_practices.md
    heading: Headers, Imports, and Declaration Order
    quote: Declare compile-time C++ constants in headers as `inline constexpr` rather than `extern const`
  - path: ios/best_practices.md
    heading: Modifying Existing and Legacy Code
    quote: New code added to a legacy file must follow current rules
  - path: styleguide/c++/defining_compile_time_const.md
    heading: Guidelines
    quote: Use `inline constexpr` for file-scope constants in `.h` files.
---

**Rule.** In `//ios` headers, define compile-time C++ constants as
`inline constexpr` rather than declaring them `extern const` with a paired
`.mm`/`.cc` definition or using bare file-scope `constexpr` without `inline`. Do
not flag Objective-C constants such as `extern NSString* const` or
`extern const NSErrorDomain`, or non-compile-time objects such as
`base::FeatureParam`. When a CL adds `inline constexpr` constants to a legacy
header with sibling compile-time C++ `extern const` declarations, inspect the
full header and optionally suggest migrating them in the same CL if small, or in
a follow-up CL, so the header does not stay mixed; keep migration suggestions
optional and non-blocking.

**Why.** `inline constexpr` avoids ODR violations from bare `constexpr`, lets
the compiler fold constant values across translation units, and eliminates
paired `.mm`/`.cc` boilerplate. Optionally migrating sibling compile-time C++
`extern const` declarations keeps headers internally consistent without
extending a legacy pattern. See
`ios/best_practices.md#headers-imports-and-declaration-order`,
`ios/best_practices.md#modifying-existing-and-legacy-code`, and
`styleguide/c++/defining_compile_time_const.md`.

## Examples

Bad:

```cpp
// ios/chrome/browser/foo/ui/foo_constants.h
#import <CoreGraphics/CoreGraphics.h>

extern const CGFloat kFooCornerRadius;
constexpr CGFloat kFooShadowRadius = 8.0;

// ios/chrome/browser/foo/ui/foo_constants.mm
#import "ios/chrome/browser/foo/ui/foo_constants.h"

const CGFloat kFooCornerRadius = 12.0;
```

Good:

```cpp
// ios/chrome/browser/foo/ui/foo_constants.h
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>

inline constexpr CGFloat kFooCornerRadius = 12.0;
inline constexpr CGFloat kFooShadowRadius = 8.0;

// Objective-C string constants cannot be constexpr and remain extern.
extern NSString* const kFooAccessibilityIdentifier;

// ios/chrome/browser/foo/ui/foo_constants.mm
#import "ios/chrome/browser/foo/ui/foo_constants.h"

NSString* const kFooAccessibilityIdentifier = @"FooAccessibilityIdentifier";
```
