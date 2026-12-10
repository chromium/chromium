---
name: build/document-gn-template-parameters
rubric: readability
severity: nit
---

**Rule.** A new or substantially changed GN `template()` should have a header
comment that says what it produces and lists the `invoker` variables it accepts,
marking each as required or optional and giving its type and default. Use GN
terminology in the descriptions: a "scope" or "list of scopes", not a
"dictionary" or "map". If a parameter is a temporary escape hatch, add a
`TODO(crbug.com/...)` saying when it can be removed.

**Why.** The template body is the only place that shows which variables a
template reads, and it is often long and spread across nested targets. The
header comment is what callers actually read (for example, `android_library` in
`rules.gni`), so a missing or vague parameter list leads to misuse.

## Examples

Bad:

```gn
# Arguments:
#   modules: Array of dictionaries with name and sources.
template("swift_cxx_import") {
  forward_variables_from(invoker, [ "modules", "allow_circular_includes" ])
  ...
}
```

Good:

```gn
# Generates a Swift module that imports the given C++ headers.
#
# Variables:
#   modules: (required) List of scopes, each with:
#     name: (required) String, the name of the module.
#     sources: (required) List of C++ headers to import.
#   allow_circular_includes: (optional) Boolean, default false.
#     TODO(crbug.com/123456): Remove once circular imports are fixed.
template("swift_cxx_import") {
  forward_variables_from(invoker, [ "modules", "allow_circular_includes" ])
  ...
}
```
