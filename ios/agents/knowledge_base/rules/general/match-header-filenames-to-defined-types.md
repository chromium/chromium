---
name: ios/match-header-filenames-to-defined-types
description: Name each source or header file in snake_case to match its primary type, and rename the file when that type is renamed or replaced.
rubric: readability
severity: should_fix
citations:
  - path: styleguide/objective-c/objective-c.md
    heading: File names
    quote: Files should always be named using C++ style (`snake_case.mm`, not `CamelCase.mm`), even if they contain Objective-C++.
  - path: docs/ios/working_with_files.md
    heading: Moving and renaming files.
    quote: If any classes or other symbols need to be renamed (remember that the name of the primary interface in each file must match the file name), make those changes.
---

**Rule.** Name each source or header file in `snake_case` to match its primary
type, with the same words in the same order. Do not name the file after a call
site. When a refactor renames or replaces the primary type, rename the file to
match. Files without a single primary type (such as `*_types.h`,
`*_constants.h`, or utility files) still use `snake_case`. Objective-C category
files use `<class>+<category>` in `snake_case`, though Apple system classes may
keep `CamelCase` (`NSSomeSystemClass+my_category.h`).

**Why.** Matching each filename to its primary type lets engineers locate a
definition directly from a type name. Readers can also tell what a file defines
from its `#include`/`#import` path or `BUILD.gn` entry. See
`styleguide/objective-c/objective-c.md#file-names` and
`docs/ios/working_with_files.md#moving-and-renaming-files`.

## Examples

Bad:

```cpp
// Variant 1 (in example_service.h): Filename omits "profile" from the class
// name.
class ExampleProfileService : public KeyedService {
  // ...
};

// Variant 2 (in FooRowButton.h): Filename uses CamelCase instead of snake_case.
@interface FooRowButton : UIButton
@end

// Variant 3 (in foo_row_trailing_button.h): Primary interface drops "Foo" and
// swaps words relative to the filename.
@interface TrailingRowButton : UIButton
@end

// Variant 4 (in example_transition_entrypoint.h): Filename names a call site
// instead of the enum type.
// Reasons a transition can start.
enum class ExampleTransitionReason { kUserTapped, kBottomReached };

// Variant 5 (in example_task_error.cc): Stale filename kept after replacing
// ExampleTaskError with ExampleTaskResult.
ExampleTaskResult::ExampleTaskResult(int code) : code_(code) {}
```

Good:

```cpp
// Variant 1 (in example_profile_service.h): Filename matches the full class
// name in snake_case.
class ExampleProfileService : public KeyedService {
  // ...
};

// Variant 2 (in foo_row_button.h): Filename uses snake_case to match the
// interface name.
@interface FooRowButton : UIButton
@end

// Variant 3 (in foo_row_trailing_button.h): Primary interface matches the
// filename's words and order.
@interface FooRowTrailingButton : UIButton
@end

// Variant 4 (in example_transition_reason.h): Filename matches the enum type.
// Reasons a transition can start.
enum class ExampleTransitionReason { kUserTapped, kBottomReached };

// Variant 5 (in example_task_result.cc): File renamed to match
// ExampleTaskResult.
ExampleTaskResult::ExampleTaskResult(int code) : code_(code) {}
```
