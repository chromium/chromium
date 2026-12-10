// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PARTITION_ALLOC_IN_SLOT_METADATA_H_
#define PARTITION_ALLOC_IN_SLOT_METADATA_H_

#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/dangling_raw_ptr_checks.h"
#include "partition_alloc/partition_alloc_base/bits.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/component_export.h"
#include "partition_alloc/partition_alloc_base/immediate_crash.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_config.h"
#include "partition_alloc/partition_alloc_forward.h"
#include "partition_alloc/partition_alloc_public_constants.h"
#include "partition_alloc/slot_address_and_size.h"
#include "partition_alloc/slot_start.h"
#include "partition_alloc/tagging.h"

#if PA_BUILDFLAG(IS_APPLE)
#include "partition_alloc/partition_alloc_base/bits.h"
#endif

namespace partition_alloc::internal {

// Aligns up (on 8B boundary) `in_slot_metadata_size` on Mac as a workaround for
// crash. Workaround was introduced for MacOS 13: https://crbug.com/1378822. But
// it has been enabled by default because MacOS 14 and later seems to need it
// too. https://crbug.com/1457756
// Enabled on iOS as a workaround for a speculative bug in Swift's
// __StringStorage.create https://crbug.com/327804972
//
// Placed outside `PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)`
// intentionally to accommodate usage in contexts also outside
// this gating.
PA_ALWAYS_INLINE constexpr size_t AlignUpInSlotMetadataSizeForApple(
    size_t in_slot_metadata_size) {
#if PA_BUILDFLAG(IS_APPLE)
  return base::bits::AlignUp<size_t>(in_slot_metadata_size, 8);
#else
  return in_slot_metadata_size;
#endif  // PA_BUILDFLAG(IS_APPLE)
}

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

// Utility functions to define a bit field.
template <typename CountType>
static constexpr CountType SafeShift(CountType lhs, int rhs) {
  return rhs >= std::numeric_limits<CountType>::digits ? 0 : lhs << rhs;
}
template <typename CountType>
struct BitField {
  static constexpr CountType None() { return CountType(0); }
  static constexpr CountType Bit(int n_th) {
    return SafeShift<CountType>(1, n_th);
  }
  // Mask with bits between `lo` and `hi` (both inclusive) set.
  static constexpr CountType Mask(int lo, int hi) {
    return (SafeShift<CountType>(1, hi + 1) - 1) &
           ~(SafeShift<CountType>(1, lo) - 1);
  }
};

// Special-purpose atomic bit field class mainly used by RawPtrBackupRefImpl.
// Formerly known as `PartitionRefCount`, but renamed to support usage that is
// unrelated to BRP.
class PA_COMPONENT_EXPORT(PARTITION_ALLOC) InSlotMetadata {
 public:
  // This class holds an atomic 32 bits field: `count_`. It holds 3 values:
  //
  // bits   name                   description
  // -----  ---------------------  ----------------------------------------
  // 0      is_allocated           Whether or not the memory is held by the
  //                               allocator.
  //                               - 1 at construction time.
  //                               - Decreased in ReleaseFromAllocator();
  //                               - We check whether this bit is set in
  //                                 `ReleaseFromAllocator()`, and if not we
  //                                 have a double-free.
  //
  // 1-29   ptr_count              Number of raw_ptr<T>.
  //                               - Increased in Acquire()
  //                               - Decreased in Release()
  //
  // 30     has_smuggled_size      Whether or not the allocation size originally
  //                               requested by caller is available at the end
  //                               of the slot's usable size. This is "smuggled"
  //                               in on allocation. Used by Checked Span: see
  //                               https://crbug.com/484171909.
  //                               N.b. this is distinct from the
  //                               `requested_size_` member, used in a different
  //                               build config.
  //
  // 31     request_quarantine     When set, PA will quarantine the memory in
  //                               Scheduler-Loop quarantine.
  //                               It also extends quarantine duration when
  //                               set after being quarantined.
  //
  // On `PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)` builds, it holds two more
  // entries in total of 64 bits.
  //
  // bits   name                   description
  // -----  ---------------------  ----------------------------------------
  // 0      is_allocated
  // 1-30   ptr_count
  //
  // 31     has_smuggled_size
  // 32     dangling_detected      A dangling raw_ptr<> has been detected.
  // 33     request_quarantine
  //
  // 34-63  unprotected_ptr_count  Number of
  //                               raw_ptr<T, DisableDanglingPtrDetection>
  //                               - Increased in AcquireFromUnprotectedPtr().
  //                               - Decreased in ReleaseFromUnprotectedPtr().
  //
  // The allocation is reclaimed if all of:
  // - |is_allocated|
  // - |ptr_count|
  // - |unprotected_ptr_count|
  // are zero.
  //
  // During ReleaseFromAllocator(), if |ptr_count| is not zero,
  // |dangling_detected| is set and the error is reported via
  // DanglingRawPtrDetected(id). The matching DanglingRawPtrReleased(id) will be
  // called when the last raw_ptr<> is released.
#if !PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
  using CountType = uint32_t;
  static constexpr CountType kMemoryHeldByAllocatorBit =
      BitField<CountType>::Bit(0);
  static constexpr CountType kPtrCountMask = BitField<CountType>::Mask(1, 29);
  // The most significant bit of the refcount is reserved to prevent races with
  // overflow detection.
  static constexpr CountType kMaxPtrCount = BitField<CountType>::Mask(1, 28);
  static constexpr CountType kHasSmuggledSizeBit = BitField<CountType>::Bit(30);
  static constexpr CountType kRequestQuarantineBit =
      BitField<CountType>::Bit(31);
  static constexpr CountType kDanglingRawPtrDetectedBit =
      BitField<CountType>::None();
  static constexpr CountType kUnprotectedPtrCountMask =
      BitField<CountType>::None();
#else   // !PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
  using CountType = uint64_t;
  static constexpr auto kMemoryHeldByAllocatorBit = BitField<CountType>::Bit(0);
  static constexpr auto kPtrCountMask = BitField<CountType>::Mask(1, 30);
  // The most significant bit of the refcount is reserved to prevent races with
  // overflow detection.
  static constexpr auto kMaxPtrCount = BitField<CountType>::Mask(1, 29);
  static constexpr CountType kHasSmuggledSizeBit = BitField<CountType>::Bit(31);
  static constexpr auto kDanglingRawPtrDetectedBit =
      BitField<CountType>::Bit(32);
  static constexpr CountType kRequestQuarantineBit =
      BitField<CountType>::Bit(33);
  static constexpr auto kUnprotectedPtrCountMask =
      BitField<CountType>::Mask(34, 63);
  // The most significant bit of the refcount is reserved to prevent races with
  // overflow detection.
  static constexpr auto kMaxUnprotectedPtrCount =
      BitField<CountType>::Mask(34, 62);
#endif  // !PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)

