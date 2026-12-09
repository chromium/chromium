---
name: ios/document-non-obvious-function-parameters
description: Document non-obvious function, method, and protocol parameters in headers with their expected values, mode semantics, units, bounds, and serialized formats
rubric: readability
severity: should_fix
citations:
  - path: docs/documentation_best_practices.md
    heading: Documentation is the story of your code
    quote: This documentation is **the contract of how your code must behave**. The intended audience is future programmers who will use and modify your code. It is often reasonable to say that any behavior documented here should have a test verifying it. This documentation details what arguments the method takes, what it returns, any "gotchas" or restrictions, and what exceptions it can throw or errors it can return.
  - path: docs/documentation_guidelines.md
    heading: Interface / class documentation
    quote: Non-trivial classes or sets of function declarations in header files should include comments with a brief description of the purpose of the class or set of functions as well as examples of expected usage.
  - path: styleguide/objective-c/objective-c.md
    heading: Disambiguating Symbols
    quote: Where needed to avoid ambiguity, use backticks to quote variable names and symbols in comments in preference to using quotation marks or naming the symbols inline.
---

**Rule.** In header declarations for functions, constructors, methods, and
protocols, document any parameter whose role, expected values, units, bounds, or
format is not evident from its type and name. Clarify scope and valid inputs for
broad types (`GURL`, `std::string`, `std::string_view`, `base::FilePath`, or
generic tags) and branching semantics for mode, enum, or boolean flags. Specify
units, coordinate systems, or count meanings for numeric parameters, and
delimiter or encoding rules for serialized strings. Place explanations in the
preceding doc comment (using `` // - `param`: description `` bullets for
multi-argument Objective-C declarations).

**Why.** Header declarations define the calling contract for broad types, raw
numbers, flags, and structured strings whose types alone cannot encode valid
domains. Explicit notes on expected values, mode semantics, units, and
delimiters let callers supply the right resource or format without reading the
implementation.

## Examples

Bad:

```cpp
// Variant 1: Ambiguous parameter semantic role and expected values
explicit FooRequestInfo(const GURL& url, FooRequestOptions options);
std::unique_ptr<FooKeyStore> CreateFooKeyStore(std::string_view scope_tag);

// Variant 2: Undocumented count meanings and structured fragment format
void TapFooSummaryButton(int succeeded, int failed);
virtual void SetFooHighlightFragment(
    const std::optional<std::string>& fragment) = 0;

// Variant 3: Unexplained protocol parameters and entry points
- (void)startFooFlowWithConfig:(FooFlowConfig*)config
                    entryPoint:(FooEntryPoint)entryPoint
                    completion:(FooFlowCompletion)completion;
```

Good:

```cpp
// Variant 1: Documented parameter roles and expected calling values
// `url` is the resource payload URL to inspect, not the top-level page URL.
explicit FooRequestInfo(const GURL& url, FooRequestOptions options);
// For browser-wide keys, pass `kBrowserScopeTag`; for profile-scoped keys,
// pass the profile identifier.
std::unique_ptr<FooKeyStore> CreateFooKeyStore(std::string_view scope_tag);

// Variant 2: Documented count meanings and explicit delimiter rules
// `succeeded` is completed item count; `failed` is rejected item count.
void TapFooSummaryButton(int succeeded, int failed);
// Fragment payload to highlight (omits the leading `#` delimiter).
virtual void SetFooHighlightFragment(
    const std::optional<std::string>& fragment) = 0;

// Variant 3: Bulleted descriptions disambiguating protocol parameters
// - `config`: Initial configuration for the flow.
// - `entryPoint`: Metrics source recorded when the flow starts.
// - `completion`: Invoked with the final outcome; may be nil.
- (void)startFooFlowWithConfig:(FooFlowConfig*)config
                    entryPoint:(FooEntryPoint)entryPoint
                    completion:(FooFlowCompletion)completion;
```
