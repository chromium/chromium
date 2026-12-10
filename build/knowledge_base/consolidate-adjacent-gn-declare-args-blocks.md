---
name: build/consolidate-adjacent-gn-declare-args-blocks
rubric: readability
severity: nit
---

**Rule.** Merge adjacent `declare_args()` blocks in a `.gn`/`.gni` file into
one, unless a default in the later block reads an argument declared in the
earlier one. Keep such a dependent block separate, ideally with a comment noting
the dependency.

**Why.** GN errors when a default reads an argument declared in the same
`declare_args()` call, so that is the one reason to split blocks (see
`gn help declare_args`). Back-to-back blocks without that dependency fragment
the file and make readers look for a reason that isn't there.

## Examples

Bad:

```gn
declare_args() {
  enable_java_asserts = true
}

declare_args() {
  enable_proguard_checks = is_official_build
}

declare_args() {
  enable_java_asserts_in_tests = enable_java_asserts
}
```

Good:

```gn
declare_args() {
  enable_java_asserts = true
  enable_proguard_checks = is_official_build
}

declare_args() {
  # Defaults to the (possibly overridden) value of enable_java_asserts.
  enable_java_asserts_in_tests = enable_java_asserts
}
```