  // Quick check to assert these masks do not overlap.
  static_assert((kMemoryHeldByAllocatorBit + kPtrCountMask +
                 kUnprotectedPtrCountMask + kHasSmuggledSizeBit +
                 kDanglingRawPtrDetectedBit + kRequestQuarantineBit) ==
                std::numeric_limits<CountType>::max());

  static constexpr auto kPtrInc =
      SafeShift<CountType>(1, std::countr_zero(kPtrCountMask));
  static constexpr auto kUnprotectedPtrInc =
      SafeShift<CountType>(1, std::countr_zero(kUnprotectedPtrCountMask));
  // Once 2^12 (4096) raw_ptrs (protected or not) are assigned we start
  // reporting umas of how many we've seen assigned to a single pointer
  static constexpr CountType kMinTrackedRefCount = 1u << 12;

  PA_ALWAYS_INLINE InSlotMetadata();

  // Incrementing the counter doesn't imply any visibility about modified
  // memory, hence relaxed atomics. For decrement, visibility is required before
  // the memory gets freed, necessitating an acquire/release barrier before
  // freeing the memory.
  //
  // For details, see base::AtomicRefCount, which has the same constraints and
  // characteristics.
  //
  // FYI: The assembly produced by the compiler on every platform, in particular
  // the uint64_t fetch_add on 32bit CPU.
  // https://docs.google.com/document/d/1cSTVDVEE-8l2dXLPcfyN75r6ihMbeiSp1ncL9ae3RZE
  PA_ALWAYS_INLINE void Acquire() {
    AcquireCommon<kPtrCountMask, kMaxPtrCount>();
  }

