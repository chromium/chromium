// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_SUPPORT_H_
#define PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_SUPPORT_H_

#include <array>
#include <optional>
#include <variant>

#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/internal/thread_cache_internal.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/memory/stack_allocated.h"
#include "partition_alloc/scheduler_loop_quarantine.h"

// Extra utilities for Scheduler-Loop Quarantine.
// This is a separate header to avoid cyclic reference between "thread_cache.h"
// and "scheduler_loop_quarantine.h".

namespace partition_alloc {

class PartitionRoot;

// When this class is alive, Scheduler-Loop Quarantine for this thread is
// paused and freed allocations will be freed immediately.
class PA_COMPONENT_EXPORT(PARTITION_ALLOC)
    ScopedSchedulerLoopQuarantineExclusion {
 public:
  ScopedSchedulerLoopQuarantineExclusion();
  ~ScopedSchedulerLoopQuarantineExclusion();

 private:
  std::array<std::optional<internal::ThreadBoundSchedulerLoopQuarantineBranch::
                               ScopedQuarantineExclusion>,
             kNumPartitions>
      instances_;
};

// This class manages the quarantine state during a task execution.
// It calls `OnTaskStart` in the constructor and `OnTaskFinish`
// in the destructor.
class PA_COMPONENT_EXPORT(PARTITION_ALLOC)
    ScopedSchedulerLoopQuarantineTaskScope {
  // This is `PA_STACK_ALLOCATED()` to ensure that those two calls are made on
  // the same thread, allowing us to omit thread-safety analysis.
  PA_STACK_ALLOCATED();

 public:
  PA_ALWAYS_INLINE explicit ScopedSchedulerLoopQuarantineTaskScope(
      QuarantineTaskType task_type = QuarantineTaskType::kNormal)
      : task_type_(task_type) {
    active_ = internal::ThreadCache::IsInitialized();
    if (!active_) {
      return;
    }

    internal::ThreadCache* tcache =
        internal::ThreadCache::EnsureAndGetForQuarantine();
    PA_CHECK(internal::ThreadCache::IsValid(tcache));

    tcache->GetSchedulerLoopQuarantineBranch().OnTaskStart(task_type_);
  }

  PA_ALWAYS_INLINE ~ScopedSchedulerLoopQuarantineTaskScope() {
    if (!active_) {
      return;
    }

    internal::ThreadCache* tcache =
        internal::ThreadCache::EnsureAndGetForQuarantine();
    PA_CHECK(internal::ThreadCache::IsValid(tcache));

    tcache->GetSchedulerLoopQuarantineBranch().OnTaskFinish(task_type_);
  }

  // Returns the entries that this scope's destructor will purge, or empty if
  // it will not purge (for example on a nested task or a branch without
  // task-controlled purge).
  PA_ALWAYS_INLINE SchedulerLoopQuarantineBranchUsage
  GetPendingPurgeUsage() const {
    if (!active_) {
      return {};
    }

    internal::ThreadCache* tcache =
        internal::ThreadCache::EnsureAndGetForQuarantine();
    PA_CHECK(internal::ThreadCache::IsValid(tcache));

    auto& branch = tcache->GetSchedulerLoopQuarantineBranch();
    if (!branch.WillPurgeOnTaskFinish()) {
      return {};
    }
    return branch.GetUsage();
  }

  bool active_ = false;
  const QuarantineTaskType task_type_;
};

namespace internal {
class PA_COMPONENT_EXPORT(PARTITION_ALLOC)
    ScopedSchedulerLoopQuarantineBranchAccessorForTesting {
 public:
  explicit ScopedSchedulerLoopQuarantineBranchAccessorForTesting(
      PartitionRoot* allocator_root);
  ~ScopedSchedulerLoopQuarantineBranchAccessorForTesting();

  bool IsQuarantined(void* object);
  size_t GetCapacityInBytes();
  void Purge();
  int PausedCount();

 private:
  std::variant<internal::GlobalSchedulerLoopQuarantineBranch*,
               internal::ThreadBoundSchedulerLoopQuarantineBranch*>
      branch_;
};

}  // namespace internal

}  // namespace partition_alloc

#endif  // PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_SUPPORT_H_
