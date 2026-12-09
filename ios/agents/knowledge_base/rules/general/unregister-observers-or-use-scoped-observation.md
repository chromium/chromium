---
name: ios/unregister-observers-or-use-scoped-observation
description: Manage observer lifetimes with ScopedObservation, guard manual unregistration in shutdown, and reset observations or bridges before clearing pointers in destruction callbacks
rubric: safety
severity: blocking
citations:
  - path: docs/ui/learn/bestpractices/ownership.md
    heading: Prefer scoping objects
    quote: '**Prefer scoping objects to paired Add/Remove-type calls**. For example, use a `base::ScopedObservation<>` instead of directly calling `View::AddObserver()` and `RemoveObserver()`. Such objects reduce the likelihood of use-after-free.'
  - path: docs/dangling_ptr_guide.md
    heading: Observer callback
    quote: It is important to clear the pointer when the object is about to be deleted. Chrome uses the observer pattern heavily. In some cases, the observer does not clear its pointer toward the observed class when notified of its destruction.
  - path: components/signin/public/identity_manager/README.md
    heading: Invariants
    quote: '- **KeyedService Lifecycle**: `IdentityManager` is tied to the lifecycle of its associated `Profile` / `BrowserState`. Observers must detach prior to destruction or during `OnIdentityManagerShutdown()`.'
  - path: components/signin/public/identity_manager/objc/README.md
    heading: Invariants
    quote: '- **Re-entrant Shutdown Safety**: During `OnIdentityManagerShutdown`, the bridge resets its observation and clears its `IdentityManager` pointer before notifying the delegate via `identityManagerDidShutdown:`, safely tolerating immediate deallocation of the bridge by its owner inside the callback.'
---

**Rule.** Manage C++ observer lifetimes with `base::ScopedObservation`,
`base::ScopedMultiSourceObservation`, or `PrefChangeRegistrar` instead of manual
`AddObserver` and `RemoveObserver` calls. When manually unregistering during
teardown or `KeyedService::Shutdown()`, guard the pointer with a null check
before calling `RemoveObserver(this)` and clearing it. Never leave destruction
or shutdown callbacks (`*BeingDeleted()`, `On*Destroyed()`, `On*Shutdown()`,
`-*DidShutdown:`) empty. Reset the observation or bridge before clearing unowned
`raw_ptr<T>` or service pointers to `nullptr`, or assert `NOTREACHED()` when
dependency ordering guarantees the observer is destroyed first.

**Why.** Scoped observation helpers unregister automatically on destruction and
make `.Reset()` idempotent across repeated or partial teardown paths. Resetting
observations and bridges before clearing unowned pointers prevents dangling
`raw_ptr<T>` crashes, `ObserverList` `CHECK` failures, and use-after-free bugs
if the owner deallocates the observer during the callback. `NOTREACHED()`
enforces lifetime invariants where dependency ordering prevents the callback
from running. See `docs/ui/learn/bestpractices/ownership.md` and
`docs/dangling_ptr_guide.md`.

## Examples

Bad:

```cpp
// Variant 1: Clearing service pointer without resetting observer bridge.
- (void)fooDataServiceDidShutdown:(FooDataService*)service {
  _fooDataService = nullptr;  // Missing _fooDataServiceBridge.reset()!
}

// Variant 2: Unguarded manual unregistration in Shutdown().
void FooSyncObserverService::Shutdown() {
  foo_data_service_->RemoveObserver(this);  // Crashes if null or already shut down.
  foo_data_service_ = nullptr;
}

// Variant 3: Empty destruction callback or missing raw_ptr reset.
void FooClientImpl::FooModelBeingDeleted() {}
void FooTaskTracker::OnFooTaskDestroyed(FooTask* task) {
  tasks_observation_.RemoveObservation(task);
  // Missing task_ = nullptr leaves a dangling raw_ptr.
}
```

Good:

```cpp
// Variant 1: Reset observer bridge before clearing the unowned service pointer.
- (void)fooDataServiceDidShutdown:(FooDataService*)service {
  _fooDataServiceBridge.reset();
  _fooDataService = nullptr;
}

// Variant 2: Reset ScopedObservation in Shutdown() and clear the pointer.
void FooSyncObserverService::Shutdown() {
  scoped_observation_.Reset();
  foo_data_service_ = nullptr;
}

// Variant 3: Assert NOTREACHED() when guaranteed unreachable, and clear raw_ptrs.
void FooMetricsService::FooModelBeingDeleted() {
  NOTREACHED();  // KeyedService dependencies guarantee prior destruction.
}
void FooTaskTracker::OnFooTaskDestroyed(FooTask* task) {
  tasks_observation_.RemoveObservation(task);
  task_ = nullptr;
}
```