  // Similar to |Acquire()|, but for raw_ptr<T, DisableDanglingPtrDetection>
  // instead of raw_ptr<T>.
  PA_ALWAYS_INLINE void AcquireFromUnprotectedPtr() {
#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
    AcquireCommon<kUnprotectedPtrCountMask, kMaxUnprotectedPtrCount>();
#else
    Acquire();
#endif
  }

  // Returns true if the allocation should be reclaimed.
  PA_ALWAYS_INLINE bool Release() {
    CheckCookieIfSupported();

    CountType old_count = count_.fetch_sub(kPtrInc, std::memory_order_release);
    // Check underflow.
    PA_CHECK(old_count & kPtrCountMask);

#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
    // If a dangling raw_ptr<> was detected, report it.
    if ((old_count & kDanglingRawPtrDetectedBit) == kDanglingRawPtrDetectedBit)
        [[unlikely]] {
      partition_alloc::internal::DanglingRawPtrReleased(
          reinterpret_cast<uintptr_t>(this));
    }
#endif

    return ReleaseCommon(old_count - kPtrInc);
  }

  // Similar to |Release()|, but for raw_ptr<T, DisableDanglingPtrDetection>
  // instead of raw_ptr<T>.
  PA_ALWAYS_INLINE bool ReleaseFromUnprotectedPtr() {
#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
    CheckCookieIfSupported();

    CountType old_count =
        count_.fetch_sub(kUnprotectedPtrInc, std::memory_order_release);
    // Check underflow.
    PA_CHECK(old_count & kUnprotectedPtrCountMask);

    return ReleaseCommon(old_count - kUnprotectedPtrInc);
#else
    return Release();
#endif
  }

  // `PreReleaseFromAllocator()` performs what `ReleaseFromAllocator()` does
  // partially in a way that supports multiple calls.
  // This function can be used when allocation is sent to quarantine to perform
  // dangling `raw_ptr` checks before quarantine, not after.
  PA_ALWAYS_INLINE void PreReleaseFromAllocator() {
    CheckCookieIfSupported();
    CheckDanglingPointersOnFree(count_.load(std::memory_order_relaxed));
  }

  // Returns true if the allocation should be reclaimed.
  // This function should be called by the allocator during Free().
  PA_ALWAYS_INLINE bool ReleaseFromAllocator(UntaggedSlotStart slot_start,
                                             SlotSpanMetadata* slot_span) {
    CheckCookieIfSupported();

    CountType old_count =
        count_.fetch_and(~kMemoryHeldByAllocatorBit, std::memory_order_release);

    // If kMemoryHeldByAllocatorBit was already unset, it indicates a double
    // free, but it could also be caused by a memory corruption. Note, this
    // detection mechanism isn't perfect, because in-slot-metadata can be
    // overwritten by the freelist pointer (or its shadow) for very small slots,
    // thus masking the error away.
    if (!(old_count & kMemoryHeldByAllocatorBit)) [[unlikely]] {
      DoubleFreeOrCorruptionDetected(old_count, slot_start, slot_span);
      // `DoubleFreeOrCorruptionDetected()` returns on iOS when crash
      // suppression is enabled. Don't report the slot as reclaimable, so that
      // the caller doesn't free it a second time.
      return false;
    }

    // Release memory when no raw_ptr<> exists anymore:
    static constexpr CountType mask = kPtrCountMask | kUnprotectedPtrCountMask;
    if ((old_count & mask) == 0) [[likely]] {
      std::atomic_thread_fence(std::memory_order_acquire);
      // The allocation is about to get freed, so clear the cookie.
      ClearCookieIfSupported();
      return true;
    }

    CheckDanglingPointersOnFree(old_count);
    return false;
  }

