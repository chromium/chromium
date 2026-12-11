// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PARTITION_ALLOC_INTERNAL_QUARANTINE_COORDINATOR_INTERNAL_H_
#define PARTITION_ALLOC_INTERNAL_QUARANTINE_COORDINATOR_INTERNAL_H_

#include <atomic>
#include <cstddef>

#include "partition_alloc/bucket_lookup.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/in_slot_metadata.h"
#include "partition_alloc/internal/partition_page_internal.h"
#include "partition_alloc/partition_alloc-inl.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_constants.h"
#include "partition_alloc/partition_alloc_hooks.h"
#include "partition_alloc/partition_alloc_public_constants.h"
#include "partition_alloc/partition_root.h"
#include "partition_alloc/scheduler_loop_quarantine_impl.h"
#include "partition_alloc/slot_address_and_size.h"
#include "partition_alloc/slot_start.h"

namespace partition_alloc::internal {

// Centralizes quarantine decisions, reference lifecycle, and quarantined-slot
// memory accounting across PartitionAlloc's memory safety mechanisms
// (BackupRefPtr, MiracleObject / SchedulerLoopQuarantine, SanitizeObject, and
// external quarantines).
//
// All quarantine-accounting counter mutations on `PartitionRoot` flow through
// this class so individual quarantine branches do not directly manipulate
// allocator or BRP bookkeeping.
class QuarantineCoordinator {
 public:
  // Handles quarantine checks, allocator ownership release in `InSlotMetadata`,
  // zapping, and dispatch to internal quarantine branches during `Free()`, or
  // immediately frees the slot if no quarantine claims it.
  template <FreeFlags flags>
  PA_ALWAYS_INLINE static void QuarantineOrFree(PartitionRoot* root,
                                                SlotStart slot_start,
                                                SlotSpanMetadata* slot_span,
                                                BucketSizeDetails size_details);

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  // Releases a `raw_ptr` reference. If this dropped the final remaining
  // reference on an already-freed slot, reclaims the slot and updates
  // centralized quarantine accounting.
  template <bool AllowDangling>
  PA_ALWAYS_INLINE static void ReleaseRawPtrRef(
      SlotAddressAndSize slot_and_size);

  // Test-only entry point to reclaim a freed slot whose `InSlotMetadata`
  // refcount was manually driven to zero in unit tests.
  PA_ALWAYS_INLINE static void OnRefCountZeroForTesting(
      SlotAddressAndSize slot_and_size);
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

