---
name: ios/document-file-scope-helpers-returning-abstract-types
description: Document anonymous-namespace helpers and test fixture utilities in .cc and .mm files with their concrete return type, forwarded defaults, and fallback values
rubric: readability
severity: nit
citations:
  - path: docs/documentation_guidelines.md
    heading: Implementation documentation
    quote: Code should be as self documenting as possible, but sometimes that isn't enough. Maybe there's a tricky bit of implementation that isn't obvious. Maybe there's a clever algorithm that has a good reason it needs to be clever. A good rule of thumb is that if a code reviewer had a clarifying question about something during review and the code couldn't be simplified to answer the question then a comment is probably appropriate.
  - path: styleguide/objective-c/objective-c.md
    heading: Delineate interface implementations with `#pragma mark -`
    quote: Remember that any method which isn't declared in an interface needs a full method comment.
---

**Rule.** Precede non-trivial anonymous-namespace helpers and test fixture
utilities (such as `Create*()`, `Build*()`, or `SetUp*()`) in `.cc` and `.mm`
files with doc comments stating their purpose and return contract. When a helper
returns an abstract base type (such as `std::unique_ptr<KeyedService>` or
`scoped_refptr<RefcountedKeyedService>`), name the concrete constructed class.
For nullable inputs or fallback branches, state the sentinel return value
(`false`, `0`, `nullptr`, `nil`, or `std::nullopt`). For convenience overloads
or fixture helpers that forward defaults or constants, document the supplied
values.

**Why.** File-scope helpers and fixture utilities have no header declaration to
carry their contract. An inline doc comment naming the concrete constructed
type, sentinel fallback value, and forwarded defaults lets readers verify call
sites and test assumptions without tracing the function body.

## Examples

Bad:

```cpp
namespace {
// Bad: Missing doc comment naming the concrete class and explaining the
// return/null contract.
scoped_refptr<RefcountedKeyedService> BuildRefcountedService(
    ProfileIOS* profile) {
  return base::MakeRefCounted<FooCheckService>(profile->GetPrefs());
}
int64_t GetNavigationId(web::NavigationContext* context) {
  return context ? context->GetNavigationId() : 0;
}
}  // namespace

// Bad: Fixture overload silently forwards a default.
std::unique_ptr<FooService> FooServiceTest::CreateFooService() {
  return CreateFooService(/*is_incognito=*/false);
}
```

Good:

```cpp
namespace {
// Factory returning a `FooCheckService` instance for `profile`.
scoped_refptr<RefcountedKeyedService> BuildRefcountedService(
    ProfileIOS* profile) {
  return base::MakeRefCounted<FooCheckService>(profile->GetPrefs());
}
// Returns the navigation ID for `context`, or 0 if `context` is null.
int64_t GetNavigationId(web::NavigationContext* context) {
  return context ? context->GetNavigationId() : 0;
}
}  // namespace

// Creates a service for a regular (non-incognito) profile.
std::unique_ptr<FooService> FooServiceTest::CreateFooService() {
  return CreateFooService(/*is_incognito=*/false);
}
```
