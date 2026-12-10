---
name: build/use-double-underscore-for-gn-intermediate-targets
rubric: readability
severity: nit
---

**Rule.** In GN templates, name internal helper targets and configs that callers
should not depend on `${target_name}__<suffix>` (double underscore), and forward
`visibility` only to the final `target_name` target rather than intermediate
`${target_name}__*` subtargets. Reserve single-underscore suffixes
(`${target_name}_<suffix>`) for subtargets meant to be depended on by callers.

**Why.** `build/docs/writing_gn_templates.md` prescribes the double-underscore
scheme so internal subtargets do not collide with top-level targets and so
caller `visibility` restrictions do not block intermediate subtargets from
depending on each other.

## Examples

Bad:

```gn
template("my_template") {
  action("${target_name}_helper") {
    ...
  }
  action(target_name) {
    deps = [ ":${target_name}_helper" ]
  }
}
```

Good:

```gn
template("my_template") {
  action("${target_name}__helper") {
    ...
  }
  action(target_name) {
    forward_variables_from(invoker, [ "visibility" ])
    deps = [ ":${target_name}__helper" ]
  }
}
```
