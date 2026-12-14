---
name: webapps-command-and-lock-review
description: >-
  Reviews non-test desktop WebApps C++ files for WebAppCommand control-flow
  invariants: calling CompleteAndSelfDestruct() on every exit path after
  StartWithLock(), encapsulating multi-step async read-then-act flows in
  commands, and avoiding blocking waits on child commands. Use when adding or
  modifying WebAppCommand subclasses or multi-step async WebApps flows.
---

### `WEBAPPS_COMMAND_MUST_COMPLETE_AND_SELF_DESTRUCT`: Every exit path after `StartWithLock()` must call `CompleteAndSelfDestruct()`

- **Severity**: ERROR
- **Why**: Once `WebAppCommand::StartWithLock()` runs, the command holds its
  `PartitionedLockManager` locks until `CompleteAndSelfDestruct()` is called. If
  any early return or continuation callback exits without calling
  `CompleteAndSelfDestruct()`, the lock is never released and the entire
  `WebAppCommandManager` queue hangs indefinitely.
- **Look for**:
  - `return;` or early-exit branches inside `StartWithLock()` or any `On*`
    continuation callback of a `WebAppCommand` that do not call
    `CompleteAndSelfDestruct()`.
  - Error branches that only log or only invoke a caller callback without
    calling `CompleteAndSelfDestruct()`.
  - `WeakPtr`-bound continuation callbacks where a failure or null-check path
    returns without completing the command.
- **Do not flag**: Paths that explicitly call `CompleteAndSelfDestruct()`
  (including via a helper method that always calls it), or code that executes
  before `StartWithLock()` is called.

### `WEBAPPS_MULTI_STEP_ASYNC_FLOW_REQUIRES_COMMAND`: Encapsulate multi-step async read-then-act flows in a `WebAppCommand`

- **Severity**: ERROR
- **Why**: Multi-step asynchronous flows that read `WebAppRegistrar` state and
  then mutate or act on app state across callbacks outside a `WebAppCommand` do
  not go through `PartitionedLockManager` serialization. Queued install, update,
  or uninstall commands can modify the app between callbacks.
- **Look for**: Multi-step asynchronous flows in controllers, managers,
  `KeyedService` classes, or `TabHelper` classes that read `WebAppRegistrar` and
  then mutate or act on app state across `base::BindOnce` callbacks or posted
  tasks instead of running inside a `WebAppCommand`.
- **Fix**: Encapsulate the multi-step flow in a `WebAppCommand` scheduled via
  `provider->scheduler()`, holding an `AppLock` or `AllAppsLock` across all
  steps.
- **Do not flag**: Flows already executing inside a `WebAppCommand` or `Job`
  under a held lock, `CallbackCommand` operations scheduled via
  `scheduler().ScheduleCallback*()`, or direct `WebAppSyncBridge` internals.

### `WEBAPPS_NO_BLOCKING_WAIT_BETWEEN_COMMANDS`: Never schedule a child command from a running command and wait for its completion

- **Severity**: ERROR
- **Why**: A running `WebAppCommand` holds its `PartitionedLockManager` locks
  until `CompleteAndSelfDestruct()` is called. If a running command schedules a
  second command via `scheduler()` and waits for its completion callback before
  calling `CompleteAndSelfDestruct()`, the child command will wait forever in
  `PartitionedLockManager` if it requests an overlapping `AppLock` or
  `AllAppsLock`, causing an unrecoverable deadlock.
- **Look for**: Calls to `provider_->scheduler().*` or `scheduler_->*` inside a
  `WebAppCommand` subclass where the completion callback is bound back to `this`
  (e.g. `base::BindOnce(&MyCommand::OnSubCommandDone, ...)` via `GetWeakPtr()`)
  to continue execution before `CompleteAndSelfDestruct()`.
- **Do not flag**: Extracting shared logic into a reusable Job class in
  `chrome/browser/web_applications/jobs/` that runs under the parent command's
  existing `*lock_`, upgrading a lock via
  `lock_manager().UpgradeAndAcquireLock(...)`, or scheduling a follow-up command
  immediately before `CompleteAndSelfDestruct()` without awaiting its
  completion.
