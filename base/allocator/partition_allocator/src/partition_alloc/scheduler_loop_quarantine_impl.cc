// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
#include "partition_alloc/scheduler_loop_quarantine_impl.h"
// clang-format on

#include <algorithm>
#include <atomic>
#include <optional>

#include "partition_alloc/buildflags.h"
#include "partition_alloc/internal/partition_root_internal.h"
#include "partition_alloc/internal/thread_cache_internal.h"
#include "partition_alloc/internal_allocator.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/threading/platform_thread.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_public_constants.h"
#include "partition_alloc/partition_page.h"
#include "partition_alloc/scheduler_loop_quarantine_support.h"
#include "partition_alloc/slot_start.h"

namespace partition_alloc::internal {

// Utility class to process batched-free operation.
template <QuarantineTarget quarantine_target>
class BatchFreeQueue {
 public:
  constexpr static size_t kQueueSize =
      PartitionAllocQuarantineTraits::kBatchFreeQueueSize;

  PA_ALWAYS_INLINE explicit BatchFreeQueue(PartitionRoot* root) : root_(root) {}
  PA_ALWAYS_INLINE ~BatchFreeQueue() {
    if (size_) {
      Purge();
    }
  }

  PA_ALWAYS_INLINE void Queue(SlotStart slot_start) {
    auto* slot_span =
        SlotSpanMetadata::FromSlotStart(slot_start.StripTag(), root_);

    // Direct-mapped deallocation releases then re-acquires the lock. The caller
    // may not expect that, but we never call this function on direct-mapped
    // allocations.
    PA_DCHECK(!root_->IsDirectMapped(slot_span));

    Entry& entry = queue_[size_];
    ++size_;

    entry = {
        .slot_start = slot_start,
        .slot_span = slot_span,
    };

    if (size_ == kQueueSize) [[unlikely]] {
      Purge();
    }
  }

  PA_NOINLINE void Purge();

 private:
  struct Entry {
    SlotStart slot_start;
    SlotSpanMetadata* slot_span;
  };

  PartitionRoot* const root_;
  size_t size_ = 0;

  std::array<Entry, kQueueSize> queue_;
};

template <>
PA_NOINLINE void BatchFreeQueue<QuarantineTarget::kMiracleObjects>::Purge() {
  if (!size_) {
    return;
  }

  for (size_t i = 0; i < size_; ++i) {
    Entry& entry = queue_[i];

    // Make sure that we fault *before* locking. See
    // `PartitionRoot::RawFree` for detailed performance reasons.
    auto* object = entry.slot_start.template ToObject<volatile uintptr_t>();
    *object = 0;

    // Also we are going to write into |*slot_span|.
    PA_PREFETCH_FOR_WRITE(entry.slot_span);
  }

  internal::ScopedGuard guard(internal::PartitionRootLock(root_));
  do {
    --size_;
    Entry& entry = queue_[size_];
    root_->RawFreeLocked(entry.slot_start, entry.slot_span);
  } while (size_);
}

template <>
PA_NOINLINE void BatchFreeQueue<QuarantineTarget::kSanitizedObjects>::Purge() {
  if (!size_) {
    return;
  }

  // TODO(crbug.com/501113274): This is a short-term fix to make dequarantined
  // sanitized objects quarantined as miracle objects.
  do {
    --size_;
    Entry& entry = queue_[size_];

    auto size_details = root_->SlotSpanToBucketSizeDetails(entry.slot_span);
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
    if (root_->brp_enabled()) {
      auto* metadata =
          InSlotMetadataPointer(entry.slot_start, size_details.slot_size());
      if (metadata->IsAlive()) {
        // Since `FreeNoHooksImmediateInternal()` checks double-free, see if
        // the object is still alive.
        root_->FreeNoHooksImmediateInternal<
            FreeFlags::kSchedulerLoopQuarantine | FreeFlags::kNoHooks>(
            entry.slot_start, entry.slot_span, size_details);
      } else {
        // We will check whether the object's refcount is equal to zero or not.
        // If the refcount is equal to zero, provide the object for miracle
        // object's SchedulerLoopQuarantineBranch.
        if (metadata->HasNonZeroRefs()) {
          // Set quarantine request bit. `FreeAfterBrpQuarantine()` will
          // invoke miracle object's `SchedulerLoopQuarantine` for the object.
          metadata->SetQuarantineRequest();
        } else {
          // Directly invoke miracle object's `SchedulerLoopQuarantine` here.
          root_->SchedulerLoopQuarantine(entry.slot_start, entry.slot_span,
                                         size_details);
        }
      }
    } else {
      // `metadata` is not available. Invoke miracle object's quarantine here.
      root_->SchedulerLoopQuarantine(entry.slot_start, entry.slot_span,
                                     size_details);
    }
#else
    root_->SchedulerLoopQuarantine(entry.slot_start, entry.slot_span,
                                   size_details);
#endif
  } while (size_);
}

// Wraps a `BatchFreeQueue` and constructs it on first use, as constructing it
// zero-initializes its storage. It is only needed for the entries that the
// thread cache doesn't take: all entries of a global branch, and entries larger
// than the thread cache's size limit for a thread-bound branch.
template <QuarantineTarget quarantine_target>
class LazyBatchFreeQueue {
 public:
  PA_ALWAYS_INLINE explicit LazyBatchFreeQueue(PartitionRoot* root)
      : root_(root) {}

