---
name: ios/prefer-value-or-for-default-fallback
description: Use std::optional::value_or(...) to unwrap an optional with a cheap fallback instead of if/else branches or ternaries; keep explicit branching for expensive or side-effecting fallbacks, or when you want a reference or non-owning view.
rubric: readability
severity: nit
---

**Rule.** Use `std::optional::value_or(...)` to unwrap an optional with a cheap
fallback instead of `if`/`else` branches or ternaries like
`opt.has_value() ? opt.value() : fallback`. When a non-const named optional is
no longer needed and holds a move-only or expensive-to-copy value, call
`std::move(opt).value_or(fallback)`. Keep explicit branching when you want a
reference or non-owning view, or when the fallback is expensive, has side
effects, or requires the optional to be empty.

**Why.** `std::optional::value_or(...)` returns the contained value or fallback
in one expression instead of repeating the optional to check and unwrap it.
Calling `std::move(opt).value_or(...)` selects the rvalue overload to move the
value out instead of requiring a copy. Because `value_or(...)` is a function
call, its fallback argument is evaluated even when the optional has a value.
`value_or(...)` always returns by value, so taking a reference or non-owning
view of the result copies or dangles.

## Examples

Bad:

```cpp
// Variant 1: Ternary checking has_value() and calling value().
int ResolveMaxRetries(std::optional<int> max_retries) {
  return max_retries.has_value() ? max_retries.value() : kDefaultMaxRetries;
}

// Variant 2: Ternary moving from a named optional with a cheap fallback.
std::string ResolveLabel(std::optional<std::string> label) {
  return label.has_value() ? std::move(label.value()) : "";
}

// Variant 3: if/else branch assigning from an optional with a cheap fallback.
void Foo::SetTimeout(std::optional<base::TimeDelta> timeout) {
  if (timeout.has_value()) {
    timeout_ = timeout.value();
  } else {
    timeout_ = kDefaultTimeout;
  }
}
```

Good:

```cpp
// Variant 1: Unwrap directly with value_or().
int ResolveMaxRetries(std::optional<int> max_retries) {
  return max_retries.value_or(kDefaultMaxRetries);
}

// Variant 2: Move from a named optional via std::move(opt).value_or().
std::string ResolveLabel(std::optional<std::string> label) {
  return std::move(label).value_or("");
}

// Variant 3: Assign directly with value_or().
void Foo::SetTimeout(std::optional<base::TimeDelta> timeout) {
  timeout_ = timeout.value_or(kDefaultTimeout);
}
```