  // "IsAlive" means is allocated and not freed. "KnownRefs" refers to
  // raw_ptr<T> references. There may be other references from raw pointers or
  // unique_ptr, but we have no way of tracking them, so we hope for the best.
  // To summarize, the function returns whether we believe the allocation can be
  // safely freed.
  PA_ALWAYS_INLINE bool IsAliveWithNoKnownRefs() {
    CheckCookieIfSupported();
    static constexpr CountType mask =
        kMemoryHeldByAllocatorBit | kPtrCountMask | kUnprotectedPtrCountMask;
    return (count_.load(std::memory_order_acquire) & mask) ==
           kMemoryHeldByAllocatorBit;
  }

  PA_ALWAYS_INLINE bool IsAlive() {
    bool alive =
        count_.load(std::memory_order_relaxed) & kMemoryHeldByAllocatorBit;
    if (alive) {
      CheckCookieIfSupported();
    }
    return alive;
  }

  PA_ALWAYS_INLINE bool HasNonZeroRefs() {
    static constexpr CountType mask = kPtrCountMask | kUnprotectedPtrCountMask;
    return (count_.load(std::memory_order_acquire) & mask) != 0;
  }

  // Assertion to allocation which ought to be alive.
  PA_ALWAYS_INLINE void EnsureAlive(UntaggedSlotStart slot_start,
                                    SlotSpanMetadata* slot_span) {
    CountType count = count_.load(std::memory_order_relaxed);
    if (!(count & kMemoryHeldByAllocatorBit)) {
      DoubleFreeOrCorruptionDetected(count, slot_start, slot_span);
    }
    CheckCookieIfSupported();
  }

  // Called when a raw_ptr is not banning dangling ptrs, but the user still
  // wants to ensure the pointer is not currently dangling. This is currently
  // used in UnretainedWrapper to make sure callbacks are not invoked with
  // dangling pointers. If such a raw_ptr exists but the allocation is no longer
  // alive, then we have a dangling pointer to a dead object.
  PA_ALWAYS_INLINE void ReportIfDangling() {
    if (!IsAlive()) {
      partition_alloc::internal::UnretainedDanglingRawPtrDetected(
          reinterpret_cast<uintptr_t>(this));
    }
  }

  // Request to quarantine this allocation. The request might be ignored if
  // the allocation is already freed.
  PA_ALWAYS_INLINE void SetQuarantineRequest() {
    count_.fetch_or(kRequestQuarantineBit, std::memory_order_relaxed);
  }

  // Get and clear out quarantine request.
  PA_ALWAYS_INLINE bool PopQuarantineRequest() {
    CountType old_count =
        count_.fetch_and(~kRequestQuarantineBit, std::memory_order_acq_rel);
    return old_count & kRequestQuarantineBit;
  }

  // GWP-ASan slots are assigned an extra reference (note `kPtrInc` below) to
  // make sure the `raw_ptr<T>` release operation will never attempt to call the
  // PA `free` on such a slot. GWP-ASan takes the extra reference into account
  // when determining whether the slot can be reused.
  PA_ALWAYS_INLINE void InitializeForGwpAsan() {
#if PA_CONFIG(IN_SLOT_METADATA_CHECK_COOKIE)
    brp_cookie_ = CalculateCookie();
#endif
    count_.store(kPtrInc | kMemoryHeldByAllocatorBit,
                 std::memory_order_release);
  }

  PA_ALWAYS_INLINE bool CanBeReusedByGwpAsan() {
    static constexpr CountType mask = kPtrCountMask | kUnprotectedPtrCountMask;
    return (count_.load(std::memory_order_acquire) & mask) == kPtrInc;
  }

#if PA_CONFIG(IN_SLOT_METADATA_STORE_REQUESTED_SIZE)
  PA_ALWAYS_INLINE void SetRequestedSize(size_t size) {
    requested_size_ = static_cast<uint32_t>(size);
  }
  PA_ALWAYS_INLINE uint32_t requested_size() const { return requested_size_; }
#endif  // PA_CONFIG(IN_SLOT_METADATA_STORE_REQUESTED_SIZE)

#if PA_BUILDFLAG(CHECKED_SPAN_HAS_METADATA_SUPPORT)
  // All of these methods can be `memory_order_relaxed`:
  // `Set...()` and `Clear...()` are only called on (re)allocation,
  // which is understood to be thread-unsafe.
  //
  // `IsSmuggledSizeAvailable()` racing with the other methods would
  // imply that the caller is minting a Checked Span _while reallocating
  // the underlying data_. We don't attempt to defend against such
  // undefined behavior.
  PA_ALWAYS_INLINE void SetHasSmuggledSizeBit() {
    count_.fetch_or(kHasSmuggledSizeBit, std::memory_order_relaxed);
  }
  PA_ALWAYS_INLINE void ClearHasSmuggledSizeBit() {
    count_.fetch_and(~kHasSmuggledSizeBit, std::memory_order_relaxed);
  }
  PA_ALWAYS_INLINE bool IsSmuggledSizeAvailable() const {
    return count_.load(std::memory_order_relaxed) & kHasSmuggledSizeBit;
  }
#endif  // PA_BUILDFLAG(CHECKED_SPAN_HAS_METADATA_SUPPORT)

