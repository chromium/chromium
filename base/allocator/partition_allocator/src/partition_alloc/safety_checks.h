// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PARTITION_ALLOC_SAFETY_CHECKS_H_
#define PARTITION_ALLOC_SAFETY_CHECKS_H_

#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/memory/stack_allocated.h"

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
#include "partition_alloc/scheduler_loop_quarantine_support.h"
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

namespace partition_alloc {

namespace internal {

// Utility class to exclude deallocation from optional safety checks when an
// instance is on the stack. Can be applied to performance critical functions.
template <typename Exclusion>
class ScopedSafetyChecksExclusion {
  PA_STACK_ALLOCATED();

 public:
  ScopedSafetyChecksExclusion();
  ~ScopedSafetyChecksExclusion();

 private:
  Exclusion opt_out_scheduler_loop_quarantine_;
};

template <typename Exclusion>
PA_ALWAYS_INLINE
ScopedSafetyChecksExclusion<Exclusion>::ScopedSafetyChecksExclusion() = default;
template <typename Exclusion>
PA_ALWAYS_INLINE
    ScopedSafetyChecksExclusion<Exclusion>::~ScopedSafetyChecksExclusion() =
        default;

// Note: Since `ScopedSafetyChecksExclusion` requires memory for `Exclusion`
// member, use this no-op ScopedSafetyChecksExclusion if no safety checks are
// required.
class [[maybe_unused]] ScopedSafetyChecksExclusionNoop {
  PA_STACK_ALLOCATED();

 public:
  ScopedSafetyChecksExclusionNoop() = default;
  ~ScopedSafetyChecksExclusionNoop() = default;
};

}  // namespace internal

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
using ScopedSafetyChecksExclusion = internal::ScopedSafetyChecksExclusion<
    ScopedSchedulerLoopQuarantineExclusion>;
#else
using ScopedSafetyChecksExclusion = internal::ScopedSafetyChecksExclusionNoop;
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

}  // namespace partition_alloc

#endif  // PARTITION_ALLOC_SAFETY_CHECKS_H_
