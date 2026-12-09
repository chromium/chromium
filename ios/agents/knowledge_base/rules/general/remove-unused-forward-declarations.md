---
name: ios/remove-unused-forward-declarations
description: Remove unused forward declarations and forward declarations already satisfied by an import in the same header
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Headers, Imports, and Declaration Order
    quote: In `.h` files, forward-declare classes and protocols (`@class`, `@protocol`, `class`) whenever the full definition is not needed (such as for pointer/`id` parameters, properties, and return types), and `#import` the full headers in the `.mm` file.
  - path: styleguide/c++/c++-dos-and-donts.md
    heading: Minimize Code in Headers
    quote: "Remove #includes you don't use. Unfortunately, Chromium lacks include-what-you-use (\"IWYU\") support, so there's no tooling to do this automatically. Look carefully when refactoring."
  - path: styleguide/c++/c++.md
    heading: 'Forward declarations vs. #includes'
    quote: Unlike the Google style guide, Chromium style prefers forward declarations to `#includes` where possible. This can reduce compile times and result in fewer files needing recompilation when a header changes.
---

**Rule.** Remove forward declarations (`@class`, `@protocol`, `class`, `struct`,
`enum class`) from headers when the file no longer references those types. Also
remove forward declarations for types already `#import`ed or `#include`d in the
same header.

**Why.** Headers should declare only the exact set of types they reference.
Keeping forward declarations minimal makes real file dependencies obvious and
clarifies whether a type has a complete definition from an `#import` or only a
forward declaration. See
`ios/best_practices.md#headers-imports-and-declaration-order`.

## Examples

Bad:

```cpp
// Variant 1: Redundant forward declaration of an already-imported type.
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"

class ProfileIOS;

// Variant 2: Unused forward declarations left behind after refactoring.
@class ObsoleteViewController;
@protocol SnackbarCommands;
class FooService;
enum class ObsoleteMode : int;

class FooSyncHelper {
 public:
  explicit FooSyncHelper(ProfileIOS* profile);
  void ApplyService(FooService* service);
};
```

Good:

```cpp
// Variant 1: Forward-declare ProfileIOS without duplicating an import.
class FooService;
class ProfileIOS;

// Variant 2: Unused declarations removed; FooService retained because
// FooSyncHelper references it.
class FooSyncHelper {
 public:
  explicit FooSyncHelper(ProfileIOS* profile);
  void ApplyService(FooService* service);
};
```
