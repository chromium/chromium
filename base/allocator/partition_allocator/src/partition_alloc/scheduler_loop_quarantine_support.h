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
#include "partition_alloc/partition_alloc_base/component_export.h"
#include "partition_alloc/partition_alloc_base/memory/stack_allocated.h"
#include "partition_alloc/scheduler_loop_quarantine_impl.h"

#if PA_BUILDFLAG(IS_POSIX)
#include "partition_alloc/scheduler_loop_quarantine_hookable.h"
#endif  // PA_BUILDFLAG(IS_POSIX)

// Extra utilities for Scheduler-Loop Quarantine.
// This is a separate header to avoid cyclic reference between "thread_cache.h"
// and "scheduler_loop_quarantine.h".

namespace partition_alloc {

class PartitionRoot;

namespace internal {

// When this class is alive, Scheduler-Loop Quarantine for this thread is
// paused and freed allocations will be freed immediately.
template <typename Branch>
class ScopedSchedulerLoopQuarantineExclusion {
 public:
  ScopedSchedulerLoopQuarantineExclusion();
  ~ScopedSchedulerLoopQuarantineExclusion();

 private:
  std::array<std::optional<typename Branch::ScopedQuarantineExclusion>,
             Branch::kNumExclusions>
      instances_;
};

// This class manages the quarantine state during a task execution.
// It calls `OnTaskStart` in the constructor and `OnTaskFinish`
// in the destructor.
template <typename Branch>
class ScopedSchedulerLoopQuarantineTaskScope {
  // This is `PA_STACK_ALLOCATED()` to ensure that those two calls are made on
  // the same thread, allowing us to omit thread-safety analysis.
  PA_STACK_ALLOCATED();

  PA_ALWAYS_INLINE static Branch* GetQuarantineBranch() {
    return Branch::Get();
  }
  PA_ALWAYS_INLINE static bool IsInitialized() { return false; }

 public:
  explicit ScopedSchedulerLoopQuarantineTaskScope(
      QuarantineTaskType task_type = QuarantineTaskType::kNormal);
  ~ScopedSchedulerLoopQuarantineTaskScope();

  // Returns the entries that this scope's destructor will purge, or empty if
  // it will not purge (for example on a nested task or a branch without
  // task-controlled purge).
  PA_ALWAYS_INLINE SchedulerLoopQuarantineBranchUsage
  GetPendingPurgeUsage() const {
    if (!active_) {
      return {};
    }

    auto* branch = GetQuarantineBranch();
    PA_CHECK(branch);
    if (!branch->WillPurgeOnTaskFinish()) {
      return {};
    }
    return branch->GetUsage();
  }

  bool active_ = false;
  const QuarantineTaskType task_type_;
};

// static
template <>
PA_ALWAYS_INLINE bool ScopedSchedulerLoopQuarantineTaskScope<
    ThreadBoundSchedulerLoopQuarantineBranch>::IsInitialized() {
  return internal::ThreadCache::IsInitialized();
}

#if PA_BUILDFLAG(IS_POSIX)
// static
template <>
PA_ALWAYS_INLINE bool ScopedSchedulerLoopQuarantineTaskScope<
    HookableSchedulerLoopQuarantineBranch<true>>::IsInitialized() {
  return SchedulerLoopQuarantineBranchHooks::IsInstalled();
}
#endif  // PA_BUILDFLAG(IS_POSIX)

template <typename Branch>
PA_ALWAYS_INLINE ScopedSchedulerLoopQuarantineTaskScope<Branch>::
    ScopedSchedulerLoopQuarantineTaskScope(QuarantineTaskType task_type)
    : task_type_(task_type) {
  active_ = IsInitialized();
  if (!active_) {
    return;
  }
  auto* branch = GetQuarantineBranch();
  // TODO(crbug.com/597153267): Since HookableSchedulerLoopQuarantine allows
  // `Get()` returns `nullptr`, the PA_CHECK() may fail.In the case, we will
  // investigate the issue (suspect RawPtrAsanServiceV2's issues) and
  // if it is not possible to fix the failure, we will replace it with
  // `if (!branch) { return; }`.
  PA_CHECK(branch);
  branch->OnTaskStart(task_type_);
}

template <typename Branch>
PA_ALWAYS_INLINE ScopedSchedulerLoopQuarantineTaskScope<
    Branch>::~ScopedSchedulerLoopQuarantineTaskScope() {
  if (!active_) {
    return;
  }
  auto* branch = GetQuarantineBranch();
  PA_CHECK(branch);
  branch->OnTaskFinish(task_type_);
}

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

extern template class PA_EXPORT_TEMPLATE_DECLARE(
    PA_COMPONENT_EXPORT(PARTITION_ALLOC))
    ScopedSchedulerLoopQuarantineExclusion<
        internal::ThreadBoundSchedulerLoopQuarantineBranch>;

#if PA_BUILDFLAG(IS_POSIX)
extern template class PA_EXPORT_TEMPLATE_DECLARE(
    PA_COMPONENT_EXPORT(PARTITION_ALLOC))
    ScopedSchedulerLoopQuarantineExclusion<
        HookableSchedulerLoopQuarantineBranch<true>>;
#endif  // PA_BUILDFLAG(IS_POSIX)

}  // namespace internal

using ScopedSchedulerLoopQuarantineExclusion =
    internal::ScopedSchedulerLoopQuarantineExclusion<
        internal::ThreadBoundSchedulerLoopQuarantineBranch>;
using ScopedSchedulerLoopQuarantineTaskScope =
    internal::ScopedSchedulerLoopQuarantineTaskScope<
        internal::ThreadBoundSchedulerLoopQuarantineBranch>;

}  // namespace partition_alloc

#endif  // PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_SUPPORT_H_
