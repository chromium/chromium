---
name: ios/document-non-obvious-conditions-and-state-transitions
description: Document non-obvious branch conditions, early-return bypasses, skipping loops, and CHECK restrictions with their underlying invariant or rationale
rubric: readability
severity: nit
citations:
  - path: docs/documentation_best_practices.md
    heading: Documentation is the story of your code
    quote: The primary purpose of inline comments is to provide information that the code itself cannot contain, such as why the code is there.
  - path: docs/documentation_guidelines.md
    heading: Implementation documentation
    quote: A good rule of thumb is that if a code reviewer had a clarifying question about something during review and the code couldn't be simplified to answer the question then a comment is probably appropriate.
  - path: styleguide/c++/checks.md
    heading: CHECK(), DCHECK() and NOTREACHED()
    quote: '`CHECK()`, `DCHECK()` and `NOTREACHED()` are all used to ensure that invariants hold. They document (and verify) programmer expectations that either some statement *always* holds true at the point of `(D)CHECK`ing or that a piece of code is unreachable (for `NOTREACHED`).'
---

**Rule.** Add an inline comment directly above non-obvious control flow,
assertions, or hardcoded arguments whose invariant or rationale is not evident
from syntax alone. Explain what a sentinel or null-service branch means in the
domain, and document why an early return yields to an upstream handler or defers
to a downstream delegate. State why a `CHECK` restriction, unconditional UI
action, or platform divergence is required rather than paraphrasing the
condition. For skipping loops or multi-branch traversals, include a short
walkthrough scenario showing the state transition.

**Why.** Inline comments record the domain state, lifecycle invariants, and
platform constraints that C++ and Objective-C syntax cannot express. Brief
rationale notes on early returns, skipping loops, `CHECK` restrictions, and
fixed arguments let reviewers and maintainers distinguish intentional safeguards
from dead code and preserve those invariants during refactoring.

## Examples

Bad:

```cpp
// 1. Unexplained skipping traversal heuristic:
while (item && item->WasCreatedSynthetically()) {
  index += delta;
  item = GetFooHistoryItemAtIndex(index);
}

// 2. Unexplained early return when upstream handler already consumed event:
if (foo_url_handler->HandleOpenURLContexts(contexts)) {
  return;
}

// 3. Unexplained domain state fallback or guarded action:
if (!_fooService || !_fooService->HasActiveProvider()) {
  return YES;
}
if (self.promptDelegate->Accept()) {
  [self dismissPromptModal];
}

// 4. Asserted restriction, unconditional UI action, and global query without
// rationale:
CHECK(!profile->IsOffTheRecord());
[_collectionView selectItemAtIndexPath:defaultIndexPath
                              animated:NO
                        scrollPosition:UICollectionViewScrollPositionNone];
conditions = service->GetConditions({.allow_unknown_location = false});
RecordFooTrigger(cond, /*is_initial_session=*/IsFooInitialSession());
```

Good:

```cpp
// 1. Walkthrough scenario explaining skipping traversal logic:
// Say we have: a.com -> b.com (synthetic) -> c.com. Backward navigation skips
// synthetic items to reach the preceding user-initiated navigation.
while (item && item->WasCreatedSynthetically()) {
  index += delta;
  item = GetFooHistoryItemAtIndex(index);
}

// 2. Document upstream handling to explain early return:
// If the upstream URL handler consumed the context, return early to avoid
// opening the URL twice.
if (foo_url_handler->HandleOpenURLContexts(contexts)) {
  return;
}

// 3. Clarify domain state fallback and guarded UI dismissal:
// Signed-out and managed profiles have no active provider; treat setup as
// already satisfied to skip onboarding prompts.
if (!_fooService || !_fooService->HasActiveProvider()) {
  return YES;
}
// Dismiss the modal only when no follow-up error recovery flow was started.
if (self.promptDelegate->Accept()) {
  [self dismissPromptModal];
}

// 4. Document the restriction, the invariant behind the unconditional action,
// and the platform divergence / session-state query:
// Account-scoped details are only available in regular browsing mode.
CHECK(!profile->IsOffTheRecord());
// Since a custom color is applied, the custom cell must be initially selected.
[_collectionView selectItemAtIndexPath:defaultIndexPath
                              animated:NO
                        scrollPosition:UICollectionViewScrollPositionNone];
// Unlike Desktop, on iOS location must be known regardless of onboarding.
conditions = service->GetConditions({.allow_unknown_location = false});
// Query session state directly because eligibility depends on the session
// lifecycle.
RecordFooTrigger(cond, /*is_initial_session=*/IsFooInitialSession());
```
