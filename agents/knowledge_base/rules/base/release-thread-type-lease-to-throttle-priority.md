---
name: base/release-thread-type-lease-to-throttle-priority
rubric: correctness
severity: should_fix
---

**Rule.** Do not rely on PlatformThread::SetCurrentThreadType() to throttle or
demote thread priority when PlatformThread::RaiseThreadTypeLease may be active
on that thread. Components requiring priority reduction must coordinate with
lease holders to release or suppress active leases.

**Why.** PlatformThread::RaiseThreadTypeLease calculates effective thread
priority by taking std::max across all active leases and the base thread type.
Calling SetCurrentThreadType() only updates the base priority and cannot lower
the effective priority below any active lease.

## Examples

Bad:

```cpp
// If MainThreadSchedulerImpl holds RaiseThreadTypeLease(kPresentation),
// SetCurrentThreadType only updates the base priority; the effective
// priority remains kPresentation because leases take precedence via std::max.
if (should_throttle_to_default) {
  base::PlatformThread::SetCurrentThreadType(base::ThreadType::kDefault);
}
```

Good:

```cpp
// Coordinate with the component holding the lease to drop or suppress it
// when throttling or lower priority is needed. In the lease holder (e.g.
// MainThreadSchedulerImpl):
if (should_throttle_to_default) {
  raise_thread_type_lease_.reset();
}
```
