---
name: pdf/assert-page-index-in-bounds-in-pdfium-engine
description: >-
  In PDFiumEngine, validate or assert that a page index is within bounds using
  PageIndexInBounds(page_index) before indexing pages_[page_index].
rubric: safety
severity: should_fix
---

**Rule.** In `PDFiumEngine`, validate or assert that a page index is within
bounds using `PageIndexInBounds(page_index)` before accessing
`pages_[page_index]`. For public or untrusted entry points, return early or
handle out-of-bounds gracefully (e.g., `if (!PageIndexInBounds(page_index))
return ...;`); for internal methods or private helpers where the caller
invariant guarantees in-bounds access, enforce bounds with
`CHECK(PageIndexInBounds(page_index));`.

Not a violation: Loop-bounded accesses such as `i < pages_.size()`,
`index < pages_.size()`, or `visible_pages_` iterations where the loop
condition already establishes the bound.

**Why.** Directly indexing into `pages_` via `operator[]` without bounds
verification risks out-of-bounds memory access if an invalid page index is
supplied or calculated. Asserting `CHECK(PageIndexInBounds(page_index))` in
private helpers provides defense-in-depth and fails fast if caller invariants
break, while runtime checks at external boundaries prevent crashes on malformed
input.

## Examples

Bad:

```cpp
int PDFiumEngine::GetCharCount(int page_index) {
  // Anti-pattern: indexing pages_ without verifying bounds.
  return pages_[page_index]->GetCharCount();
}
```

Good:

```cpp
int PDFiumEngine::GetCharCount(int page_index) {
  CHECK(PageIndexInBounds(page_index));
  return pages_[page_index]->GetCharCount();
}
```
