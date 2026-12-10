---
name: build/use-not-needed-to-mark-unused-gn-variables
rubric: readability
severity: nit
---

**Rule.** When a GN variable or `invoker` parameter is consumed only in some
branches, call `not_needed()` in the branch that skips it (typically the
`else`), not unconditionally before or after the `if`. Do not make callers pass
placeholder values or add no-op assignments just to silence GN's unused-variable
error.

**Why.** Scoping `not_needed()` to the branch that ignores the value documents
when it is unused and keeps GN's unused-variable check active in the branches
that should consume it.

## Examples

Bad:

```gn
not_needed(invoker, [ "extra_flags" ])
if (is_android) {
  flags = invoker.extra_flags
}
```

Good:

```gn
if (is_android) {
  flags = invoker.extra_flags
} else {
  not_needed(invoker, [ "extra_flags" ])
}
```
