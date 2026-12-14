---
name: webapps/use-webapp-filter-for-registrar-queries
description: >-
  Check WebAppRegistrar lookups for installed apps or IWA types. Use
  WebAppFilter queries or IsInstallState instead of unfiltered getters or raw
  field checks.
rubric: correctness
severity: should_fix
---

<!-- Rationale: https://crbug.com/596092361#comment3 -->

**Rule.** Query `WebAppRegistrar` using `AppMatches(app_id, WebAppFilter::...)`,
`GetAppById(app_id, WebAppFilter::...)`,
`IsInstallState(app_id, {proto::InstallState::...})`,
`GetAppIds(WebAppFilter::...)`, or `GetApps(WebAppFilter::...)`. Use
`WebAppFilter::IsIsolatedApp()`, `WebAppFilter::IsIsolatedSubApp()`, or
`WebAppFilter::PolicyInstalledIsolatedWebApp()` for Isolated Web App checks.
Never use unfiltered 1-argument `GetAppById(app_id)` on its own,
`GetAppIds().size()`, `isolation_data().has_value()`,
`InstalledInOperatingSystemForTesting()` in production, or negated user-install
source checks to infer install eligibility or app type.

**Do not flag.** Do not flag queries inside `web_app_registrar.cc` or
`web_app_filter.*`, unfiltered 1-argument `GetAppById(app_id)` immediately after
an `AppMatches(app_id, ...)` check on the same app (for example in
`commands/app_migration_data_read_command.cc`), direct field getters after a
filtered `GetAppById()` check, or existing `GetInstallState()` reads.

**Why.** Unfiltered `GetAppById(app_id)` matches sync stubs and apps pending
uninstallation. Negating user-install checks misclassifies multi-source apps and
misses managed install state.

## Examples

Bad:

```cpp
const WebApp* app = registrar.GetAppById(app_id);
if (!app || !app->isolation_data().has_value() ||
    app->WasInstalledByUser()) {
  return false;
}
```

Good:

```cpp
if (!registrar.AppMatches(app_id,
                          WebAppFilter::PolicyInstalledIsolatedWebApp())) {
  return false;
}

bool IsInstalledWithOsIntegration(const WebAppRegistrar& registrar,
                                  const webapps::AppId& app_id) {
  return registrar.IsInstallState(
      app_id, {proto::InstallState::INSTALLED_WITH_OS_INTEGRATION});
}
```
