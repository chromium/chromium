---
name: ios/scope-deps-include-rules-to-innermost-directory
description: Place DEPS rules in the innermost directory that needs them, target feature subdirectories in include_rules, and reserve specific_include_rules for exceptional single-file imports
rubric: design
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: '`DEPS` Files'
    quote: Add a directory-level rule in `DEPS` if the entire directory conceptually depends on the target directory.
  - path: docs/dependencies.md
    heading: Understanding In-Tree `DEPS` Files
    quote: It's a list of strings that define which directories are allowed to be included by files within the current directory (and its subdirectories).
  - path: buildtools/checkdeps/README.md
    heading: File format
    quote: If you have certain include rules that should only be applied for some files within this directory and subdirectories, you can write a section named `specific_include_rules` that is a hash map of regular expressions to the list of rules that should apply to files matching them.
---

**Rule.** Place `DEPS` rules in the innermost directory that contains every file
that needs them, such as a feature's `coordinator/`, `ui/`, or `model/`
subdirectory rather than the feature root. Target a specific feature
subdirectory (`model/`, `coordinator/`, `ui/`, `utils/`), not the whole target
feature root. When a directory conceptually depends on that target subdirectory
or imports multiple files from it, allow the subdirectory in `include_rules`
instead of listing individual headers. Allow an individual header only for an
isolated utility or helper. Reserve `specific_include_rules` for narrow,
exceptional single-file imports that the rest of the directory should not depend
on.

**Why.** `checkdeps` applies each `DEPS` file recursively, so scoping both the
`DEPS` location and target to specific subdirectories preserves layering
boundaries. A subdirectory-level `include_rules` entry captures a conceptual
dependency and avoids `DEPS` churn as headers change. Reserving
`specific_include_rules` for exceptional imports contains one-off headers
without cluttering normal dependencies. See `ios/best_practices.md#deps-files`.

## Examples

Bad:

```cpp
# Variant 1: Placed at the feature root and targeting the whole bar/ feature,
# which allows all of bar/ (including bar/model/) from foo/ui/.
# ios/chrome/browser/foo/DEPS
include_rules = [
  "+ios/chrome/browser/bar",
]

# Variant 2: Listing individual headers when coordinator/ conceptually depends
# on baz/model/ and imports multiple files from it.
# ios/chrome/browser/foo/coordinator/DEPS
include_rules = [
  "+ios/chrome/browser/baz/model/baz_service.h",
  "+ios/chrome/browser/baz/model/baz_service_factory.h",
]

# Variant 3: Broad include_rules entry for a header only foo_coordinator.mm
# should import (other files here, such as the mediator, should not depend on
# bar/coordinator/).
# ios/chrome/browser/foo/coordinator/DEPS
include_rules = [
  "+ios/chrome/browser/bar/coordinator",
]
```

Good:

```cpp
# Variant 1: Placed in coordinator/DEPS and targeting bar/model/, so foo/ui/
# cannot import bar/model/.
# ios/chrome/browser/foo/coordinator/DEPS
include_rules = [
  "+ios/chrome/browser/bar/model",
]

# Variant 2: Subdirectory-level include_rules entry for a conceptual dependency.
# ios/chrome/browser/foo/coordinator/DEPS
include_rules = [
  "+ios/chrome/browser/baz/model",
]

# Variant 3: Restrict the exceptional single-file import to foo_coordinator.mm
# in specific_include_rules.
# ios/chrome/browser/foo/coordinator/DEPS
specific_include_rules = {
  "foo_coordinator\\.mm": [
    "+ios/chrome/browser/bar/coordinator/bar_coordinator.h",
  ],
}
```
