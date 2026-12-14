---
name: webapps/recheck-state-in-command-start-with-lock
description: >-
  Check WebAppCommand::StartWithLock() implementations operating on an existing
  app. Re-validate initial state via the lock registrar and complete early on
  mismatch.
rubric: correctness
severity: blocking
---

<!-- Rationale: https://crbug.com/596092361#comment5 -->

**Rule.** Every `WebAppCommand` operating on an existing app must re-validate
its initial preconditions at the entry of `StartWithLock()` using the held lock,
such as `lock_->registrar().AppMatches(app_id_, WebAppFilter::...)`, and call
`CompleteAndSelfDestruct()` early when those preconditions fail. Do not flag
install commands that create a new app without prior app state or `NoopLock`
commands that do not read per-app registrar state.

**Why.** Commands wait asynchronously in `WebAppCommandManager` to acquire their
locks. Earlier queued commands can uninstall or modify the target app before
`StartWithLock()` executes, causing crashes or invalid writes if preconditions
are not re-checked.

## Examples

Bad:

```cpp
void UpdateAppCommand::StartWithLock(std::unique_ptr<AppLock> lock) {
  lock_ = std::move(lock);
  // Assumes app_id_ is still installed without checking the registrar.
  const GURL& start_url = lock_->registrar().GetAppStartUrl(app_id_);
  StartFetch(start_url);
}
```

Good:

```cpp
void UpdateAppCommand::StartWithLock(std::unique_ptr<AppLock> lock) {
  lock_ = std::move(lock);
  if (!lock_->registrar().AppMatches(app_id_,
                                     WebAppFilter::IsAppSurfaceableToUser())) {
    CompleteAndSelfDestruct(CommandResult::kSuccess);
    return;
  }
  StartFetch(lock_->registrar().GetAppStartUrl(app_id_));
}
```