  // The function here is called right before crashing with
  // `DoubleFreeOrCorruptionDetected()`. We provide an address for the slot
  // start to the function, and it may use that for debugging purpose.
  static void SetCorruptionDetectedFn(void (*fn)(uintptr_t));

  // TODO(crbug.com/572999423): Remove after investigating high BRP refcounts.
  static constexpr uint32_t kHighRefCountThreshold = 1u << 22;
  static_assert(std::has_single_bit(kHighRefCountThreshold) &&
                kHighRefCountThreshold >= kMinTrackedRefCount);

  // `memory_order_relaxed` is sufficient because `max_ref_count_` is a
  // standalone metric counter and no other memory accesses are synchronized
  // through it.
  static uint32_t GetMaxRefCountForReporting() {
    return max_ref_count_.load(std::memory_order_relaxed);
  }
  static void ResetMaxRefCountForTesting() {
    max_ref_count_.store(0, std::memory_order_relaxed);
  }

 private:
  friend class PartitionAllocTest;

  PA_NOINLINE static void UpdateMaxRefCountSlow(uint32_t ref_count);

  // If there are some dangling raw_ptr<>. Turn on the error flag, and
  // emit the `DanglingPtrDetected` once to embedders.
  PA_ALWAYS_INLINE void CheckDanglingPointersOnFree(CountType count) {
#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
    // The `kPtrCountMask` counts the number of raw_ptr<T>. It is expected to be
    // zero when there are no unexpected dangling pointers.
    if ((count & kPtrCountMask) == 0) [[likely]] {
      return;
    }

    // Two events are sent to embedders:
    // 1. `DanglingRawPtrDetected` - Here
    // 2. `DanglingRawPtrReleased` - In Release().
    //
    // The `dangling_detected` bit signals we must emit the second during
    // `Release().
    CountType old_count =
        count_.fetch_or(kDanglingRawPtrDetectedBit, std::memory_order_relaxed);

    // This function supports multiple calls. `DanglingRawPtrDetected` must be
    // called only once. So only the first caller setting the bit can continue.
    if ((old_count & kDanglingRawPtrDetectedBit) ==
        kDanglingRawPtrDetectedBit) {
      return;
    }

    partition_alloc::internal::DanglingRawPtrDetected(
        reinterpret_cast<uintptr_t>(this));
#endif  // PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
  }

  // The common parts shared by Acquire() and AcquireFromUnprotectedPtr().
  template <CountType kCountMask, CountType kMaxCount>
  PA_ALWAYS_INLINE void AcquireCommon() {
    static constexpr auto kCountShift = std::countr_zero(kCountMask);
    // kInc is a value of 1 shifted up to where the count's bits are.
    // We need to multiply by kInc to ensure we compare nicely with the
    // masked read of the ref count.
    static constexpr auto kInc = SafeShift<CountType>(1, kCountShift);

    CheckCookieIfSupported();

    CountType old_count = count_.fetch_add(kInc, std::memory_order_relaxed);
    // Should not allow refcount++ once refcount == 0 and
    // !kMemoryHeldByAllocator.
    PA_CHECK((old_count & (kMemoryHeldByAllocatorBit | kPtrCountMask |
                           kUnprotectedPtrCountMask)) != 0);
    CountType old_masked_count = old_count & kCountMask;
    if (old_masked_count >= (kMinTrackedRefCount - 1) * kInc) [[unlikely]] {
      // Check overflow before adding `kInc` (which could wrap around if the
      // count is at the max).
      // IMPORTANT: Use `< kMaxCount` (not `!= kMaxCount`) so that concurrent
      // threads that `fetch_add` past `kMaxCount` also crash immediately
      // (see crbug.com/577445653).
      PA_CHECK(old_masked_count < kMaxCount);
      CountType new_masked_count = old_masked_count + kInc;
      if (std::has_single_bit(new_masked_count)) [[unlikely]] {
        UpdateMaxRefCountSlow(
            static_cast<uint32_t>(new_masked_count >> kCountShift));
      }
    }
  }

