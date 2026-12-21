---
name: ios/state-mandatory-restrictions-definitively-in-comments
description: State mandatory restrictions definitively in comments ('must not', 'cannot'), drop hedging when behavior always holds, avoid ambiguous 'may not', and avoid false absolute negatives.
rubric: readability
severity: nit
citations:
  - path: docs/documentation_best_practices.md
    heading: Documentation is the story of your code
    quote: This documentation details what arguments the method takes, what it returns, any "gotchas" or restrictions, and what exceptions it can throw or errors it can return.
  - path: docs/documentation_guidelines.md
    heading: Language
    quote: Be concise. Use correct grammar as much as possible. Avoid fancy or confusing language. Don't assume that readers know everything you currently know.
---

**Rule.** State mandatory restrictions definitively in comments (`must not`,
`cannot`) instead of hedging (`is not supposed to`, `should not`). Reserve
`should not` for advisory guidance. Drop vague qualifiers (`typically`,
`usually`) when the stated behavior always holds. Avoid ambiguous `may not`:
write `must not` or `cannot` for prohibitions, and `is not necessarily` or
`does not necessarily` for non-guaranteed behavior. Do not write absolute
negatives (`does not run`, `never calls`) when the action can still happen on
some paths. State the condition or qualify the negative (`does not necessarily`)
instead.

**Why.** Comments define the contract callers rely on. Definitive wording
separates hard preconditions from advice and prohibitions from possibilities.
Accurate negatives keep callers from assuming an action cannot happen when a
path still runs it.

## Examples

Bad:

```cpp
// Variant 1: Hedging mandatory restrictions or invariant behavior.
// Opens `url` using `context` because app extensions are not supposed to
// access `UIApplication.sharedApplication`.
void OpenExtensionURL(NSExtensionContext* context, NSURL* url);

// Refreshes the displayed items. Callers should not call this method after
// `-disconnect`.
- (void)refreshState;

// Retries a failed request. Typically only runs when the session is active.
void MaybeRetrySession() {
  if (!IsSessionActive()) {
    return;
  }
  StartRetry();
}

// Variant 2: Ambiguous `may not` for restrictions and non-guaranteed behavior.
// Updates the item. `title` may be `nil`; `identifier` may not be `nil`.
- (void)updateItemWithTitle:(NSString*)title identifier:(NSString*)identifier;

// Loads `url` in `web_state`. `web_state` may not be the active `WebState`,
// and calling this function does not make it active.
void LoadURLInWebState(const GURL& url, web::WebState* web_state);

// Variant 3: False absolute negative when a path still runs the callback.
// Records `decision` for the pending request. Does not run the response
// callback.
void HandlePolicyDecision(const PolicyDecision& decision) {
  RecordDecision(decision);
  MaybeRunResponseCallback();
}
```

Good:

```cpp
// Variant 1: Definitive wording for restrictions and invariant behavior.
// Opens `url` using `context` because app extensions cannot access
// `UIApplication.sharedApplication`.
void OpenExtensionURL(NSExtensionContext* context, NSURL* url);

// Refreshes the displayed items. Callers must not call this method after
// `-disconnect`.
- (void)refreshState;

// Retries a failed request. Runs only when the session is active.
void MaybeRetrySession() {
  if (!IsSessionActive()) {
    return;
  }
  StartRetry();
}

// Variant 2: Unambiguous wording for restrictions and non-guaranteed behavior.
// Updates the item. `title` may be `nil`; `identifier` must not be `nil`.
- (void)updateItemWithTitle:(NSString*)title identifier:(NSString*)identifier;

// Loads `url` in `web_state`. `web_state` is not necessarily the active
// `WebState`, and calling this function does not make it active.
void LoadURLInWebState(const GURL& url, web::WebState* web_state);

// Variant 3: Qualified negative when a path can still run the callback.
// Records `decision` for the pending request. Does not necessarily run the
// response callback (for example, while other checks are still pending).
void HandlePolicyDecision(const PolicyDecision& decision) {
  RecordDecision(decision);
  MaybeRunResponseCallback();
}
```
