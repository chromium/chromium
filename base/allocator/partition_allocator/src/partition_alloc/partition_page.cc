// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>

#include "partition_alloc/address_pool_manager.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/internal/partition_page_internal.h"
#include "partition_alloc/internal/partition_root_internal.h"
#include "partition_alloc/page_allocator.h"
#include "partition_alloc/page_allocator_constants.h"
#include "partition_alloc/partition_address_space.h"
#include "partition_alloc/partition_alloc_base/bits.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/cxx_wrapper/algorithm.h"
#include "partition_alloc/partition_alloc_base/numerics/safe_conversions.h"
#include "partition_alloc/partition_alloc_base/thread_annotations.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_constants.h"
#include "partition_alloc/partition_alloc_forward.h"
#include "partition_alloc/partition_alloc_public_constants.h"
#include "partition_alloc/partition_direct_map_extent.h"
#include "partition_alloc/partition_freelist_entry.h"
#include "partition_alloc/reservation_offset_table.h"
#include "partition_alloc/slot_start.h"
#include "partition_alloc/tagging.h"

namespace partition_alloc::internal {

namespace {

void UnmapNow(uintptr_t reservation_start,
              size_t reservation_size,
              PartitionRoot* root);

PA_ALWAYS_INLINE void PartitionDirectUnmap(SlotSpanMetadata* slot_span,
                                           PartitionRoot* root)
    PA_EXCLUSIVE_LOCKS_REQUIRED(PartitionRootLock(root)) {
  PA_DCHECK(PartitionRoot::FromSlotSpanMetadata(slot_span) == root);
  PartitionRootLock(root).AssertAcquired();
  auto* extent = PartitionDirectMapExtent::FromSlotSpanMetadata(slot_span);

  // Maintain the doubly-linked list of all direct mappings.
  if (extent->prev_extent) {
    PA_DCHECK(extent->prev_extent->next_extent == extent);
    extent->prev_extent->next_extent = extent->next_extent;
  } else {
    root->direct_map_list_ = extent->next_extent;
  }
  if (extent->next_extent) {
    PA_DCHECK(extent->next_extent->prev_extent == extent);
    extent->next_extent->prev_extent = extent->prev_extent;
  }

  // The actual decommit is deferred below after releasing the lock.
  root->DecreaseCommittedPages(slot_span->bucket->slot_size);

  size_t reservation_size = extent->reservation_size;
  PA_DCHECK(!(reservation_size & DirectMapAllocationGranularityOffsetMask()));
  PA_DCHECK(root->total_size_of_direct_mapped_pages_ >= reservation_size);
  root->total_size_of_direct_mapped_pages_ -= reservation_size;

  uintptr_t reservation_start =
      SlotSpanMetadata::ToSlotSpanStart(slot_span, root).value();
  // The mapping may start at an unspecified location within a super page, but
  // we always reserve memory aligned to super page size.
  reservation_start = base::bits::AlignDown(reservation_start, kSuperPageSize);

  // All the metadata have been updated above, in particular the mapping has
  // been unlinked. We can safely release the memory outside the lock, which is
  // important as decommitting memory can be expensive.
  //
  // This can create a fake "address space exhaustion" OOM, in the case where
  // e.g. a large allocation is freed on a thread, and another large one is made
  // from another *before* UnmapNow() has finished running. In this case the
  // second one may not find enough space in the pool, and fail. This is
  // expected to be very rare though, and likely preferable to holding the lock
  // while releasing the address space.
  {
    ScopedUnlockGuard unlock{PartitionRootLock(root)};
    ScopedSyscallTimer timer{root};
    UnmapNow(reservation_start, reservation_size, root);
  }
  PartitionRootLock(root).AssertAcquired();
}

}  // namespace

PA_ALWAYS_INLINE void SlotSpanMetadata::RegisterEmpty(PartitionRoot* root) {
  PA_DCHECK(is_empty());
  PA_DCHECK(PartitionRoot::FromSlotSpanMetadata(this) == root);
  PartitionRootLock(root).AssertAcquired();

  root->empty_slot_spans_dirty_bytes_ +=
      base::bits::AlignUp(GetProvisionedSize(), SystemPageSize());

  ToSuperPageExtent()->DecrementNumberOfNonemptySlotSpans();

  // If the slot span is already registered as empty, don't do anything. This
  // prevents continually reusing a slot span from decommitting a bunch of other
  // slot spans.
  if (in_empty_cache_) {
    return;
  }

  PA_DCHECK(root->global_empty_slot_span_ring_index_ <
            root->global_empty_slot_span_ring_size_);
  int16_t current_index = root->global_empty_slot_span_ring_index_;
  SlotSpanMetadata* slot_span_to_decommit =
      PA_UNSAFE_TODO(root->global_empty_slot_span_ring_[current_index]);
  // The slot span might well have been re-activated, filled up, etc. before we
  // get around to looking at it here.
  if (slot_span_to_decommit) {
    slot_span_to_decommit->DecommitIfPossible(root);
  }

  // There should not be a slot span in the buffer at the position this is
  // going into.
  PA_UNSAFE_TODO(PA_DCHECK(!root->global_empty_slot_span_ring_[current_index]));

  // We put the empty slot span on our global list of "slot spans that were once
  // empty", thus providing it a bit of breathing room to get re-used before we
  // really free it. This reduces the number of system calls. Otherwise any
  // free() from a single-slot slot span would lead to a syscall, for instance.
  PA_UNSAFE_TODO(root->global_empty_slot_span_ring_[current_index]) = this;
  empty_cache_index_ = current_index;
  in_empty_cache_ = 1;
  ++current_index;
  if (current_index == root->global_empty_slot_span_ring_size_) {
    current_index = 0;
  }
  PA_DCHECK(current_index <
            base::checked_cast<int16_t>(internal::kMaxEmptySlotSpanRingSize));
  root->global_empty_slot_span_ring_index_ = current_index;

  // Avoid wasting too much memory on empty slot spans. Note that we only divide
  // by powers of two, since division can be very slow, and this path is taken
  // for every single-slot slot span deallocation.
  //
  // Empty slot spans are also all decommitted with MemoryReclaimer, but it may
  // never run, be delayed arbitrarily, and/or miss large memory spikes.
  size_t max_empty_dirty_bytes =
      root->total_size_of_committed_pages_.load(std::memory_order_relaxed) >>
      root->max_empty_slot_spans_dirty_bytes_shift_;
  if (root->empty_slot_spans_dirty_bytes_ > max_empty_dirty_bytes) {
    root->ShrinkEmptySlotSpansRing(std::min(
        root->empty_slot_spans_dirty_bytes_ / 2, max_empty_dirty_bytes));
  }
}
// static
const SlotSpanMetadata SlotSpanMetadata::sentinel_slot_span_;

// static
const SlotSpanMetadata* SlotSpanMetadata::get_sentinel_slot_span() {
  return &sentinel_slot_span_;
}

// static
SlotSpanMetadata* SlotSpanMetadata::get_sentinel_slot_span_non_const() {
  return const_cast<SlotSpanMetadata*>(&sentinel_slot_span_);
}

SlotSpanMetadata::SlotSpanMetadata(PartitionBucket* bucket)
    : bucket(bucket),
      num_allocated_slots(0u),
      num_unprovisioned_slots(0u),
      marked_full(0u),
      freelist_is_sorted_(1u),
      in_empty_cache_(0u),
      empty_cache_index_(0u),
      can_store_raw_size_(bucket->CanStoreRawSize()) {}

void SlotSpanMetadata::FreeSlowPath(size_t number_of_freed,
                                    PartitionRoot* root) {
  DCheckRootLockIsAcquired(root);
  PA_DCHECK(PartitionRoot::FromSlotSpanMetadata(this) == root);
  PA_DCHECK(this != get_sentinel_slot_span());

  // The caller has already modified |num_allocated_slots|. It is a
  // responsibility of this function to react to it, and update the state. We
  // can get here only if the slot span is marked full and/or is now empty. Both
  // are possible at the same time, which can happen when the caller lowered
  // |num_allocated_slots| from "all" to 0 (common for single-slot spans). First
  // execute the "is marked full" path, as it sets up |active_slot_spans_head|
  // in a way later needed for the "is empty" path.
  if (marked_full) {
    // Direct map slot spans aren't added to any lists, hence never marked full.
    PA_DCHECK(!bucket->is_direct_mapped());
    // Double check that the slot span was full.
    PA_DCHECK(num_allocated_slots ==
              bucket->get_slots_per_span() - number_of_freed);
    marked_full = 0;
    // Fully used slot span became partially used. It must be put back on the
    // non-full list. Also make it the current slot span to increase the
    // chances of it being filled up again. The old current slot span will be
    // the next slot span.
    PA_DCHECK(!next_slot_span);
    if (bucket->active_slot_spans_head != get_sentinel_slot_span()) [[likely]] {
      next_slot_span = bucket->active_slot_spans_head;
    }
    bucket->active_slot_spans_head = this;
    PA_CHECK(bucket->num_full_slot_spans);  // Underflow.
    --bucket->num_full_slot_spans;
  }

  if (num_allocated_slots == 0) [[likely]] {
    // Slot span became fully unused.
    if (bucket->is_direct_mapped()) [[unlikely]] {
      PartitionDirectUnmap(this, root);
      return;
    }

#if PA_BUILDFLAG(DCHECKS_ARE_ON)
    freelist_head->CheckFreeList(bucket->slot_size);
#endif  // PA_BUILDFLAG(DCHECKS_ARE_ON)

    // If it's the current active slot span, change it. We bounce the slot span
    // to the empty list as a force towards defragmentation.
    if (this == bucket->active_slot_spans_head) [[likely]] {
      bucket->SetNewActiveSlotSpan(root);
    }
    PA_DCHECK(bucket->active_slot_spans_head != this);

    if (CanStoreRawSize()) {
      SetRawSize(0, root);
    }

    RegisterEmpty(root);
  }
}

void SlotSpanMetadata::Decommit(PartitionRoot* root) {
  PartitionRootLock(root).AssertAcquired();
  PA_DCHECK(PartitionRoot::FromSlotSpanMetadata(this) == root);
  PA_DCHECK(is_empty());
  PA_DCHECK(!bucket->is_direct_mapped());
  SlotSpanStart slot_span_start = SlotSpanMetadata::ToSlotSpanStart(this, root);
  // If lazy commit is enabled, only provisioned slots are committed.
  size_t dirty_size =
      base::bits::AlignUp(GetProvisionedSize(), SystemPageSize());
  size_t size_to_decommit =
      kUseLazyCommit ? dirty_size : bucket->SlotSpanCommittedSize(root);

  PA_DCHECK(root->empty_slot_spans_dirty_bytes_ >= dirty_size);
  root->empty_slot_spans_dirty_bytes_ -= dirty_size;

  // Not decommitted slot span must've had at least 1 allocation.
  PA_DCHECK(size_to_decommit > 0);
  root->DecommitSystemPagesForData(
      slot_span_start.value(), size_to_decommit,
      PageAccessibilityDisposition::kAllowKeepForPerf);

  // We actually leave the decommitted slot span in the active list. We'll sweep
  // it on to the decommitted list when we next walk the active list.
  // Pulling this trick enables us to use a singly-linked list for all
  // cases, which is critical in keeping the slot span metadata structure down
  // to 32 bytes in size.
  SetFreelistHead(nullptr, root);
  num_unprovisioned_slots = 0;
  PA_DCHECK(is_decommitted());
  PA_DCHECK(bucket);
}

void SlotSpanMetadata::DecommitIfPossible(PartitionRoot* root) {
  PartitionRootLock(root).AssertAcquired();
  PA_DCHECK(PartitionRoot::FromSlotSpanMetadata(this) == root);
  PA_DCHECK(in_empty_cache_);
  PA_DCHECK(empty_cache_index_ < kMaxEmptySlotSpanRingSize);
  PA_UNSAFE_TODO(PA_DCHECK(
      this == root->global_empty_slot_span_ring_[empty_cache_index_]));
  in_empty_cache_ = 0;
  if (is_empty()) {
    Decommit(root);
  }
  PA_UNSAFE_TODO(root->global_empty_slot_span_ring_[empty_cache_index_]) =
      nullptr;
}

void SlotSpanMetadata::SortFreelist(PartitionRoot* root) {
  PartitionRootLock(root).AssertAcquired();
  PA_DCHECK(PartitionRoot::FromSlotSpanMetadata(this) == root);
  std::bitset<kMaxSlotsPerSlotSpan> free_slots;
  SlotSpanStart slot_span_start = ToSlotSpanStart(this, root);

  size_t num_provisioned_slots =
      bucket->get_slots_per_span() - num_unprovisioned_slots;
  PA_CHECK(num_provisioned_slots <= kMaxSlotsPerSlotSpan);

  size_t num_free_slots = 0;
  size_t slot_size = bucket->slot_size;

  for (FreelistEntry* head = freelist_head; head;
       head = head->GetNext(slot_size)) {
    ++num_free_slots;
    size_t offset_in_slot_span =
        slot_span_start.offset(SlotStart::Unchecked(head).Untag().value());
    size_t slot_number = bucket->GetSlotNumber(offset_in_slot_span);
    PA_DCHECK(slot_number < num_provisioned_slots);
    free_slots[slot_number] = true;
  }
  PA_DCHECK(num_free_slots == GetFreelistLength());

  // Empty or single-element list is always sorted.
  if (num_free_slots > 1) {
    FreelistEntry* back = nullptr;
    FreelistEntry* head = nullptr;

    for (size_t slot_number = 0; slot_number < num_provisioned_slots;
         slot_number++) {
      if (free_slots[slot_number]) {
        UntaggedSlotStart slot_start =
            slot_span_start.GetNthSlotStart(slot_number, slot_size);
        auto* entry = FreelistEntry::EmplaceAndInitNull(slot_start);
        if (!head) {
          head = entry;
        } else {
          back->SetNext(entry);
        }

        back = entry;
      }
    }
    SetFreelistHead(head, root);
  }

  freelist_is_sorted_ = true;
}

namespace {

void UnmapNow(uintptr_t reservation_start,
              size_t reservation_size,
              PartitionRoot* root) {
  PA_DCHECK(reservation_start && reservation_size > 0);
  pool_handle pool = root->ChoosePool();

#if PA_BUILDFLAG(DCHECKS_ARE_ON)
  const auto reservation_start_addr =
      tagging::UntaggedAddr::FromUntaggedValue(reservation_start);
  // When ENABLE_BACKUP_REF_PTR_SUPPORT is off, BRP pool isn't used.
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  if (pool == kBRPPoolHandle) {
    // In 32-bit mode, the beginning of a reservation may be excluded from the
    // BRP pool, so shift the pointer. Other pools don't have this logic.
#if PA_BUILDFLAG(HAS_64_BIT_POINTERS)
    PA_DCHECK(IsManagedByPartitionAllocBRPPool(reservation_start_addr));
#else
    PA_DCHECK(IsManagedByPartitionAllocBRPPool(
        reservation_start_addr +
        AddressPoolManagerBitmap::kBytesPer1BitOfBRPPoolBitmap *
            AddressPoolManagerBitmap::kGuardOffsetOfBRPPoolBitmap));
#endif  // PA_BUILDFLAG(HAS_64_BIT_POINTERS)

  } else
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  {
    const bool received_expected_pool_handle =
        pool == kRegularPoolHandle
#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
        || pool == kThreadIsolatedPoolHandle
#endif
#if PA_BUILDFLAG(HAS_64_BIT_POINTERS)
        || (pool == kConfigurablePoolHandle && IsConfigurablePoolAvailable())
#endif
        ;
    PA_DCHECK(received_expected_pool_handle);

    // Non-BRP pools don't need adjustment that BRP needs in 32-bit mode.
#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
    PA_DCHECK(
        IsManagedByPartitionAllocThreadIsolatedPool(reservation_start_addr) ||
        IsManagedByPartitionAllocRegularPool(reservation_start_addr) ||
        IsManagedByPartitionAllocConfigurablePool(reservation_start_addr));
#else
    PA_DCHECK(
        IsManagedByPartitionAllocRegularPool(reservation_start_addr) ||
        IsManagedByPartitionAllocConfigurablePool(reservation_start_addr));
#endif
  }
#endif  // PA_BUILDFLAG(DCHECKS_ARE_ON)

  // Reset the offset table entries first, before decommitting metadata.
  // This ensures that concurrent callers of MallocZoneSize (on macOS) that
  // check IsManagedByNormalBucketsOrDirectMap() will see "not allocated"
  // before the metadata pages become inaccessible, avoiding SIGBUS.
  root->GetReservationOffsetTable().SetNotAllocatedTag(reservation_start,
                                                       reservation_size);

#if PA_CONFIG(MOVE_METADATA_OUT_OF_GIGACAGE)
  // Decommit metadata area inside metadata cage to avoid DCHECK() failure
  // at next allocation. This must be done before
  // `UnreserveAndDecommit(reservation_start, reservation_size)`.
  if (root->MetadataOffset() & kSuperPageBaseMask) {
    uintptr_t metadata_start = PartitionSuperPageToMetadataPage(
        reservation_start, root->MetadataOffset());
    DecommitAndZeroSystemPages(metadata_start, SystemPageSize(),
                               PageTag::kPartitionAlloc);
  }
#endif  // PA_CONFIG(MOVE_METADATA_OUT_OF_GIGACAGE)

#if !PA_BUILDFLAG(HAS_64_BIT_POINTERS)
  AddressPoolManager::GetInstance().MarkUnused(pool, reservation_start,
                                               reservation_size);
#endif

  // After resetting the table entries, unreserve and decommit the memory.
  AddressPoolManager::GetInstance().UnreserveAndDecommit(
      pool, reservation_start, reservation_size);
}

}  // namespace

}  // namespace partition_alloc::internal
