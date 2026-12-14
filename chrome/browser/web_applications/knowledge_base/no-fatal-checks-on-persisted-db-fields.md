---
name: webapps/no-fatal-checks-on-persisted-db-fields
description: >-
  Check WebApp getters, DB deserialization, and migrations for fatal checks.
  Never assert invariants on persisted fields without guaranteed legacy
  migration coverage.
rubric: safety
severity: blocking
---

<!-- Rationale: https://crbug.com/596092361#comment7 -->

**Rule.** Never add fatal `CHECK`, `CHECK_EQ`, `CHECK_NE`, `CHECK_IS_TEST()`,
`NOTREACHED()`, `ValidManifestId()`, or checking `GenerateManifestId*()`
assertions (such as `GenerateManifestId()` or
`GenerateManifestIdFromStartUrlOnly()`) on persisted `WebApp` database or sync
proto fields during deserialization, migration, or getters unless
`web_app_database_serialization.cc` and `WebAppDatabase` migrations in
`web_app_database.cc` guarantee all legacy on-disk records satisfy the
invariant. Handle missing or invalid persisted data gracefully, such as
returning `std::nullopt` or `nullptr`.

**Do not flag.** Do not flag `GenerateManifestIdUnsafe()` (the non-checking
variant for sync parsing in `web_app_helpers.h`) or in-memory model constructors
such as `PendingMigrationInfo` that validate freshly constructed data.

**Why.** User profiles contain legacy LevelDB rows and partial sync protos
written by older Chrome versions. Enforcing a new fatal invariant on read
without migrating or rejecting legacy records crashes Chrome on startup.

## Examples

Bad:

```cpp
DisplayMode WebApp::display_mode() const {
  if (display_mode_ == DisplayMode::kUndefined) {
    CHECK_IS_TEST();
  }
  return display_mode_;
}
```

Good:

```cpp
DisplayMode WebApp::display_mode() const {
  return display_mode_;
}

std::optional<PendingMigrationInfo> ParseMigrationProto(
    const proto::PendingMigrationInfo& proto) {
  if (!proto.has_manifest_id() || !proto.has_behavior() ||
      !IsValidProtoMigrationBehavior(proto.behavior())) {
    return std::nullopt;
  }
  std::optional<webapps::ManifestId> manifest_id =
      webapps::ManifestId::Create(proto.manifest_id());
  if (!manifest_id.has_value()) {
    return std::nullopt;
  }
  return PendingMigrationInfo(*manifest_id,
                              FromProtoMigrationBehavior(proto.behavior()),
                              std::nullopt);
}
```