  // The common parts shared by Release() and ReleaseFromUnprotectedPtr().
  // Called after updating the ref counts, |count| is the new value of |count_|
  // set by fetch_sub. Returns true if memory can be reclaimed.
  PA_ALWAYS_INLINE bool ReleaseCommon(CountType count) {
    // Do not release memory, if it is still held by any of:
    // - The allocator
    // - A raw_ptr<T>
    // - A raw_ptr<T, DisableDanglingPtrDetection>
    //
    // Assuming this raw_ptr is not dangling, the memory must still be held at
    // least by the allocator, so this is `[[likely]]`.
    if ((count & (kMemoryHeldByAllocatorBit | kPtrCountMask |
                  kUnprotectedPtrCountMask))) [[likely]] {
      return false;  // Do not release the memory.
    }

    // In most thread-safe reference count implementations, an acquire
    // barrier is required so that all changes made to an object from other
    // threads are visible to its destructor. In our case, the destructor
    // finishes before the final `Release` call, so it shouldn't be a problem.
    // However, we will keep it as a precautionary measure.
    std::atomic_thread_fence(std::memory_order_acquire);

    // The allocation is about to get freed, so clear the cookie.
    ClearCookieIfSupported();
    return true;
  }

  // The cookie helps us ensure that:
  // 1) The reference count pointer calculation is correct.
  // 2) The returned allocation slot is not freed.
  PA_ALWAYS_INLINE void CheckCookieIfSupported() {
#if PA_CONFIG(IN_SLOT_METADATA_CHECK_COOKIE)
    PA_CHECK(brp_cookie_ == CalculateCookie());
#endif
  }

  PA_ALWAYS_INLINE void ClearCookieIfSupported() {
#if PA_CONFIG(IN_SLOT_METADATA_CHECK_COOKIE)
    brp_cookie_ = 0;
#endif
  }

#if PA_CONFIG(IN_SLOT_METADATA_CHECK_COOKIE)
  PA_ALWAYS_INLINE uint32_t CalculateCookie() {
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(this)) ^
           kCookieSalt;
  }
#endif  // PA_CONFIG(IN_SLOT_METADATA_CHECK_COOKIE)

#if !PA_BUILDFLAG(IS_IOS)
  [[noreturn]]
#endif  // !PA_BUILDFLAG(IS_IOS)
  PA_NOINLINE PA_NOT_TAIL_CALLED static void DoubleFreeOrCorruptionDetected(
      CountType count,
      UntaggedSlotStart slot_start,
      SlotSpanMetadata*);

  static std::atomic<uint32_t> max_ref_count_;

  // Note that in free slots, this is overwritten by encoded freelist
  // pointer(s). The way the pointers are encoded on 64-bit little-endian
  // architectures, count_ happens stay even, which works well with the
  // double-free-detection in ReleaseFromAllocator(). Don't change the layout of
  // this class, to preserve this functionality.
  std::atomic<CountType> count_;

#if PA_CONFIG(IN_SLOT_METADATA_CHECK_COOKIE)
  static constexpr uint32_t kCookieSalt = 0xc01dbeef;
  volatile uint32_t brp_cookie_;
#endif

#if PA_CONFIG(IN_SLOT_METADATA_STORE_REQUESTED_SIZE)
  uint32_t requested_size_;
#endif
};

PA_ALWAYS_INLINE InSlotMetadata::InSlotMetadata()
    : count_(kMemoryHeldByAllocatorBit)
