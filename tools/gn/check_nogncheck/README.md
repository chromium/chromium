# `check_nogncheck` — Auditing and Fixing `// nogncheck` Annotations

`//tools/gn/check_nogncheck` hosts a static analysis and `BUILD.gn` diagnostic
tool for auditing and fixing `#include` / `#import` lines annotated with
`// nogncheck` across Chromium.

## Background: How `gn check` Works (and Why `// nogncheck` Rots)

When `gn gen --check` (or `gn check <out_dir>`) runs, GN parses `#include`
directives in C/C++/Objective-C files and checks that the target compiling the
file has a valid dependency path (`deps` or `public_deps`) to the target owning
the included header.

Because `gn check` does **not** run a C preprocessor, it checks `#include` lines
even inside inactive `#if` blocks. Developers work around this by adding
`// nogncheck`:

```cpp
#if BUILDFLAG(ENABLE_FOO)
#include "components/foo/foo.h"  // nogncheck
#endif
```

However, two important properties of `gn check` are frequently overlooked:

1. **`// nogncheck` disables `gn check` unconditionally**: Even on builds where
   `BUILDFLAG(ENABLE_FOO)` is **true**, `gn check` completely ignores that
   `#include` line, masking missing `deps` or `public_deps` and risking flaky
   build races on generated headers.
2. **`gn check` already ignores headers that are not in the active GN build
   graph**: If `"components/foo/foo.h"` is only added to `sources` inside
   `if (enable_foo)` in `//components/foo/BUILD.gn`, then when
   `enable_foo = false`, `foo.h` is not claimed by any GN target in the build
   graph and `gn check` **silently ignores** `#include "components/foo/foo.h"`
   *without* needing `// nogncheck`!

As a result, many `// nogncheck` comments in the codebase are either
completely redundant or symptoms ("code smell") of `BUILD.gn` targets that
were defined unconditionally instead of being guarded by their feature or
platform flag.

## Status

Implementation modules, unit tests, and full CLI documentation are being landed
incrementally under https://crbug.com/590508781.
