// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Scheduler-loop Quarantine is a quarantine pool behind PartitionAlloc with
// Advanced Checks and `SANITIZED_OBJECT()`.
// Both requests to prevent `free()`d allocation getting released to free-list,
// by passing `FreeFlags::kSchedulerLoopQuarantine` at time of `free()`.
// This will keep these allocations in Scheduler-Loop Quarantine for while.
// TODO(crbug.com/329027914): In addition to the threshold-based purging in
// Scheduler-Loop Quarantine, implement smarter purging strategy to detect
// "empty stack".
//
// - Built on PartitionAlloc: only supports allocations in a known root
// - As fast as PA: SLQ just defers `Free()` handling and may benefit from
// thread
//   cache etc.
// - Thread-safe
// - No allocation time information: triggered on `Free()`
// - Don't use quarantined objects' payload - available for zapping
// - Don't allocate heap memory.
// - Flexible to support several applications
//
// There is one `SchedulerLoopQuarantineRoot` for every `PartitionRoot`,
// and keeps track of size of quarantined allocations etc.
// `SchedulerLoopQuarantineBranch` provides an actual quarantine request
// interface. It belongs to a `SchedulerLoopQuarantineRoot` and there can be
// multiple instances (e.g. one per thread). By having one branch per thread, it
// requires no lock for faster quarantine.
// ┌────────────────────────────┐
// │PartitionRoot               │
// └┬───────────────────────────┘
// ┌▽────────────────────────┐
// │Quarantine Root          │
// └┬───────────┬───────────┬┘
// ┌▽─────────┐┌▽─────────┐┌▽─────────┐
// │Branch 1  ││Branch 2  ││Branch 3  │
// └──────────┘└──────────┘└──────────┘

#ifndef PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_IMPL_H_
#define PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_IMPL_H_

#include "partition_alloc/bucket_lookup.h"
#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/partition_alloc_base/component_export.h"
#include "partition_alloc/partition_alloc_base/export_template.h"
#include "partition_alloc/partition_alloc_base/threading/platform_thread.h"
#include "partition_alloc/partition_alloc_constants.h"
#include "partition_alloc/partition_alloc_forward.h"
#include "partition_alloc/partition_lock.h"
#include "partition_alloc/partition_stats.h"
#include "partition_alloc/scheduler_loop_quarantine.h"
#include "partition_alloc/slot_start.h"

namespace partition_alloc::internal {

class ThreadCache;
enum class CacheFillPolicy;
template <QuarantineTarget target>
class LazyBatchFreeQueue;

struct PartitionAllocQuarantineTraits {
  static constexpr bool kEnablePartitionRootChecks = true;
  static constexpr size_t kNumExclusions = kNumPartitions;

  typedef PartitionRoot Allocator;
  typedef ThreadCache AllocatorThreadCache;
  typedef CacheFillPolicy CacheFillPolicy;
  typedef base::PlatformThreadId ThreadId;

  template <QuarantineTarget target>
  using BatchFreeQueue = LazyBatchFreeQueue<target>;

  static inline constexpr size_t kBatchFreeQueueSize = 16u;

  struct QuarantineSlot;

  struct QuarantineUnit {
    SlotStart slot_start;
    SlotSpanMetadata* slot_span;
    BucketSizeDetails size_details;

    QuarantineUnit() = default;

    QuarantineUnit(SlotStart slot_start,
                   SlotSpanMetadata* slot_span,
                   BucketSizeDetails size_details)
        : slot_start(slot_start),
          slot_span(slot_span),
          size_details(size_details) {}
    explicit QuarantineUnit(const QuarantineSlot& slot);

    PA_ALWAYS_INLINE size_t slot_size() const {
      return size_details.slot_size();
    }
    PA_ALWAYS_INLINE size_t bucket_index() const {
      return size_details.bucket_index();
    }
    PA_ALWAYS_INLINE void* ToObject() const { return slot_start.ToObject(); }
  };

  struct QuarantineSlot {
    SlotStart slot_start;
    size_t bucket_index;

    QuarantineSlot() = default;

    explicit QuarantineSlot(const QuarantineUnit& unit)
        : slot_start(unit.slot_start),
          bucket_index(unit.size_details.bucket_index()) {}

    PA_ALWAYS_INLINE void* ToObject() const { return slot_start.ToObject(); }
  };

  struct AllocatorInterface {
    template <bool thread_bound>
    PA_NOINLINE static void Free(Allocator* allocator,
                                 QuarantineUnit unit,
                                 AllocatorThreadCache* tcache);
    PA_ALWAYS_INLINE static void Zap(Allocator* allocator,
                                     QuarantineUnit unit,
                                     size_t zap_max);
    PA_ALWAYS_INLINE static bool CompareSlotWithObject(QuarantineSlot slot,
                                                       const void* object);
    PA_ALWAYS_INLINE static ThreadId GetThreadId(Allocator* allocator,
                                                 AllocatorThreadCache* tcache);

#if !PA_BUILDFLAG(IS_POSIX)
    PA_COMPONENT_EXPORT(PARTITION_ALLOC) static ThreadId CurrentThreadId();
#endif

    template <bool thread_bound, QuarantineTarget quarantine_target>
    PA_ALWAYS_INLINE static SchedulerLoopQuarantineBranch<
        thread_bound,
        quarantine_target,
        PartitionAllocQuarantineTraits>* GetBranch();

    template <bool thread_bound,
              QuarantineTarget quarantine_target,
              CacheFillPolicy fill_policy,
              typename QueueType>
    PA_ALWAYS_INLINE static void ReleaseDequarantinedSlot(
        Allocator* root,
        QuarantineUnit unit,
        QueueType& queue,
        AllocatorThreadCache* tcache);

    PA_ALWAYS_INLINE static bool IsValidThreadCache(
        Allocator* allocator,
        AllocatorThreadCache* tcache);
  };
};

using SanitizedObjectSchedulerLoopQuarantineBranch =
    SchedulerLoopQuarantineBranch<false,
                                  QuarantineTarget::kSanitizedObjects,
                                  PartitionAllocQuarantineTraits>;
using GlobalSchedulerLoopQuarantineBranch =
    SchedulerLoopQuarantineBranch<false,
                                  QuarantineTarget::kMiracleObjects,
                                  PartitionAllocQuarantineTraits>;
using ThreadBoundSchedulerLoopQuarantineBranch =
    SchedulerLoopQuarantineBranch<true,
                                  QuarantineTarget::kMiracleObjects,
                                  PartitionAllocQuarantineTraits>;

extern template class PA_EXPORT_TEMPLATE_DECLARE(
    PA_COMPONENT_EXPORT(PARTITION_ALLOC))
    SchedulerLoopQuarantineBranch<false,
                                  QuarantineTarget::kMiracleObjects,
                                  PartitionAllocQuarantineTraits>;
extern template class PA_EXPORT_TEMPLATE_DECLARE(
    PA_COMPONENT_EXPORT(PARTITION_ALLOC))
    SchedulerLoopQuarantineBranch<false,
                                  QuarantineTarget::kSanitizedObjects,
                                  PartitionAllocQuarantineTraits>;
extern template class PA_EXPORT_TEMPLATE_DECLARE(
    PA_COMPONENT_EXPORT(PARTITION_ALLOC))
    SchedulerLoopQuarantineBranch<true,
                                  QuarantineTarget::kMiracleObjects,
                                  PartitionAllocQuarantineTraits>;

}  // namespace partition_alloc::internal

#endif  // PARTITION_ALLOC_SCHEDULER_LOOP_QUARANTINE_IMPL_H_
