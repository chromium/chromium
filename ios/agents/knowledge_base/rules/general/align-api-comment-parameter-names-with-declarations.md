---
name: ios/align-api-comment-parameter-names-with-declarations
description: Use the declared spelling and casing for parameter names in comments on function and method declarations, and remove references to deleted parameters
rubric: readability
severity: nit
citations:
  - path: docs/documentation_best_practices.md
    heading: Documentation is the story of your code
    quote: This documentation details what arguments the method takes, what it returns, any "gotchas" or restrictions, and what exceptions it can throw or errors it can return.
---

**Rule.** When the comment on a function or method declaration names a
parameter, use the spelling and casing from the declaration (such as
`not_before`, not `notBefore`), and remove references to deleted parameters. Do
not flag descriptions that do not name a parameter (such as "the start time"),
names of other symbols, comment style, or parameters the comment does not
mention.

**Why.** A declaration comment is the API contract for a function or method.
Callers rely on the parameter names in it to tell which argument each documented
restriction applies to. See
`docs/documentation_best_practices.md#documentation-is-the-story-of-your-code`.

## Examples

Bad:

```cpp
// Variant 1: Parameter casing mismatch between comment and declaration.
// Sets the validity window. `notBefore` must precede `notAfter`.
void SetValidityWindow(base::Time not_before, base::Time not_after);

// Variant 2: Deleted parameter still referenced in the comment.
// Initializes a banner with `style`. `title` must be non-empty, and `icon`
// may be `nil` to omit the leading image.
- (instancetype)initWithTitle:(NSString*)title style:(FooBannerStyle)style;
```

Good:

```cpp
// Variant 1: Parameter names match the declared spelling and casing.
// Sets the validity window. `not_before` must precede `not_after`.
void SetValidityWindow(base::Time not_before, base::Time not_after);

// Variant 2: Deleted parameter removed from the comment.
// Initializes a banner with `style`. `title` must be non-empty.
- (instancetype)initWithTitle:(NSString*)title style:(FooBannerStyle)style;
```
