---
name: build/comment-non-obvious-build-inputs
rubric: readability
severity: nit
---

**Rule.** When an action's `inputs` (or a target's `data`/`data_deps`), or a
Siso `indirect_inputs` glob, lists an entry that the step never references
directly (e.g. the target of a symlinked tool, a file loaded implicitly by
another tool, or host shared libraries such as Rust proc-macros needed while
compiling), add a comment explaining why it is needed.

**Why.** Such entries look unused and are likely to be deleted in a cleanup,
breaking remote execution or isolated test runs in ways that are hard to trace.

## Examples

Bad:

```gn
inputs = [
  "${clang_base_path}/bin/llvm-strip",
  "${clang_base_path}/bin/llvm-objcopy",
]
```

Good:

```gn
inputs = [
  "${clang_base_path}/bin/llvm-strip",

  # llvm-strip is a symlink to llvm-objcopy.
  "${clang_base_path}/bin/llvm-objcopy",
]
```