#if PA_CONFIG(IN_SLOT_METADATA_CHECK_COOKIE)
      ,
      brp_cookie_(CalculateCookie())
#endif
{
}

static_assert(kAlignment % alignof(InSlotMetadata) == 0,
              "kAlignment must be multiples of alignof(InSlotMetadata).");

#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)

#if PA_CONFIG(IN_SLOT_METADATA_CHECK_COOKIE) || \
    PA_CONFIG(IN_SLOT_METADATA_STORE_REQUESTED_SIZE)
static constexpr size_t kInSlotMetadataSizeShift = 4;
#else
static constexpr size_t kInSlotMetadataSizeShift = 3;
#endif

#else  // PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)

#if PA_CONFIG(IN_SLOT_METADATA_CHECK_COOKIE) && \
    PA_CONFIG(IN_SLOT_METADATA_STORE_REQUESTED_SIZE)
static constexpr size_t kInSlotMetadataSizeShift = 4;
#elif PA_CONFIG(IN_SLOT_METADATA_CHECK_COOKIE) || \
    PA_CONFIG(IN_SLOT_METADATA_STORE_REQUESTED_SIZE)
static constexpr size_t kInSlotMetadataSizeShift = 3;
#else
static constexpr size_t kInSlotMetadataSizeShift = 2;
#endif

#endif  // PA_CONFIG(ENABLE_DANGLING_RAW_PTR_CHECKS)
static_assert((1 << kInSlotMetadataSizeShift) == sizeof(InSlotMetadata));

// The in-slot metadata table is tucked in the metadata region of the super
// page, and spans a single system page.
//
// We need one InSlotMetadata for each data system page in a super page. They
// take `x = sizeof(InSlotMetadata) * (kSuperPageSize / SystemPageSize())`
// space. They need to fit into a system page of metadata as sparsely as
// possible to minimize cache line sharing, hence we calculate a multiplier as
// `SystemPageSize() / x` which is equal to
// `SystemPageSize()^2 / kSuperPageSize / sizeof(InSlotMetadata)`.
//
// The multiplier is expressed as a bitshift to optimize the code generation.
// SystemPageSize() isn't always a constrexpr, in which case the compiler
// wouldn't know it's a power of two. The equivalence of these calculations is
// checked in PartitionAllocGlobalInit().
PA_ALWAYS_INLINE static PAGE_ALLOCATOR_CONSTANTS_DECLARE_CONSTEXPR size_t
GetInSlotMetadataIndexMultiplierShift() {
  return SystemPageShift() * 2 - kSuperPageShift - kInSlotMetadataSizeShift;
}

[[nodiscard]] PA_ALWAYS_INLINE InSlotMetadata* OutOfLineInSlotMetadataPointer(
    uintptr_t untagged_slot_start) {
  // No need to MTE-tag, as the metadata region isn't protected by MTE.
  const uintptr_t table_base =
      (untagged_slot_start & kSuperPageBaseMask) + SystemPageSize() * 2;
  const size_t offset =
      (((untagged_slot_start & kSuperPageOffsetMask) >> SystemPageShift())
       << GetInSlotMetadataIndexMultiplierShift()) *
      sizeof(InSlotMetadata);
#if PA_BUILDFLAG(DCHECKS_ARE_ON) || \
    PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SLOW_CHECKS)
  PA_CHECK(offset <= SystemPageSize());
#endif
  return reinterpret_cast<InSlotMetadata*>(table_base + offset);
}

