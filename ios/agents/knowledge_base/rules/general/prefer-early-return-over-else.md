---
name: ios/prefer-early-return-over-else
description: Omit else after return, continue, or break, and return early from a shorter final branch (except if @available or if constexpr); when neither branch exits early, keep if/else for else-if chains, symmetric branches, or trailing code
rubric: readability
severity: nit
citations:
  - path: ios/best_practices.md
    heading: Control Flow and Early Returns
    quote: Keep control flow flat by omitting `else` after `return`, `continue`, or `break`, and returning early from a clearly shorter final branch.
---

**Rule.** Prefer returning early (or `continue` in loops) over wrapping code in
an `else` block. Omit `else` after any branch that already ends in `return`,
`continue`, or `break`. When a final `if`/`else` has one clearly shorter branch,
handle it first with an early `return` so the longer path stays unindented, even
if the condition is negated. Do not apply either rewrite to
`if (@available(...))` or `if constexpr` blocks. When neither branch exits
early, keep `if`/`else` for `else if` chains, short symmetric branches, or when
code runs after the conditional.

**Why.** Early returns keep the main path flat, reduce indentation, and make
simple exit paths easy to spot at a glance. Clang availability checks require a
positive `if (@available(...))` block, and `if constexpr` requires `else` to
discard the untaken branch. See
`ios/best_practices.md#control-flow-and-early-returns`.

## Examples

Bad:

```cpp
// Unnecessary `else` after a return.
if (!item) {
  return;
} else {
  [self updateItem:item];
}

// Indents the longer path instead of returning early on the shorter one.
- (void)updateLayoutExpanded:(BOOL)expanded {
  if (expanded) {
    [self updateHeader];
    [self updateContent];
    [self updateFooter];
    [self.view layoutIfNeeded];
  } else {
    [self resetLayout];
  }
}
```

Good:

```cpp
// Keep the main path unindented after an early return.
if (!item) {
  return;
}
[self updateItem:item];

// Handle the shorter path first and return early.
- (void)updateLayoutExpanded:(BOOL)expanded {
  if (!expanded) {
    [self resetLayout];
    return;
  }
  [self updateHeader];
  [self updateContent];
  [self updateFooter];
  [self.view layoutIfNeeded];
}
```
