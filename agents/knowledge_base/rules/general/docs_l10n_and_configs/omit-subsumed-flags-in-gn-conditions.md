---
name: general/omit-subsumed-flags-in-gn-conditions
rubric: readability
severity: nit
---

**Rule.** In GN build files (`.gn`, `.gni`), omit redundant operands and nested
guards when one condition implies the other:

- In boolean expressions (`if (variant_flag || base_flag)` where `variant_flag`
  requires `base_flag`), guard shared logic with `base_flag` alone.
- In nested blocks (`if (is_apple)` around `if (is_ios)`), drop the implied
  outer `if` or unreachable inner branch, provided every variable read inside is
  defined unconditionally (arguments declared inside `if (is_android)` in
  `build/config/android/config.gni` are undefined outside it).

**Why.** GN emits no dead-code or tautology warnings. Redundant operands and
outer guards obscure actual flag dependencies and suggest unreachable build
configurations are supported.

## Examples

Bad:

```gn
if (use_asan_backup_ref_ptr_v2 || use_asan_backup_ref_ptr) {
  sources += [ "memory/raw_ptr_asan_allocator.cc" ]
}

if (is_apple) {
  if (is_ios) {
    deps += [ "//ios/third_party/earl_grey2" ]
  }
}
```

Good:

```gn
if (use_asan_backup_ref_ptr) {
  sources += [ "memory/raw_ptr_asan_allocator.cc" ]
}

if (is_ios) {
  deps += [ "//ios/third_party/earl_grey2" ]
}
```