  PA_ALWAYS_INLINE void Queue(SlotStart slot_start) {
    BatchFreeQueue<quarantine_target>& queue =
        queue_.has_value() ? *queue_ : EmplaceSlow();
    queue.Queue(slot_start);
  }

  PA_NOINLINE void QueueSlow(SlotStart slot_start) { Queue(slot_start); }

 private:
  PA_NOINLINE BatchFreeQueue<quarantine_target>& EmplaceSlow() {
    return queue_.emplace(root_);
  }

  PartitionRoot* const root_;
  std::optional<BatchFreeQueue<quarantine_target>> queue_;
};

PA_ALWAYS_INLINE PartitionAllocQuarantineTraits::QuarantineUnit::QuarantineUnit(
    const PartitionAllocQuarantineTraits::QuarantineSlot& slot)
    : slot_start(slot.slot_start),
      slot_span(nullptr),
      size_details(slot.bucket_index,
                   BucketIndexLookup::GetBucketSize(slot.bucket_index)) {}

template <bool thread_bound>
PA_NOINLINE void PartitionAllocQuarantineTraits::AllocatorInterface::Free(
    PartitionAllocQuarantineTraits::Allocator* allocator,
    PartitionAllocQuarantineTraits::QuarantineUnit unit,
    PartitionAllocQuarantineTraits::AllocatorThreadCache* tcache) {
  if constexpr (thread_bound) {
    allocator->RawFreeWithThreadCache(
        unit.slot_start, unit.size_details, unit.slot_span, tcache,
        ThreadCache::LoadActiveBucketCount(tcache));
  } else {
    allocator->RawFreeWithThreadCache(unit.slot_start, unit.size_details,
                                      unit.slot_span);
  }
}

PA_ALWAYS_INLINE void PartitionAllocQuarantineTraits::AllocatorInterface::Zap(
    PartitionAllocQuarantineTraits::Allocator* allocator,
    QuarantineUnit unit,
    size_t zap_max) {
  internal::SecureMemset(
      unit.ToObject(), internal::kFreedByte,
      std::min(allocator->GetSlotUsableSize(unit.size_details, unit.slot_span),
               zap_max));
}

PA_ALWAYS_INLINE bool
PartitionAllocQuarantineTraits::AllocatorInterface::CompareSlotWithObject(
    QuarantineSlot slot,
    const void* object) {
  return SlotStart::Unchecked(object).StripTag() == slot.slot_start.StripTag();
}

PA_ALWAYS_INLINE PartitionAllocQuarantineTraits::ThreadId
PartitionAllocQuarantineTraits::AllocatorInterface::GetThreadId(
    PartitionAllocQuarantineTraits::Allocator* allocator,
    AllocatorThreadCache* tcache) {
  return tcache ? tcache->thread_id() : base::kInvalidThreadId;
}

#if !PA_BUILDFLAG(IS_POSIX)
// static
PartitionAllocQuarantineTraits::ThreadId
PartitionAllocQuarantineTraits::AllocatorInterface::CurrentThreadId() {
  return base::PlatformThread::CurrentId();
}
#endif

// Releases a single dequarantined slot for `PurgeInternal()`: into the thread
// cache if it takes it, otherwise batched in `queue`.
//
// `tcache` is the cache owning this branch, and is null unless `thread_bound`.
template <bool thread_bound,
          QuarantineTarget quarantine_target,
          PartitionAllocQuarantineTraits::CacheFillPolicy fill_policy,
          typename QueueType>
PA_ALWAYS_INLINE void
PartitionAllocQuarantineTraits::AllocatorInterface::ReleaseDequarantinedSlot(
    PartitionAllocQuarantineTraits::Allocator* root,
    PartitionAllocQuarantineTraits::QuarantineUnit unit,
    QueueType& queue,
    PartitionAllocQuarantineTraits::AllocatorThreadCache* tcache) {
  SlotStart slot_start = unit.slot_start;
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  slot_start = root->RetagSlotIfNeeded(slot_start, unit.slot_size());
#endif
  if constexpr (!thread_bound) {
    // Assuming that ThreadCache is not available as this is not thread-bound.
    // Going to `RawFree()` directly.
    queue.Queue(slot_start);
    return;
  } else {
    // `Quarantine()` already zapped the slot with `kFreedByte` (`0xcd`), so
    // poisoning the first cacheline again with `0xbadbad00` when inserting
    // into the `ThreadCache` freelist is redundant.
    std::optional<size_t> slot_size_opt =
        tcache->MaybePutInCache<fill_policy, /*poison=*/false>(
            slot_start, unit.bucket_index());

    if (slot_size_opt.has_value()) [[likely]] {
      PA_DCHECK(slot_size_opt.value() == unit.slot_size());
      // This is a fast path, avoid calling GetSlotUsableSize() in Release
      // builds as it is costlier. Copy its small bucket path instead.
      const size_t usable_size =
          root->AdjustSizeForExtrasSubtract(slot_size_opt.value());

#if PA_BUILDFLAG(DCHECKS_ARE_ON)
      auto* slot_span =
          SlotSpanMetadata::FromSlotStart(slot_start.StripTag(), root);
      PA_DCHECK(!slot_span->CanStoreRawSize());
      PA_DCHECK(usable_size == root->GetSlotUsableSize(slot_span));
#endif
      tcache->RecordDeallocation(usable_size);
      // Now ThreadCache is responsible for freeing the allocation.
      return;
    }

    // ThreadCache refused to take ownership of the allocation, hence we free
    // it.
    const size_t usable_size =
        root->AdjustSizeForExtrasSubtract(unit.slot_size());
    tcache->RecordDeallocation(usable_size);
    if constexpr (fill_policy == CacheFillPolicy::kClearOnOverflow) {
      queue.QueueSlow(slot_start);
    } else {
      queue.Queue(slot_start);
    }
  }
}

PA_ALWAYS_INLINE bool
PartitionAllocQuarantineTraits::AllocatorInterface::IsValidThreadCache(
    Allocator* allocator,
    AllocatorThreadCache* tcache) {
  return ThreadCache::IsValid(allocator->GetThreadCache()) &&
         allocator->GetThreadCache() == tcache;
}

template <bool thread_bound, QuarantineTarget quarantine_target>
PA_ALWAYS_INLINE SchedulerLoopQuarantineBranch<thread_bound,
                                               quarantine_target,
                                               PartitionAllocQuarantineTraits>*
PartitionAllocQuarantineTraits::AllocatorInterface::GetBranch() {
  return nullptr;
}

template <>
PA_ALWAYS_INLINE
    SchedulerLoopQuarantineBranch<true,
                                  QuarantineTarget::kMiracleObjects,
                                  PartitionAllocQuarantineTraits>*
    PartitionAllocQuarantineTraits::AllocatorInterface::
        GetBranch<true, QuarantineTarget::kMiracleObjects>() {
  internal::ThreadCache* tcache =
      internal::ThreadCache::EnsureAndGetForQuarantine();
  if (!internal::ThreadCache::IsValid(tcache)) {
    return nullptr;
  }

  return &tcache->GetSchedulerLoopQuarantineBranch();
}

}  // namespace partition_alloc::internal

// Include the template of SchedulerLoopQuarantine.
#include "partition_alloc/scheduler_loop_quarantine_cc.inc"

namespace partition_alloc::internal {

template class PA_EXPORT_TEMPLATE_DEFINE(PA_COMPONENT_EXPORT(PARTITION_ALLOC))
    SchedulerLoopQuarantineBranch<false,
                                  QuarantineTarget::kMiracleObjects,
                                  PartitionAllocQuarantineTraits>;
template class PA_EXPORT_TEMPLATE_DEFINE(PA_COMPONENT_EXPORT(PARTITION_ALLOC))
    SchedulerLoopQuarantineBranch<false,
                                  QuarantineTarget::kSanitizedObjects,
                                  PartitionAllocQuarantineTraits>;
template class PA_EXPORT_TEMPLATE_DEFINE(PA_COMPONENT_EXPORT(PARTITION_ALLOC))
    SchedulerLoopQuarantineBranch<true,
                                  QuarantineTarget::kMiracleObjects,
                                  PartitionAllocQuarantineTraits>;

}  // namespace partition_alloc::internal
