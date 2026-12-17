// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "partition_alloc/scheduler_loop_quarantine_support.h"

#include "partition_alloc/internal/partition_root_internal.h"

namespace partition_alloc::internal {

namespace {

template <typename Branch>
void ExcludeSchedulerLoopQuarantineBranch(
    std::array<std::optional<typename Branch::ScopedQuarantineExclusion>,
               Branch::kNumExclusions>& instances) {}

template <>
void ExcludeSchedulerLoopQuarantineBranch<
    internal::ThreadBoundSchedulerLoopQuarantineBranch>(
    std::array<
        std::optional<internal::ThreadBoundSchedulerLoopQuarantineBranch::
                          ScopedQuarantineExclusion>,
        internal::ThreadBoundSchedulerLoopQuarantineBranch::kNumExclusions>&
        instances) {
  for (size_t index = 0; index < kNumPartitions; ++index) {
    internal::ThreadCache* tcache = internal::ThreadCache::Get(index);
    if (internal::ThreadCache::IsValid(tcache)) {
      instances[index].emplace(tcache->GetSchedulerLoopQuarantineBranch());
    }
  }
}

#if PA_BUILDFLAG(IS_POSIX)
template <>
void ExcludeSchedulerLoopQuarantineBranch<
    HookableSchedulerLoopQuarantineBranch<true>>(
    std::array<std::optional<HookableSchedulerLoopQuarantineBranch<
                   true>::ScopedQuarantineExclusion>,
               HookableSchedulerLoopQuarantineBranch<true>::kNumExclusions>&
        instances) {
  auto* branch = HookableSchedulerLoopQuarantineBranch<true>::Get();
  if (branch) {
    instances[0].emplace(*branch);
  }
}
#endif  // PA_BUILDFLAG(IS_POSIX)

}  // namespace

template <typename Branch>
ScopedSchedulerLoopQuarantineExclusion<
    Branch>::ScopedSchedulerLoopQuarantineExclusion() {
  ExcludeSchedulerLoopQuarantineBranch<Branch>(instances_);
}

template <typename Branch>
ScopedSchedulerLoopQuarantineExclusion<
    Branch>::~ScopedSchedulerLoopQuarantineExclusion() = default;

ScopedSchedulerLoopQuarantineBranchAccessorForTesting::
    ScopedSchedulerLoopQuarantineBranchAccessorForTesting(
        PartitionRoot* allocator_root) {
  if (allocator_root->settings_.with_thread_cache) {
    internal::ThreadCache* tcache = allocator_root->thread_cache_for_testing();
    if (internal::ThreadCache::IsValid(tcache)) {
      branch_ = &tcache->GetSchedulerLoopQuarantineBranch();
      return;
    }
  }
  branch_ = &allocator_root->scheduler_loop_quarantine_;
}

ScopedSchedulerLoopQuarantineBranchAccessorForTesting::
    ~ScopedSchedulerLoopQuarantineBranchAccessorForTesting() = default;

bool ScopedSchedulerLoopQuarantineBranchAccessorForTesting::IsQuarantined(
    void* object) {
  if (branch_.index() == 0) {
    return std::get<0>(branch_)->IsQuarantinedForTesting(object);
  } else {
    return std::get<1>(branch_)->IsQuarantinedForTesting(object);
  }
}

size_t
ScopedSchedulerLoopQuarantineBranchAccessorForTesting::GetCapacityInBytes() {
  if (branch_.index() == 0) {
    return std::get<0>(branch_)->GetCapacityInBytes();
  } else {
    return std::get<1>(branch_)->GetCapacityInBytes();
  }
}

void ScopedSchedulerLoopQuarantineBranchAccessorForTesting::Purge() {
  if (branch_.index() == 0) {
    std::get<0>(branch_)->Purge();
  } else {
    std::get<1>(branch_)->Purge();
  }
}

int ScopedSchedulerLoopQuarantineBranchAccessorForTesting::PausedCount() {
  if (branch_.index() == 0) {
    return std::get<0>(branch_)->PausedCountForTesting();
  } else {
    return std::get<1>(branch_)->PausedCountForTesting();
  }
}

template class PA_EXPORT_TEMPLATE_DEFINE(PA_COMPONENT_EXPORT(PARTITION_ALLOC))
    ScopedSchedulerLoopQuarantineExclusion<
        internal::ThreadBoundSchedulerLoopQuarantineBranch>;

#if PA_BUILDFLAG(IS_POSIX)
template class PA_EXPORT_TEMPLATE_DEFINE(PA_COMPONENT_EXPORT(PARTITION_ALLOC))
    ScopedSchedulerLoopQuarantineExclusion<
        HookableSchedulerLoopQuarantineBranch<true>>;
#endif  // PA_BUILDFLAG(IS_POSIX)

}  // namespace partition_alloc::internal
