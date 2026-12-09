---
name: ios/sort-forward-declarations-alphabetically
description: Place imports before forward declarations, declare each forward-declared type on its own line in one contiguous block, and sort declarations and namespaces alphabetically
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Headers, Imports, and Declaration Order
    quote: In `.h` files, forward-declare classes and protocols (`@class`, `@protocol`, `class`) whenever the full definition is not needed (such as for pointer/`id` parameters, properties, and return types), and `#import` the full headers in the `.mm` file.
  - path: styleguide/c++/c++.md
    heading: 'Forward declarations vs. #includes'
    quote: Unlike the Google style guide, Chromium style prefers forward declarations to `#includes` where possible. This can reduce compile times and result in fewer files needing recompilation when a header changes.
---

**Rule.** Place all `#import` and `#include` directives at the top of a file,
followed by one blank line and one contiguous block of top-level forward
declarations (`@class`, `@protocol`, `class`, `struct`, `enum class`). Keep
`@class` and `@protocol` together in that single block—never split them into
separate blocks or interleave imports below declarations. Declare each
Objective-C class or protocol on its own line rather than in a comma-separated
list, and sort the block alphabetically by symbol name. Place namespaced
forward-declaration blocks after top-level declarations, sorted alphabetically
by namespace and by symbol within each namespace.

**Why.** `clang-format` does not sort forward declarations, split
comma-separated `@class`/`@protocol` lists, or order namespace blocks. A single
alphabetical block below imports creates a predictable layout, prevents
duplicate declarations, keeps diffs minimal, and makes symbols easy to locate
during review. See
`ios/best_practices.md#headers-imports-and-declaration-order`.

## Examples

Bad:

```cpp
// Bad: Interleaved imports, comma-separated lists, and unsorted declarations
// and namespaces.
#import "components/foo/core/foo_data.h"

@protocol GammaConsumer, BetaDelegate;
@class ZetaViewController, AlphaCoordinator;

#import "ios/chrome/browser/foo/model/foo_util.h"

namespace beta {
class FooSession;
}  // namespace beta
namespace alpha {
class FooStore;
class FooModel;
}  // namespace alpha
```

Good:

```cpp
// Good: Imports at top, single-line declarations sorted in one block, and
// sorted namespaces.
#import "components/foo/core/foo_data.h"
#import "ios/chrome/browser/foo/model/foo_util.h"

@class AlphaCoordinator;
@protocol BetaDelegate;
@protocol GammaConsumer;
@class ZetaViewController;

namespace alpha {
class FooModel;
class FooStore;
}  // namespace alpha
namespace beta {
class FooSession;
}  // namespace beta
```
