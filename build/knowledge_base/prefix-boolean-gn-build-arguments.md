---
name: build/prefix-boolean-gn-build-arguments
rubric: readability
severity: nit
---

**Rule.** When a CL adds a boolean argument to a `declare_args()` block, give it
one of the GN style guide's prefixes: `use_foo` for dependencies or major
codepaths, `enable_foo` for features and tools, and `is_foo` only for global
state descriptors. Arguments that affect only one component should also carry a
scope prefix (e.g. `v8_use_foo`). Flag bare names such as `layering_check`.
Don't ask for existing arguments to be renamed.

**Why.** The prefix tells readers of `gn args --list` and of `args.gn` files
what kind of switch an argument is, and a component prefix shows which part of
the build it affects without having to find its declaration.

## Examples

Bad:

```gn
declare_args() {
  # Enables clang's layering check for C++ modules.
  layering_check = false
}
```

Good:

```gn
declare_args() {
  # Enables clang's layering check for C++ modules.
  enable_layering_check = false
}
```
