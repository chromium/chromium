---
name: ios/document-enums-and-enumerator-values
description: Document enum declarations, non-obvious enumerators, multi-flow transition directions, and canonical repo-relative paths for mirrored upstream types or schemas
rubric: readability
severity: should_fix
citations:
  - path: docs/documentation_guidelines.md
    heading: Interface / class documentation
    quote: Class and function declarations in header files describe to the world how a piece of code should be used.
---

**Rule.** Document each enum declaration with what the type controls and how
callers use it. For non-obvious enumerators and related constants (such as event
triggers, feature mappings, or subsystem IDs), document concrete behavior,
trigger causes, invariants, or domain acronyms. When an enumerator spans
multiple flows or state transitions, qualify the transition direction for each
trigger instead of using an ambiguous shared verb, scoping comments to handled
behavior. When an enum or constant mirrors an upstream framework type, external
definition, or protobuf schema, cite the counterpart symbol and its full
repository-relative path.

**Why.** Enum declarations define the domain vocabulary callers depend on.
Concrete enumerator comments explain what triggers each value and which feature
or invariant it represents, while explicit transition directions distinguish
opposite state changes such as entering versus exiting a mode. Citing the
counterpart symbol and full repository-relative path keeps mirrored values
traceable and synchronized with their upstream source of truth.

## Examples

Bad:

```cpp
// Bad: Tautological enum comment and unexplained feature mapping.
// Theme describing the look of the view.
enum class ExampleTheme {
  kDynamic = 1,
  kDark,
};
enum class ExampleFeature : NSInteger {
  kCustomQuery,
};

// Bad: Ambiguous transition direction across multiple actions.
// Reported when exiting expanded mode via button or menu tap.
kTriggeredByUser = 3,

// Bad: Constant or enum mirroring an upstream type or proto schema without the
// origin path.
inline constexpr char kExampleEntrypointID[] = "62";
enum class ExampleImportStatus {
  kNone,
  kUnknownError,
};
```

Good:

```cpp
// Good: Explains what the enum controls and what each feature represents.
// Specifies whether the view matches the device appearance or forces dark mode.
enum class ExampleTheme {
  // Follows the system light or dark appearance.
  kDynamic = 1,
  // Always renders in dark appearance.
  kDark,
};
// Identifies optional features callers pass to enable specialized behaviors.
enum class ExampleFeature : NSInteger {
  // Represents the `kExampleFeature` feature used for custom model queries.
  kCustomQuery,
};

// Good: Qualifies transition direction for each trigger action.
// Reported when exiting expanded mode via button tap or entering via menu tap.
kTriggeredByUser = 3,

// Good: Cites canonical repository-relative path and counterpart symbol name.
// Mirrored from EXAMPLE_SHORTCUT_ENTRY_POINT in
// components/example/proto/entry_point.proto.
inline constexpr char kExampleEntrypointID[] = "62";
// Matches example::ExampleImportRecord::Status in
// components/example/core/import_results.h.
enum class ExampleImportStatus {
  // Should not be used.
  kNone,
  // Any other error state.
  kUnknownError,
};
```