// Computes the `InSlotMetadata*` for `slot_start` by adding the in-slot offset
// directly to the already-tagged `SlotStart` (no `LDG`), or looking up the
// out-of-line metadata table when `slot_start` is page-aligned.
//
// In-slot metadata is typically put at the end of the slot, except when
// `slot_start` lies on a system-page boundary (see `InSlotMetadataTable` in
// `partition_alloc_constants.h`):
// 1. GWP-ASan uses 2-page slots with an inaccessible 2nd page.
// 2. Direct-map in-place realloc may change `slot_size` and (de)commit pages,
//    which would race with concurrent metadata accesses if relocated.
// 3. Single-slot spans may discard unused pages between
//    `GetUtilizedSlotSize()` and `slot_size`.
[[nodiscard]] PA_ALWAYS_INLINE InSlotMetadata* InSlotMetadataPointer(
    SlotStart slot_start,
    size_t slot_size) {
  // `SystemPageOffsetMask()` only masks low page-offset bits (never the top
  // byte), so testing `ToObject()` avoids a redundant tag-strip on the hot
  // in-slot path when `SystemPageSize()` is loaded at runtime (arm64).
  if (reinterpret_cast<uintptr_t>(slot_start.ToObject()) &
      SystemPageOffsetMask()) [[likely]] {
    const size_t metadata_offset = slot_size - sizeof(InSlotMetadata);
#if PA_BUILDFLAG(DCHECKS_ARE_ON) || \
    PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SLOW_CHECKS)
    PA_CHECK((slot_start.StripTag().value() + metadata_offset) %
                 alignof(InSlotMetadata) ==
             0);
#endif
    return slot_start.Offset<InSlotMetadata>(metadata_offset, slot_size);
  }
  return OutOfLineInSlotMetadataPointer(slot_start.StripTag().value());
}

// Variant for BRP (`raw_ptr`), quarantine, bounds checks, and GWP-ASan callers
// that hold an `UntaggedSlotStart` (or where the slot's tag may have changed in
// quarantine) and must load the current allocation tag from memory (`LDG`).
[[nodiscard]] PA_ALWAYS_INLINE InSlotMetadata* InSlotMetadataPointerLoadingTag(
    UntaggedSlotStart slot_start,
    size_t slot_size) {
  const uintptr_t untagged_slot_start = slot_start.value();
  if (untagged_slot_start & SystemPageOffsetMask()) [[likely]] {
    const uintptr_t refcount_address =
        untagged_slot_start + slot_size - sizeof(InSlotMetadata);
#if PA_BUILDFLAG(DCHECKS_ARE_ON) || \
    PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SLOW_CHECKS)
    PA_CHECK(refcount_address % alignof(InSlotMetadata) == 0);
#endif
    return tagging::LoadTagFromMemory(
        reinterpret_cast<InSlotMetadata*>(refcount_address));
  }
  return OutOfLineInSlotMetadataPointer(untagged_slot_start);
}

[[nodiscard]] PA_ALWAYS_INLINE InSlotMetadata* InSlotMetadataPointerLoadingTag(
    SlotAddressAndSize slot_and_size) {
  return InSlotMetadataPointerLoadingTag(slot_and_size.slot_start,
                                         slot_and_size.size);
}

#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

static inline constexpr size_t kInSlotMetadataSizeAdjustment =
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
    AlignUpInSlotMetadataSizeForApple(sizeof(InSlotMetadata));
#else
    0ul;
#endif

#if PA_BUILDFLAG(IS_IOS)
// Once called, all detected double frees are just ignored.
void SuppressDoubleFreeDetectedCrash();
// Once called, all corruptions detected are just ignored.
void SuppressCorruptionDetectedCrash();
#endif  // PA_BUILDFLAG(IS_IOS)

}  // namespace partition_alloc::internal

namespace partition_alloc {

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
// TODO(crbug.com/572999423): Remove after investigating high BRP refcounts.
// Callback invoked at most once per process when a slot's BRP refcount reaches
// a tracked power of 2 at or above 2^22. Passing `nullptr` disables the
// callback.
//
// `fn` may be invoked from arbitrary `raw_ptr` acquisition sites on any thread.
// PartitionAlloc's internal locks are not held when `fn` runs, and the callback
// is atomically cleared before invoking `fn` (so re-entrant `raw_ptr`
// acquisitions will not recurse), though arbitrary caller locks may be held.
using HighBrpRefCountDetectedFn = void();

PA_COMPONENT_EXPORT(PARTITION_ALLOC)
void SetHighBrpRefCountDetectedFn(HighBrpRefCountDetectedFn* fn);

PA_COMPONENT_EXPORT(PARTITION_ALLOC)
HighBrpRefCountDetectedFn* GetHighBrpRefCountDetectedFnForTesting();
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

}  // namespace partition_alloc

#endif  // PARTITION_ALLOC_IN_SLOT_METADATA_H_
