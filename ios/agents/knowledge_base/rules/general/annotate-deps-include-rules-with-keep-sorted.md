---
name: ios/annotate-deps-include-rules-with-keep-sorted
description: Enclose DEPS include_rules and specific_include_rules lists in keep-sorted blocks, insert unique sorted entries inside, and keep baseline exclusions outside
rubric: readability
severity: should_fix
citations:
  - path: buildtools/checkdeps/README.md
    heading: Directory structure
    quote: The rules are processed in order. This means you can explicitly allow a higher directory and then take away permissions from sub-parts, or the reverse.
---

**Rule.** Enclose `DEPS` `include_rules` and `specific_include_rules` lists with
`# keep-sorted start` and `# keep-sorted end` directives. When editing any
`keep-sorted` block, insert new entries inside the directives in alphabetical
order and remove duplicates. Keep baseline negative rules with dedicated
rationale (such as `"-ios"` or `"-ios/web"`) outside and above the `keep-sorted`
block so sorting preserves rule order.

**Why.** `DEPS` files and configuration lists are not formatted by
`git cl format`. The `keep-sorted` directives define a canonical sorted,
deduplicated region that prevents append-at-end merge conflicts. Keeping
baseline negative rules above the block preserves `checkdeps` precedence order
and rationale.

## Examples

Bad:

```cpp
# Case 1: Entry added outside directives and duplicate entry inside block.
include_rules = [
  "+components/foo",
  # keep-sorted start
  "+ios/chrome/browser/bar/model",
  "+ios/chrome/browser/baz/model",
  "+ios/chrome/browser/baz/model",
  # keep-sorted end
]

# Case 2: Baseline negative rule placed inside the keep-sorted block.
include_rules = [
  # keep-sorted start
  "+ios/web/common",
  "-ios/web",
  # keep-sorted end
]
```

Good:

```cpp
# Case 1: Unique entries inside the keep-sorted block in alphabetical order.
include_rules = [
  # keep-sorted start
  "+components/foo",
  "+ios/chrome/browser/bar/model",
  "+ios/chrome/browser/baz/model",
  # keep-sorted end
]

# Case 2: Baseline negative rule kept above the keep-sorted block.
include_rules = [
  # Common interfaces cannot depend on private web code.
  "-ios/web",

  # keep-sorted start
  "+ios/web/common",
  # keep-sorted end
]
```
