---
name: build/avoid-boolean-if-else-in-gn-args-and-buildflags
rubric: readability
severity: nit
---

**Rule.** Do not wrap boolean assignments in `if`/`else` blocks that set
`true`/`false`:

- In `declare_args()`, assign the boolean expression directly and keep its `#`
  doc comment immediately above the assignment.
- In `buildflag_header()`, interpolate boolean variables directly
  (`flags = [ "USE_FOO=$use_foo" ]`). Compute compound expressions into a local
  variable first (`_val = a && !b`), since GN cannot interpolate expressions.

**Why.** `gn args --list` only attaches a doc comment that directly precedes an
assignment, silently dropping comments placed above an `if`.
`buildflag_header()` already converts GN `true`/`false` into `1`/`0`.

## Examples

Bad:

```gn
declare_args() {
  # Enables Java location rewrite for tracing.
  if (android_channel == "default" || android_channel == "canary") {
    enable_java_location_rewrite = true
  } else {
    enable_java_location_rewrite = false
  }
}

buildflag_header("blink_buildflags") {
  header = "blink_buildflags.h"
  if (use_blink) {
    flags = [ "USE_BLINK=true" ]
  } else {
    flags = [ "USE_BLINK=false" ]
  }
}
```

Good:

```gn
declare_args() {
  # Enables Java location rewrite for tracing.
  enable_java_location_rewrite =
      android_channel == "default" || android_channel == "canary"
}

buildflag_header("blink_buildflags") {
  header = "blink_buildflags.h"
  flags = [ "USE_BLINK=$use_blink" ]
}
```
