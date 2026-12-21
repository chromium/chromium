---
name: extensions/disqualify-condition-on-exclusion-in-disjunctive-matching
description: "When evaluating a list of disjunctive (OR) rule conditions\u2014such as Declarative Net Request header conditions where matching any entry is sufficient\u2014an exclusion match on one condition must only."
rubric: correctness
severity: should_fix
---

**Rule.** When evaluating a list of disjunctive (OR) rule conditions—such as
Declarative Net Request header conditions where matching any entry is
sufficient—an exclusion match on one condition must only disqualify that
individual condition (`continue`), not reject the entire rule. Do not return
`false` early upon matching an excluded value in one condition; allow the loop
to proceed and evaluate the remaining candidate conditions.

**Why.** Disjunctive conditions evaluate with 'match if any condition succeeds'
semantics. Returning `false` immediately when an excluded value matches within a
single condition prematurely aborts the matching loop and prevents subsequent
valid conditions from matching, incorrectly treating condition-level exclusions
as global rule rejections.

## Examples

Bad:

```cpp
// Bad: Returning false on an excluded value match aborts the entire disjunctive loop.
for (const flat::HeaderCondition* header_condition : header_conditions) {
  if (header_condition->excluded_values() &&
      std::ranges::any_of(*header_condition->excluded_values(),
                          has_header_value)) {
    return false;
  }
  if (!header_condition->values() ||
      std::ranges::any_of(*header_condition->values(), has_header_value)) {
    return true;
  }
}
return false;
```

Good:

```cpp
// Good: Disqualify only this condition (continue) so other disjunctive conditions can match.
for (const flat::HeaderCondition* header_condition : header_conditions) {
  if (header_condition->excluded_values() &&
      std::ranges::any_of(*header_condition->excluded_values(),
                          has_header_value)) {
    continue;
  }
  if (!header_condition->values() ||
      std::ranges::any_of(*header_condition->values(), has_header_value)) {
    return true;
  }
}
return false;
```
