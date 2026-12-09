---
name: ios/omit-unused-gn-dependencies
description: In GN build files, omit unreferenced entries from deps, public_deps, frameworks, weak_frameworks, and template dependency lists such as ts_deps
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Modifying Existing and Legacy Code
    quote: When deleting dead code, also delete any newly unreferenced helpers, `#import` directives, and `BUILD.gn` dependencies.
---

**Rule.** In GN build files (`BUILD.gn`, `*.gni`), list only dependencies in
`deps`, `public_deps`, `frameworks`, `weak_frameworks`, and template lists such
as `ts_deps` that the target's sources or public interface actually use. For
example, omit `//testing/gmock` when a target only uses `//testing/gtest`, and
omit unreferenced system frameworks such as `SwiftUI.framework`. When removing
`#import` directives or deleting source files, prune any `BUILD.gn` dependencies
no other source in the target needs.

**Why.** GN dependency and framework lists define the target's build graph and
linker inputs. Tools like `gn check` verify missing dependencies for included
headers but do not detect unused entries. Keeping `deps`, `public_deps`,
`frameworks`, and `ts_deps` minimal prevents redundant recompilation, avoids
unnecessary linker inputs, and keeps target boundaries accurate. See
`ios/best_practices.md#modifying-existing-and-legacy-code`.

## Examples

Bad:

```cpp
# In BUILD.gn:
source_set("feature_ui") {
  sources = [ "feature_view_controller.mm" ]
  deps = [
    ":feature",
    "//ios/chrome/browser/foo/model",  # Unused after removing #import.
    "//testing/gmock",  # Unused: sources only use gtest.
  ]
  frameworks = [ "SwiftUI.framework" ]  # Unused: no SwiftUI APIs referenced.
}
```

Good:

```cpp
# In BUILD.gn:
source_set("feature_ui") {
  sources = [ "feature_view_controller.mm" ]
  deps = [ ":feature" ]
}
```
