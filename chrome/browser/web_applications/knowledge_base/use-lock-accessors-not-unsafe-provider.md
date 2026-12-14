---
name: webapps/use-lock-accessors-not-unsafe-provider
description: >-
  Check WebApps registry mutations and unsafe WebAppProvider access. Acquire a
  command lock and use lock accessors instead of provider unsafe getters.
rubric: correctness
severity: blocking
---

<!-- Rationale: https://crbug.com/596092361#comment4 -->

<!-- TODO(crbug.com/595709290): Drop the sync_bridge_unsafe() clause once base::PassKey enforces it at compile time. -->

**Rule.** Never write to the web app registry through
`sync_bridge_unsafe().BeginUpdate()`. Always acquire a command lock and write
through `lock.sync_bridge().BeginUpdate()` or
`lock_->sync_bridge().BeginUpdate()`. Inside commands, jobs, or callbacks after
asynchronous hops, never call `registrar_unsafe()`, `sync_bridge_unsafe()`,
`os_integration_manager()`, or `install_manager()` directly on `WebAppProvider`.
Read and mutate subsystems through the held lock's `WithAppResources` accessors
(`registrar()`, `sync_bridge()`, `os_integration_manager()`, and
`install_manager()`).

**Do not flag.** Do not flag (1) writes through
`lock.sync_bridge().BeginUpdate()` or `lock_->sync_bridge().BeginUpdate()`
outside `commands/` or `jobs/` when a lock is held (for example via
`WebAppCommandScheduler::ScheduleCallback` in controllers or UI managers), (2)
documented synchronous UI-thread `registrar_unsafe()` reads outside commands or
jobs that carry an explanatory comment per
`chrome/browser/web_applications/AGENTS.md` rule 3, (3) existing lock-less sites
in `jobs/finalize_install_or_update_job.cc` and
`os_integration/os_integration_manager.cc`, or (4) `locks/with_app_resources.cc`
and `web_app_sync_bridge.(cc|h)`.

**Why.** Direct writes through `sync_bridge_unsafe().BeginUpdate()` and direct
`WebAppProvider` calls inside commands, jobs, or async callbacks skip
`PartitionedLockManager` serialization. Concurrent commands can mutate app state
across async hops, causing stale reads or conflicting registry updates.

## Examples

Bad:

```cpp
void SetAppFlagFromController(WebAppProvider* provider,
                              const webapps::AppId& app_id) {
  // Skips command locking by writing directly through sync_bridge_unsafe().
  ScopedRegistryUpdate update = provider->sync_bridge_unsafe().BeginUpdate();
  if (WebApp* app = update->UpdateApp(app_id)) {
    app->SetWasShortcutApp(false);
  }
}

void UpdateBadgeJob::OnIconsReady() {
  // Skips the held lock inside a job after an async step.
  const WebApp* app = provider_->registrar_unsafe().GetAppById(
      app_id_, WebAppFilter::DisplaysBadgeOnOs());
  if (app) {
    provider_->os_integration_manager().Synchronize(app_id_,
                                                    base::DoNothing());
  }
}
```

Good:

```cpp
void SetAppFlagFromController(WebAppProvider* provider,
                              const webapps::AppId& app_id) {
  provider->scheduler().ScheduleCallback<AppLock>(
      "SetAppFlag", AppLockDescription(app_id),
      base::BindOnce(
          [](const webapps::AppId& app_id, AppLock& lock,
             base::DictValue& debug_value) {
            ScopedRegistryUpdate update = lock.sync_bridge().BeginUpdate();
            if (WebApp* app = update->UpdateApp(app_id)) {
              app->SetWasShortcutApp(false);
            }
          },
          app_id),
      base::DoNothing());
}

void UpdateBadgeJob::OnIconsReady() {
  const WebApp* app = lock_resources_->registrar().GetAppById(
      app_id_, WebAppFilter::DisplaysBadgeOnOs());
  if (app) {
    ScopedRegistryUpdate update = lock_resources_->sync_bridge().BeginUpdate();
    if (WebApp* mutable_app = update->UpdateApp(app_id_)) {
      mutable_app->SetWasShortcutApp(false);
    }
    lock_resources_->os_integration_manager().Synchronize(app_id_,
                                                          base::DoNothing());
  }
}
```
