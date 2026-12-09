---
name: ios/omit-redundant-target-label-in-gn-deps
description: In GN build files, omit directory-matching target labels and depend on canonical public targets instead of internal *_grit or *_headers subtargets
rubric: design
severity: should_fix
citations:
  - path: build/docs/writing_gn_templates.md
    heading: Style Guide
    quote: Chromium GN files follow GN's Style Guide with a few additions.
  - path: docs/imported/gn/style_guide.md
    heading: Deps
    quote: Prefer to omit the colon and name when possible. See the GN implicit names.
---

**Rule.** In GN build files (`BUILD.gn`, `*.gni`), omit the colon and target
name when a dependency's target matches its directory (write `"//base"` instead
of `"//base:base"`, and `"//ui/base/mojom"` instead of
`"//ui/base/mojom:mojom"`). Keep explicit `:target` names only when they differ
from the directory or refer to intra-directory targets (`":target"`). Depend on
a directory's canonical public target rather than internal `:*_grit` generation
subtargets (use `"//ios/chrome/app/strings"`) or `:*_headers` subtargets, unless
`:*_headers` breaks an actual circular dependency.

**Why.** GN resolves a directory-only label to the target sharing that
directory's name, so short labels follow the GN Style Guide and keep build files
concise. Canonical public targets like `//ios/chrome/app/strings` encapsulate
and re-export their generated resources and headers as one stable build
interface. Depending on the public target keeps build graph edges consistent
across branded and unbranded builds. See `docs/imported/gn/style_guide.md`.

## Examples

Bad:

```cpp
deps = [
  "//base:base",
  "//components/prefs:prefs",
  "//ios/chrome/app/strings:ios_branded_strings_grit",
  "//ios/chrome/app/strings:ios_strings_grit",
  "//ios/chrome/browser/foo/public:foo_headers",
  "//ui/base/mojom:mojom",
]
```

Good:

```cpp
deps = [
  "//base",
  "//components/prefs",
  "//ios/chrome/app/strings",
  "//ios/chrome/browser/foo/public",
  "//ui/base/mojom",
]
```
