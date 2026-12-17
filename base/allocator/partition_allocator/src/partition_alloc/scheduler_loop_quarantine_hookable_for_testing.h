// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_HOOKABLE_FOR_TESTING_H_
#define PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_HOOKABLE_FOR_TESTING_H_

#include "partition_alloc/scheduler_loop_quarantine_hookable.h"

namespace partition_alloc {

// RAII test helper that backs `HookableSchedulerLoopQuarantineBranch<true>`
// (for `internal::QuarantineTarget::kMiracleObjects`) with a
// `HookableSchedulerLoopQuarantineRoot`. Use it in tests that exercise the
// hookable branch directly or through `Free()` calls with
// `FreeFlags::kSchedulerLoopQuarantine`.
//
// On construction, lazily creates a process-wide TLS key to store per-thread
// branch instances (configured from `allocator`'s thread-bound quarantine
// config), installs a global `PartitionAllocHooks` free-override hook to route
// quarantined frees to the hookable branch, and installs
// `SchedulerLoopQuarantineBranchHooks`. On destruction, clears the override
// hooks, destroys the calling thread's TLS branch while the hooks are still
// active, and resets `SchedulerLoopQuarantineBranchHooks`.
//
// Constraints:
// - Instances must not overlap or nest; at most one instance may exist at a
//   time process-wide (enforced via `PA_CHECK`), and setup/teardown are not
//   thread-safe.
// - `quarantine_root` must outlive this object.
// - The destructor only cleans up the TLS branch on the calling thread; any
//   other thread that accesses the branch while this scope is active must exit
//   before this object is destroyed (while the root and hooks are still
//   valid).
// - Replaces process-wide `PartitionAllocHooks` override hooks on construction
//   and resets all of them to null on destruction without saving prior hooks.
class ScopedHookableSchedulerLoopQuarantine {
 public:
  explicit ScopedHookableSchedulerLoopQuarantine(
      HookableSchedulerLoopQuarantineRoot& quarantine_root);
  ~ScopedHookableSchedulerLoopQuarantine();

  // Returns the thread-bound hookable quarantine branch for the current thread.
  HookableSchedulerLoopQuarantineBranch<true>* GetQuarantineBranch();
  // Reconfigures the current thread's hookable quarantine branch with `config`.
  void ReconfigureSchedulerLoopQuarantineForCurrentThread(
      const internal::SchedulerLoopQuarantineConfig& config);

 private:
  HookableSchedulerLoopQuarantineRoot& root_;
};

}  // namespace partition_alloc

#endif  // PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_HOOKABLE_FOR_TESTING_H_
