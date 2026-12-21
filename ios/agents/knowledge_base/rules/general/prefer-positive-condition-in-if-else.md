---
name: ios/prefer-positive-condition-in-if-else
description: Use a positive condition in two-branch if/else statements and ternaries instead of a negated condition; keep negated conditions for early exits.
rubric: readability
severity: nit
---

**Rule.** Use a positive condition in two-branch `if`/`else` statements and
ternaries instead of `!condition`, `== false`, or `== NO`, and swap the branches
or operands. Keep negated conditions for early exits (`return`, `continue`,
`break`) or a short branch that should return early. Leave `else if` chains,
`std::optional<bool>` comparisons, and compound conditions whose inverse still
contains a negation (such as `!a && b`) unchanged.

**Why.** Positive conditions let readers scan both paths directly without
resolving a double negative in the `else` branch or second operand.

## Examples

Bad:

```cpp
// Variant 1: Two-branch if/else leads with a negated condition.
if (!IsExampleFeatureEnabled()) {
  [self hideBanner];
} else {
  [self showBanner];
}

// Variant 2: Ternary expression leads with a negated condition.
CGFloat bannerAlpha = !enabled ? kDisabledAlpha : kEnabledAlpha;
```

Good:

```cpp
// Variant 1: Two-branch if/else tests the positive condition.
if (IsExampleFeatureEnabled()) {
  [self showBanner];
} else {
  [self hideBanner];
}

// Variant 2: Ternary expression tests the positive condition.
CGFloat bannerAlpha = enabled ? kEnabledAlpha : kDisabledAlpha;
```
