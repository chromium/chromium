---
name: general/document-gn-declare-args-build-arguments
rubric: readability
severity: should_fix
---

**Rule.** Precede every build argument declared within `declare_args()` blocks
in `.gn` and `.gni` files with a complete-sentence comment explaining what
feature, behavior, or dependency the flag controls. When an argument accepts a
fixed set of string values, list every allowed value, its effect, and the
default, and update the comment when defaults or allowed values change.

**Why.** Variables declared in `declare_args()` blocks define public build
arguments configurable by developers and bots. `gn args --list` extracts the
immediately preceding comment as public documentation; missing or stale value
descriptions lead to misconfigured builds.

## Examples

Bad:

```gn
declare_args() {
  shim_supports_alloc_token = false

  # "no-lint" disables Android lint.
  android_static_analysis = "no-lint"
}
```

Good:

```gn
declare_args() {
  # Whether the allocator shim injects an alloc token parameter to select the
  # PartitionAlloc partition.
  shim_supports_alloc_token = false

  # Controls how Android static analysis (lint, Error Prone) runs:
  # "no-lint" (default): Runs static analysis except Android lint.
  # "on": Runs all static analysis checks as build steps.
  # "off": Disables static analysis.
  android_static_analysis = "no-lint"
}
```
