---
name: ios/clean-up-obsolete-deps-include-rules
description: In DEPS files, remove + rules that no #import or #include uses and omit + rules already covered by a broader + rule
rubric: design
severity: should_fix
citations:
  - path: docs/dependencies.md
    heading: Understanding In-Tree `DEPS` Files
    quote: It's a list of strings that define which directories are allowed to be included by files within the current directory (and its subdirectories).
  - path: buildtools/checkdeps/README.md
    heading: DEPS Files
    quote: DEPS files specify which files the sources in a directory tree may include.
  - path: ios/best_practices.md
    heading: '`DEPS` Files'
    quote: '`DEPS` files enforce layering and cross-feature dependency boundaries. If an `#import` causes a `DEPS` violation, verify first that the dependency does not violate architectural layering (for example, `ui/` importing from `model/`) and that both files live in the right directory.'
---

**Rule.** In `DEPS` files, remove `+` rules that no `#import` or `#include` uses
from `include_rules` (directory-wide) and `specific_include_rules`
(pattern-scoped). Omit `+` rules already covered by a broader `+` rule in the
same or a parent `DEPS` file, unless they re-allow a path after a `-` rule. In
particular, omit redundant `DEPS` entries for unit tests under
`//ios/chrome/browser/`. `ios/chrome/browser/DEPS` already allows
`+ios/chrome/browser` for `.*test\.mm` files, and parent `DEPS` files cover
common test support. Add explicit test rules only for uncovered paths (such as
`.cc` tests or non-allowlisted `//components/` headers) or after a `-` rule.

**Why.** `DEPS` files define the layering and cross-feature boundaries that
`checkdeps` enforces. An unused `+` rule lets a new `#import` or `#include`
cross that boundary without a `DEPS` change to review. A redundant `+` rule
keeps a dependency allowed after the broader rule is removed. See
`ios/best_practices.md#deps-files` and `buildtools/checkdeps/README.md`.

## Examples

Bad:

```cpp
# Variant 1: Redundant subpath and unused rule in include_rules.
# In ios/chrome/browser/foo/ui/DEPS:
include_rules = [
  "+ios/chrome/browser/bar/ui",
  "+ios/chrome/browser/bar/ui/cells",  # Already covered by bar/ui.
  "+ios/chrome/browser/baz/public",  # Unused; nothing in foo/ui/ imports it.
]

# Variant 2: Unused rule left in specific_include_rules after a refactor.
# In ios/chrome/browser/foo/coordinator/DEPS:
specific_include_rules = {
  "foo_coordinator\\.mm": [
    "+ios/chrome/browser/baz/model/baz_browser_agent.h",
    "+ios/chrome/browser/baz/model/old_service.h",  # No longer imported.
  ],
}

# Variant 3: Redundant //ios/chrome/browser entry for an Objective-C++ test.
# In ios/chrome/browser/foo/coordinator/DEPS:
specific_include_rules = {
  "foo_mediator_unittest\\.mm": [
    "+components/bar/public",
    "+ios/chrome/browser/bar/model/bar_service.h",  # Covered by browser/DEPS.
  ],
}
```

Good:

```cpp
# Variant 1: Keep only used rules; bar/ui already covers subdirectories.
# In ios/chrome/browser/foo/ui/DEPS:
include_rules = [
  "+ios/chrome/browser/bar/ui",
]

# Variant 2: Keep only headers still imported by foo_coordinator.mm.
# In ios/chrome/browser/foo/coordinator/DEPS:
specific_include_rules = {
  "foo_coordinator\\.mm": [
    "+ios/chrome/browser/baz/model/baz_browser_agent.h",
  ],
}

# Variant 3: Keep only paths not already covered by parent DEPS files.
# In ios/chrome/browser/foo/coordinator/DEPS:
specific_include_rules = {
  "foo_mediator_unittest\\.mm": [
    "+components/bar/public",
  ],
}
```
