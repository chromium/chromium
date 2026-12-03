# Web App Domain Models (`chrome/browser/web_applications/model`)

This directory contains self-contained C++ value types owned by `WebApp` (such
as `ManagementData`, `IsolationData`, `DisplayOverride`, `PendingMigrationInfo`,
`MigrationSource`, and `AppInstalledBy`) along with focused model helpers.

## Domain-Model Pattern (`Parse()` / `ToProto()`)

Newly migrated domain models (such as `ManagementData`, `PendingMigrationInfo`,
and `MigrationSource`) keep invalid state unrepresentable in C++ while safely
parsing and serializing LevelDB protobufs:

- **Invariant-Enforcing C++ Mutators:** Constructors and mutators validate
  structural and cross-field invariants via `CHECK`s and type-safe storage (for
  example, `std::variant` or private constructors) so invalid combinations
  cannot be constructed in memory.
- **Non-Crashing Model Parsing:** Model-level protobuf deserialization uses a
  static `Parse(const proto::...&)` or `ParseAndCreate(const proto::...&)`
  factory returning `std::optional<T>` or `base::expected<T, ParseError>`,
  rejecting malformed or corrupt on-disk submessages gracefully rather than
  hitting `NOTREACHED()`.
- **Serialization & Diagnostics:** `ToProto()` serializes validated in-memory
  state back to protobuf, while `AsDebugValue()` / `ToDebugValue()` and
  `operator<<` provide structured diagnostics for `chrome://web-app-internals`
  and test output.

## `ManagementData`

[`ManagementData`](management_data.h) consolidates active
`WebAppManagement::Type` source membership (`GetSources()`) and per-source
installation configuration in a single container:

- **Single Source of Truth:** Active source membership (`GetSources()` /
  `HasSource()`) stays synchronized with per-source data via `AddSource()` and
  `RemoveSource()` (per-source field mutators `CHECK(HasSource(type))`),
  preventing drift between source membership and per-source metadata.
- **Type-Safe Per-Source Configuration:** `install_urls` is restricted to the 9
  external source types (`kSourcesWithInstallUrls`), `is_placeholder` is
  restricted to `kPolicy` and `kKiosk` (`kSourcesWithPlaceholder`), and
  `additional_policy_ids` is restricted to `kWebAppStore`
  (`kSourcesWithAdditionalPolicyIds`).
- **Zero-Source Pending Uninstalls:** Newly constructed `WebApp` instances start
  with an empty `ManagementData` before sources are added, whereas persisted
  `WebApp` records (`ParseWebAppProto()` and `WebAppToProto()`) require at least
  one active source unless `WebApp::is_uninstalling()` is `true` (so
  `ManagementData::Parse()` accepts an empty `proto::ManagementData` and leaves
  the `is_uninstalling()` check to `ParseWebAppProto()`).
- **`WebApp` Read/Write Boundary:** Callers read per-source configuration
  directly through `WebApp::management_data()`, while mutations are proxied
  through `WebApp` methods (no mutable `ManagementData&` getter is exposed) so
  cross-field `WebApp` invariants (such as `kSync` vs.
  `SUGGESTED_FROM_MIGRATION`) remain enforced at a single choke point.