 private:
  PA_ALWAYS_INLINE static void FreeSlot(PartitionRoot* root,
                                        SlotStart slot_start,
                                        BucketSizeDetails size_details,
                                        SlotSpanMetadata* slot_span);
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  PA_ALWAYS_INLINE static void OnRefCountZero(SlotAddressAndSize slot_and_size);
  PA_ALWAYS_INLINE static void RecordBrpSlotQuarantined(PartitionRoot* root,
                                                        size_t slot_size_bytes);
  PA_ALWAYS_INLINE static void RecordBrpSlotDequarantined(
      PartitionRoot* root,
      size_t slot_size_bytes);
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
};

// static
PA_ALWAYS_INLINE void QuarantineCoordinator::FreeSlot(
    PartitionRoot* root,
    SlotStart slot_start,
    BucketSizeDetails size_details,
    SlotSpanMetadata* slot_span) {
  // memset() can be really expensive.
#if PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)
  DebugMemset(slot_start.ToObject(), kFreedByte,
              slot_span->GetUtilizedSlotSize());
#endif  // PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)
  root->RawFreeWithThreadCache(slot_start, size_details, slot_span);
}

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
// static
PA_ALWAYS_INLINE void QuarantineCoordinator::RecordBrpSlotQuarantined(
    PartitionRoot* root,
    size_t slot_size_bytes) {
  root->total_size_of_brp_quarantined_bytes.fetch_add(
      slot_size_bytes, std::memory_order_relaxed);
  root->total_count_of_brp_quarantined_slots_.fetch_add(
      1, std::memory_order_relaxed);
  root->cumulative_size_of_brp_quarantined_bytes_.fetch_add(
      slot_size_bytes, std::memory_order_relaxed);
  root->cumulative_count_of_brp_quarantined_slots_.fetch_add(
      1, std::memory_order_relaxed);
}

// static
PA_ALWAYS_INLINE void QuarantineCoordinator::RecordBrpSlotDequarantined(
    PartitionRoot* root,
    size_t slot_size_bytes) {
  root->total_size_of_brp_quarantined_bytes.fetch_sub(
      slot_size_bytes, std::memory_order_relaxed);
  root->total_count_of_brp_quarantined_slots_.fetch_sub(
      1, std::memory_order_relaxed);
}
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

// static
template <FreeFlags flags>
PA_ALWAYS_INLINE void QuarantineCoordinator::QuarantineOrFree(
    PartitionRoot* root,
    SlotStart slot_start,
    SlotSpanMetadata* slot_span,
    BucketSizeDetails size_details) {
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  if (root->brp_enabled()) [[likely]] {
    auto* ref_count =
        InSlotMetadataPointer(slot_start, size_details.slot_size());
    // If there are no more references to the allocation, it can be freed
    // immediately. Otherwise, defer the operation and zap the memory to turn
    // potential use-after-free issues into unexploitable crashes. Zapping must
    // complete before we clear `kMemoryHeldByAllocatorBit` in
    // `ReleaseFromAllocator()`, otherwise another thread may allocate and start
    // using the slot in the middle of zapping.
    bool was_zapped = false;
    if (!ref_count->IsAliveWithNoKnownRefs()) [[unlikely]] {
      was_zapped = true;
      root->QuarantineForBrp(slot_span, slot_start);

      if constexpr (ContainsFlags(flags, FreeFlags::kSchedulerLoopQuarantine)) {
        // This flag is read in `OnRefCountZero()`, which only runs for slots
        // that a raw_ptr still references at this point
        // (`!ref_count->IsAliveWithNoKnownRefs()` above). It must be set before
        // calling `ReleaseFromAllocator()`; once allocator ownership is
        // released, concurrent `raw_ptr` destructors may trigger
        // `OnRefCountZero()` and re-tag or re-allocate the slot immediately.
        ref_count->SetQuarantineRequest();
      }
    }

    if (!ref_count->ReleaseFromAllocator(slot_start.StripTag(), slot_span))
        [[unlikely]] {
      PA_CHECK(was_zapped);
      RecordBrpSlotQuarantined(root, slot_span->GetSlotSizeForBookkeeping());
      return;
    }
  }
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

  if constexpr (ContainsFlags(flags, FreeFlags::kSchedulerLoopQuarantine)) {
#if PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)
    DebugMemset(slot_start.ToObject(), kFreedByte,
                slot_span->GetUtilizedSlotSize());
#endif  // PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)
    root->SchedulerLoopQuarantine(slot_start, slot_span, size_details);
    return;
  } else if constexpr (ContainsFlags(
                           flags,
                           FreeFlags::
                               kSchedulerLoopQuarantineForSanitizedObject)) {
#if PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)
    DebugMemset(slot_start.ToObject(), kFreedByte,
                root->GetSlotUsableSize(size_details, slot_span));
#endif  // PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)
    root->scheduler_loop_quarantine_for_sanitized_object_.Quarantine(
        PartitionAllocQuarantineTraits::QuarantineUnit(slot_start, slot_span,
                                                       size_details));
    return;
  }

  FreeSlot(root, slot_start, size_details, slot_span);
}

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
// static
template <bool AllowDangling>
PA_ALWAYS_INLINE void QuarantineCoordinator::ReleaseRawPtrRef(
    SlotAddressAndSize slot_and_size) {
  auto* metadata = InSlotMetadataPointerLoadingTag(slot_and_size);
  bool ref_count_reached_zero;
  if constexpr (AllowDangling) {
    ref_count_reached_zero = metadata->ReleaseFromUnprotectedPtr();
  } else {
    ref_count_reached_zero = metadata->Release();
  }
  if (ref_count_reached_zero) [[unlikely]] {
    OnRefCountZero(slot_and_size);
  }
}

// static
PA_ALWAYS_INLINE void QuarantineCoordinator::OnRefCountZeroForTesting(
    SlotAddressAndSize slot_and_size) {
  OnRefCountZero(slot_and_size);
}

// static
PA_ALWAYS_INLINE void QuarantineCoordinator::OnRefCountZero(
    SlotAddressAndSize slot_and_size) {
  auto* slot_span = SlotSpanMetadata::FromSlotStart(slot_and_size.slot_start);
  auto* root = PartitionRoot::FromSlotSpanMetadata(slot_span);
  // Currently, InSlotMetadata is allocated when BRP is used.
  PA_CHECK(root->brp_enabled());
  PA_CHECK(slot_and_size.size == slot_span->bucket->slot_size);
  SlotStart tagged_slot_start =
      root->ShouldTagSlotsOfSize(slot_and_size.size)
          ? slot_and_size.slot_start.LoadTagFromMemory()
          : slot_and_size.slot_start.WithoutTag();
  InSlotMetadata* metadata =
      InSlotMetadataPointer(tagged_slot_start, slot_and_size.size);
  PA_CHECK(!metadata->IsAlive() && !metadata->HasNonZeroRefs());

  // Iterating over the entire slot can be really expensive.
#if PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)
  auto hook = PartitionAllocHooks::GetQuarantineOverrideHook();
  // If we have a hook the object segment is not necessarily filled
  // with |kQuarantinedByte|.
  if (!hook) [[likely]] {
    unsigned char* object = tagged_slot_start.ToObject();
    for (size_t i = 0; i < root->GetSlotUsableSize(slot_span); ++i) {
      PA_UNSAFE_TODO(PA_DCHECK(object[i] == kQuarantinedByte));
    }
  }
#endif  // PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)

  RecordBrpSlotDequarantined(root, slot_span->GetSlotSizeForBookkeeping());

  auto size_details =
      BucketSizeDetails(PartitionRoot::SizeToBucketIndex(
                            slot_and_size.size, root->GetBucketDistribution()),
                        slot_and_size.size);

  // `FreeFlags::kSchedulerLoopQuarantine` was used for the original `Free()`
  // call. Send the allocation to yet another quarantine.
  if (metadata->PopQuarantineRequest()) {
#if PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)
    DebugMemset(tagged_slot_start.ToObject(), kFreedByte,
                slot_span->GetUtilizedSlotSize());
#endif  // PA_BUILDFLAG(EXPENSIVE_DCHECKS_ARE_ON)
    root->SchedulerLoopQuarantine(tagged_slot_start, slot_span, size_details);
  } else {
    FreeSlot(root, tagged_slot_start, size_details, slot_span);
  }
}
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

}  // namespace partition_alloc::internal

#endif  // PARTITION_ALLOC_INTERNAL_QUARANTINE_COORDINATOR_INTERNAL_H_
