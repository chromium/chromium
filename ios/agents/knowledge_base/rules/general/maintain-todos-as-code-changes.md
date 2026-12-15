---
name: ios/maintain-todos-as-code-changes
description: Delete completed TODO comments and keep incomplete TODOs accurate and linked to open bugs as code changes
rubric: readability
severity: should_fix
citations:
  - path: ios/best_practices.md
    heading: Comments, `TODO`s, and Bug Hygiene
    quote: Any CL that resolves a bug must delete the corresponding `TODO`s. Never close a bug (as Fixed, Obsolete, or Won't Fix) while `TODO`s referencing it remain in the codebase.
---

**Rule.** Delete a `TODO` comment once the work it describes is complete or no
longer needed. During a refactor, move an incomplete `TODO` along with the code
it annotates. Do not drop it or replace it with an untracked comment (such as
`NOTE:`). When a CL completes only part of a `TODO`, update its text to describe
the remaining work. When a CL closes the bug that an incomplete `TODO`
references, point the `TODO` to an open follow-up bug.

**Why.** A `TODO` comment links deferred work in the code to an open bug, so
readers know what remains and where it is tracked. That link holds only while
the text describes the remaining work and the bug is open. See
`ios/best_practices.md#comments-todos-and-bug-hygiene`.

## Examples

Bad:

```cpp
// Variant 1: Leaving a completed TODO behind after implementing the work.
// TODO(crbug.com/123456): Check element visibility before returning.
if (IsElementVisible(element)) {
  return true;
}

// Variant 2: Replacing an incomplete TODO with an untracked comment while
// refactoring the code it annotates.
// NOTE: Temporary workaround until `FooService` supports batch updates.
foo_service_->UpdateItem(item_id);

// Variant 3: Closing crbug.com/123456 while a partially completed TODO keeps
// its original text and still references that bug.
// TODO(crbug.com/123456): Validate `url` and record a metric for invalid URLs.
if (!url.is_valid()) {
  return;
}
```

Good:

```cpp
// Variant 1: Delete the TODO once the work is complete.
if (IsElementVisible(element)) {
  return true;
}

// Variant 2: Move the incomplete TODO along with the refactored code.
// TODO(crbug.com/123456): Remove this workaround once `FooService` supports
// batch updates.
foo_service_->UpdateItem(item_id);

// Variant 3: Describe the remaining work and reference an open follow-up bug.
// TODO(crbug.com/789012): Record a metric when `url` is invalid.
if (!url.is_valid()) {
  return;
}
```
