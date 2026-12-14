---
name: webapps/reset-owned-job-on-completion-callback
description: >-
  Check WebAppCommand and Job completion callbacks owning child jobs. Reset the
  owned std::unique_ptr job at callback entry.
rubric: correctness
severity: should_fix
---

<!-- Rationale: https://crbug.com/596092361#comment6 -->

<!-- TODO(crbug.com/595709267): Retire once JobSlot enforces automatic reset. -->

**Rule.** When a `WebAppCommand` or parent job owns a child job in a
`std::unique_ptr<*Job>` member, call `*_job_.reset()` at the entry of the job's
completion callback before performing cleanup, starting another job, or calling
`CompleteAndSelfDestruct()`.

**Do not flag.** Do not flag job `std::unique_ptr` members declared after
`lock_` in the owning command class, where C++ reverse member destruction order
destroys the job before `lock_` (per
`chrome/browser/web_applications/jobs/README.md`).

**Why.** Child jobs hold `raw_ptr` or `raw_ref` pointers to the parent's lock
and can hold open file handles. Leaving a finished job alive past its completion
callback causes invalid lock references on lock release and delayed OS
file-handle cleanup on Windows.

## Examples

Bad:

```cpp
void MyUpdateCommand::OnJobComplete(bool success) {
  // Missing update_job_.reset() leaves the job alive during cleanup.
  if (!success) {
    CompleteAndSelfDestruct(CommandResult::kFailure);
    return;
  }
  CompleteAndSelfDestruct(CommandResult::kSuccess);
}
```

Good:

```cpp
void MyUpdateCommand::OnJobComplete(bool success) {
  update_job_.reset();
  if (!success) {
    CompleteAndSelfDestruct(CommandResult::kFailure);
    return;
  }
  CompleteAndSelfDestruct(CommandResult::kSuccess);
}
```
