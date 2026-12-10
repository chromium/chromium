---
name: build/prefer-gn-string-interpolation-over-concatenation
rubric: readability
severity: nit
---

**Rule.** In GN, build strings with interpolation (`"$var"` or `"${invoker.x}"`)
rather than `+` concatenation of literals and variables. Never concatenate two
string literals on one line. Concatenation is still needed for function results
(e.g. `rebase_path(...)`), which GN cannot interpolate, and is acceptable for
splitting a very long string across lines.

**Why.** Interpolation yields a single literal that reads like the final
command-line argument, without extra quotes and operators.

## Examples

Bad:

```gn
args = [
  "--assets=@FileArg(" + "$_rebased_build_config:assets)",
  "--output=" + _output_path,
]
environment = "environment." + toolchain_arch
```

Good:

```gn
args = [
  "--assets=@FileArg($_rebased_build_config:assets)",
  "--output=$_output_path",
]
environment = "environment.$toolchain_arch"
```
