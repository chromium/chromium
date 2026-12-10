---
name: build/use-snake-case-for-gn-targets-and-configs
rubric: readability
severity: nit
---

**Rule.** Name GN targets and configs in lowercase with underscores separating
words. Do not use hyphens or CamelCase just to mirror a tool, flag, or upstream
project name; if a template needs a hyphenated string (e.g. a compiler flag
value), pass it as a separate parameter instead of deriving it from
`target_name`.

**Why.** The GN style guide requires lowercase-with-underscores names for
targets and configs "unless there is a strong reason to do otherwise", which
keeps labels predictable to type and search for.

## Examples

Bad:

```gn
template("ubsan_check") {
  config(target_name) {
    cflags = [ "-fsanitize=$target_name" ]
  }
}

ubsan_check("array-bounds") {
}
```

Good:

```gn
template("ubsan_check") {
  config(target_name) {
    cflags = [ "-fsanitize=${invoker.sanitizer}" ]
  }
}

ubsan_check("array_bounds") {
  sanitizer = "array-bounds"
}
```
