// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PARTITION_ALLOC_PARTITION_ROOT_H_
#define PARTITION_ALLOC_PARTITION_ROOT_H_

// DESCRIPTION
// PartitionRoot::Alloc() and PartitionRoot::Free() are approximately analogous
// to malloc() and free().
//
// The main difference is that a PartitionRoot object must be supplied to these
// functions, representing a specific "heap partition" that will be used to
// satisfy the allocation. Different partitions are guaranteed to exist in
// separate address spaces, including being separate from the main system
// heap. If the contained objects are all freed, physical memory is returned to
// the system but the address space remains reserved.  See PartitionAlloc.md for
// other security properties PartitionAlloc provides.
//
// THE ONLY LEGITIMATE WAY TO OBTAIN A PartitionRoot IS THROUGH THE
// PartitionAllocator classes. To minimize the instruction count to the fullest
// extent possible, the PartitionRoot is really just a header adjacent to other
// data areas provided by the allocator class.
//
// The constraints for PartitionRoot::Alloc() are:
// - Multi-threaded use against a single partition is ok; locking is handled.
// - Allocations of any arbitrary size can be handled (subject to a limit of
//   INT_MAX bytes for security reasons).
// - Bucketing is by approximate size, for example an allocation of 4000 bytes
//   might be placed into a 4096-byte bucket. Bucket sizes are chosen to try and
//   keep worst-case waste to ~10%.

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

#include "partition_alloc/bucket_lookup.h"
#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/free_hint.h"
#include "partition_alloc/page_allocator.h"
#include "partition_alloc/partition_alloc_allocation_data.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/component_export.h"
#include "partition_alloc/partition_alloc_base/cxx_wrapper/optional.h"
#include "partition_alloc/partition_alloc_base/thread_annotations.h"
#include "partition_alloc/partition_alloc_config.h"
#include "partition_alloc/partition_alloc_constants.h"
#include "partition_alloc/partition_alloc_forward.h"
#include "partition_alloc/partition_alloc_public_constants.h"
#include "partition_alloc/partition_bucket.h"
#include "partition_alloc/partition_lock.h"
#include "partition_alloc/reservation_offset_table.h"
#include "partition_alloc/scheduler_loop_quarantine_impl.h"
#include "partition_alloc/slot_address_and_size.h"
#include "partition_alloc/slot_start.h"
#include "partition_alloc/thread_cache.h"

// When a memory tool is replacing malloc to keep aligned behaviour working we
// use window's aligned_malloc and aligned_free, but otherwise we need memalign.
#if PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
#if PA_BUILDFLAG(PA_COMPILER_MSVC)
#include <malloc.h>
#else
#include <stdlib.h>
#endif  // PA_BUILDFLAG(PA_COMPILER_MSVC)
#endif  // PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)

namespace partition_alloc::internal {

enum class QuarantineTarget;
template <QuarantineTarget>
class BatchFreeQueue;
class PartitionRootEnumerator;
struct SlotSpanMetadata;
struct PartitionDirectMapExtent;
class InSlotMetadata;
class FreelistEntry;
class QuarantineCoordinator;
class ThreadCache;

}  // namespace partition_alloc::internal

namespace partition_alloc {

// Bit flag constants used to purge memory.  See PartitionRoot::PurgeMemory.
//
// In order to support bit operations like `flag_a | flag_b`, the old-fashioned
// enum (+ surrounding named struct) is used instead of enum class.
struct PurgeFlags {
  enum : int {
    // Decommitting the ring list of empty slot spans is reasonably fast.
    kDecommitEmptySlotSpans = 1 << 0,
    // Discarding unused system pages is slower, because it involves walking all
    // freelists in all active slot spans of all buckets_ >= system page
    // size. It often frees a similar amount of memory to decommitting the empty
    // slot spans, though.
    kDiscardUnusedSystemPages = 1 << 1,
    // Aggressively reclaim memory. This is meant to be used in low-memory
    // situations, not for periodic memory reclaiming.
    kAggressiveReclaim = 1 << 2,
    // Limit the total duration of reclaim to 2ms, then return even if reclaim
    // is incomplete.
    kLimitDuration = 1 << 3,
  };
};

// Options struct used to configure PartitionRoot and PartitionAllocator.
struct PartitionOptions {
  // Marked inline so that the chromium style plugin doesn't complain that a
  // "complex constructor" has an inline body. This warning is disabled when
  // the constructor is explicitly marked "inline". Note that this is a false
  // positive of the plugin, since constexpr implies inline.
  inline constexpr PartitionOptions();
  inline constexpr PartitionOptions(const PartitionOptions& other);
  inline constexpr ~PartitionOptions();

  enum class AllowToggle : uint8_t {
    kDisallowed,
    kAllowed,
  };
  enum class EnableToggle : uint8_t {
    kDisabled,
    kEnabled,
  };

  // Expose the enum arms directly at the level of `PartitionOptions`,
  // since the variant names are already sufficiently descriptive.
  static constexpr auto kAllowed = AllowToggle::kAllowed;
  static constexpr auto kDisallowed = AllowToggle::kDisallowed;
  static constexpr auto kDisabled = EnableToggle::kDisabled;
  static constexpr auto kEnabled = EnableToggle::kEnabled;

  // Partitions with a thread cache cannot be destroyed.
  EnableToggle thread_cache = kDisabled;
  size_t thread_cache_index = internal::kInvalidThreadCacheIndex;
  EnableToggle use_cookie_if_supported = kEnabled;
  EnableToggle backup_ref_ptr = kDisabled;
  AllowToggle use_configurable_pool = kDisallowed;

  // TODO(https://crbug.com/371135823): Remove after the investigation.
  size_t backup_ref_ptr_extra_extras_size = 0;

  // Configuration for the global quarantine branch. Used when a thread local
  // instance is not available.
  internal::SchedulerLoopQuarantineConfig
      scheduler_loop_quarantine_global_config;
  // Configuration for the thread-local quarantine branch. Associated with
  // each `ThreadCache` instance.
  internal::SchedulerLoopQuarantineConfig
      scheduler_loop_quarantine_thread_local_config;
  // Configuration for the AMSC quarantine branch. Used when
  // `FreeFlags::kSchedulerLoopQuarantineForSanitizedObject` is
  // specified.
  internal::SchedulerLoopQuarantineConfig
      scheduler_loop_quarantine_for_sanitized_object_config;

  // As the name implies, this is not a security measure, as there is no
  // guarantee that memorys has been zeroed out when handed back to the
  // application, or when free() returns. This is intended to improve the
  // compression ratio of freed memory inside partially allocated pages (due to
  // fragmentation).
  EnableToggle eventually_zero_freed_memory = kDisabled;

  struct {
    EnableToggle enabled = kDisabled;
    TagViolationReportingMode reporting_mode =
        TagViolationReportingMode::kUndefined;
  } memory_tagging;
#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
  ThreadIsolationOption thread_isolation;
#endif

  // When enabled, any allocation freed through this partition root is
  // sanitized (overwritten with a quarantine pattern) and permanently leaked
  // without returning its slot to the freelist. Cannot be used with
  // thread_cache or backup_ref_ptr.
  EnableToggle intended_leak = kDisabled;

  AllowToggle allow_giga_allocations = kDisallowed;
};

constexpr PartitionOptions::PartitionOptions() = default;
constexpr PartitionOptions::PartitionOptions(const PartitionOptions& other) =
    default;
constexpr PartitionOptions::~PartitionOptions() = default;

// Never instantiate a PartitionRoot directly, instead use
// PartitionAllocator.
class alignas(internal::kPartitionCachelineSize)
    PA_COMPONENT_EXPORT(PARTITION_ALLOC) PartitionRoot {
 public:
  using SlotSpanMetadata = internal::SlotSpanMetadata;
  using Bucket = internal::PartitionBucket;
  using FreeListEntry = internal::FreelistEntry;
  using SuperPageExtentEntry = internal::PartitionSuperPageExtentEntry;
  using DirectMapExtent = internal::PartitionDirectMapExtent;

  struct RawAllocResult {
    SlotStart slot_start = {};
    size_t slot_size = 0;
    size_t usable_size = 0;
    bool is_already_zeroed = false;
    bool can_store_raw_size = false;
  };

  struct AllocInternalResult {
    void* object = nullptr;
    // Optional: if the memory tool override or the allocation
    // hook takes control, there's nothing here.
    std::optional<RawAllocResult> raw_alloc_result = std::nullopt;
  };

  using BucketDistribution = ::partition_alloc::BucketDistribution;

  // Root settings_ accessed on fast paths.
  //
  // Careful! PartitionAlloc's performance is sensitive to its layout.  Please
  // put the fast-path objects in the struct below.
  struct alignas(internal::kPartitionCachelineSize) Settings {
    // Chromium-style: Complex constructor needs an explicit out-of-line
    // constructor.
    Settings();

    // It's important to default to the 'neutral' distribution, otherwise a
    // switch from 'dense' -> 'neutral' would leave some buckets_ with dirty
    // memory forever, since no memory would be allocated from these, their
    // freelist would typically not be empty, making these unreclaimable.
    BucketDistribution bucket_distribution = BucketDistribution::kNeutral;

    bool with_thread_cache = false;
    bool intended_leak = false;
    size_t thread_cache_index = internal::kInvalidThreadCacheIndex;

#if PA_BUILDFLAG(USE_PARTITION_COOKIE)
    bool use_cookie = true;
#else
    static constexpr bool use_cookie = false;
#endif  // PA_BUILDFLAG(USE_PARTITION_COOKIE)
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT) || \
    PA_BUILDFLAG(USE_ASAN_BACKUP_REF_PTR)
    bool brp_enabled_ = false;
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT) ||
        // PA_BUILDFLAG(USE_ASAN_BACKUP_REF_PTR)

    internal::pool_handle pool_handle = internal::pool_handle::kNullPoolHandle;
#if PA_BUILDFLAG(HAS_64_BIT_POINTERS)
    internal::PoolOffsetLookup offset_lookup;
#endif  // PA_BUILDFLAG(HAS_64_BIT_POINTERS)
    internal::ReservationOffsetTable reservation_offset_table;

    bool eventually_zero_freed_memory = false;
    internal::SchedulerLoopQuarantineConfig
        scheduler_loop_quarantine_thread_local_config;
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
    bool memory_tagging_enabled_ = false;
    TagViolationReportingMode memory_tagging_reporting_mode_ =
        TagViolationReportingMode::kUndefined;
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)
#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
    ThreadIsolationOption thread_isolation;
#endif

#if PA_CONFIG(EXTRAS_REQUIRED)
    uint32_t extras_size = 0;
#else
    // Teach the compiler that code can be optimized in builds that use no
    // extras.
    static inline constexpr uint32_t extras_size = 0;
#endif  // PA_CONFIG(EXTRAS_REQUIRED)

#if PA_CONFIG(MOVE_METADATA_OUT_OF_GIGACAGE)
    std::ptrdiff_t metadata_offset_ = 0;
#endif

    bool allow_giga_allocations = false;
  };

  Settings settings_;

  // Not used on the fastest path (thread cache allocations), but on the fast
  // path of the central allocator.
  alignas(internal::kPartitionCachelineSize) internal::Lock lock_;

  // Add last bucket as sentinel.
  std::array<Bucket, BucketIndexLookup::kNumBuckets + 1> buckets_ = {};
  static constexpr size_t kSentinelBucketIndex = BucketIndexLookup::kNumBuckets;
  PA_ALWAYS_INLINE const Bucket& SentinelBucket() const {
    return buckets_[PartitionRoot::kSentinelBucketIndex];
  }

  // All fields below this comment are not accessed on the fast path.
  bool initialized_ = false;

  // Bookkeeping.
  // - total_size_of_super_pages_ - total virtual address space for normal
  // bucket
  //     super pages
  // - total_size_of_direct_mapped_pages_ - total virtual address space for
  //     direct-map regions
  // - total_size_of_committed_pages_ - total committed pages for slots (doesn't
  //     include metadata, bitmaps (if any), or any data outside or regions
  //     described in #1 and #2)
  // Invariant: total_size_of_allocated_bytes_ <=
  //            total_size_of_committed_pages_ <
  //                total_size_of_super_pages_ +
  //                total_size_of_direct_mapped_pages_.
  // Invariant: total_size_of_committed_pages_ <= max_size_of_committed_pages_.
  // Invariant: total_size_of_allocated_bytes_ <= max_size_of_allocated_bytes_.
  // Invariant: max_size_of_allocated_bytes_ <= max_size_of_committed_pages_.
  // Since all operations on the atomic variables have relaxed semantics, we
  // don't check these invariants with DCHECKs.
  std::atomic<size_t> total_size_of_committed_pages_{0};
  std::atomic<size_t> max_size_of_committed_pages_{0};
  std::atomic<size_t> total_size_of_super_pages_{0};
  std::atomic<size_t> total_size_of_direct_mapped_pages_{0};
  std::atomic<size_t> total_size_of_allocated_bytes_{0};
  std::atomic<size_t> max_size_of_allocated_bytes_{0};
  // Atomic, because system calls can be made without the lock held.
  std::atomic<uint64_t> syscall_count_;
  std::atomic<uint64_t> syscall_total_time_ns_;
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  // TODO(https://crbug.com/475729821): Remove PDFium reference to this variable
  // and rename this to `total_size_of_brp_quarantined_bytes_`.
  std::atomic<size_t> total_size_of_brp_quarantined_bytes{0};
  std::atomic<size_t> total_count_of_brp_quarantined_slots_{0};
  std::atomic<size_t> cumulative_size_of_brp_quarantined_bytes_{0};
  std::atomic<size_t> cumulative_count_of_brp_quarantined_slots_{0};
#endif
  // Slot span memory which has been provisioned, and is currently unused as
  // it's part of an empty SlotSpan. This is not clean memory, since it has
  // either been used for a memory allocation, and/or contains freelist
  // entries. But it might have been moved to swap. Note that all this memory
  // can be decommitted at any time.
  size_t empty_slot_spans_dirty_bytes_
      PA_GUARDED_BY(internal::PartitionRootLock(this)) = 0;

  // Only tolerate up to |total_size_of_committed_pages_ >>
  // max_empty_slot_spans_dirty_bytes_shift_| dirty bytes in empty slot
  // spans. That is, the default value of 3 tolerates up to 1/8. Since
  // |empty_slot_spans_dirty_bytes_| is never strictly larger than
  // total_size_of_committed_pages_, setting this to 0 removes the cap. This is
  // useful to make tests deterministic and easier to reason about.
  int max_empty_slot_spans_dirty_bytes_shift_ = 3;

  uintptr_t next_super_page_ = 0;
  uintptr_t next_partition_page_ = 0;
  uintptr_t next_partition_page_end_ = 0;
  SuperPageExtentEntry* current_extent_ = nullptr;
  SuperPageExtentEntry* first_extent_ = nullptr;
  DirectMapExtent* direct_map_list_
      PA_GUARDED_BY(internal::PartitionRootLock(this)) = nullptr;
  std::array<SlotSpanMetadata*, internal::kMaxEmptySlotSpanRingSize>
      global_empty_slot_span_ring_
          PA_GUARDED_BY(internal::PartitionRootLock(this)) = {};
  int16_t global_empty_slot_span_ring_index_
      PA_GUARDED_BY(internal::PartitionRootLock(this)) = 0;
  int16_t global_empty_slot_span_ring_size_
      PA_GUARDED_BY(internal::PartitionRootLock(this)) =
          internal::kDefaultEmptySlotSpanRingSize;
  static_assert(BucketIndexLookup::kNumBuckets <
                std::numeric_limits<uint16_t>::max());

  // Integrity check = ~reinterpret_cast<uintptr_t>(this).
  uintptr_t inverted_self_ = 0;

  // A lock which is hold during thread cache construction.
  // Any (de)allocation code path should not try to `Acquire()` this lock to
  // prevent deadlocks. Instead, `TryAcquire()`.
  internal::Lock thread_cache_construction_lock_;

  internal::SchedulerLoopQuarantineRoot<
      internal::PartitionAllocQuarantineTraits>
      scheduler_loop_quarantine_root_;
  internal::GlobalSchedulerLoopQuarantineBranch scheduler_loop_quarantine_;
  internal::SanitizedObjectSchedulerLoopQuarantineBranch
      scheduler_loop_quarantine_for_sanitized_object_;

  static constexpr internal::base::TimeDelta kMaxPurgeDuration =
      internal::base::Milliseconds(2);
  // Not overriding the global one to only change it for this partition.
  internal::base::TimeTicks (*now_maybe_overridden_for_testing_)() =
      internal::base::TimeTicks::Now;

  PartitionRoot();
  explicit PartitionRoot(PartitionOptions opts);

  // TODO(tasak): remove ~PartitionRoot() after confirming all tests
  // don't need ~PartitionRoot().
  ~PartitionRoot();

  // This will unreserve any space in the pool that the PartitionRoot is
  // using. This is needed because many tests create and destroy many
  // PartitionRoots over the lifetime of a process, which can exhaust the
  // pool and cause tests to fail.
  void DestructForTesting()
      PA_EXCLUSIVE_LOCKS_REQUIRED(internal::PartitionRootLock(this));

  void DecommitEmptySlotSpansForTesting();

  // Public API
  //
  // Allocates out of the given bucket. Properly, this function should probably
  // be in PartitionBucket, but because the implementation needs to be inlined
  // for performance, and because it needs to inspect SlotSpanMetadata,
  // it becomes impossible to have it in PartitionBucket as this causes a
  // cyclical dependency on SlotSpanMetadata function implementations.
  //
  // Moving it a layer lower couples PartitionRoot and PartitionBucket, but
  // preserves the layering of the includes.
  void Init(PartitionOptions) PA_LOCKS_EXCLUDED(lock_);

  void EnableThreadCacheIfSupported()
      PA_LOCKS_EXCLUDED(thread_cache_construction_lock_, lock_);

  PA_ALWAYS_INLINE static PartitionRoot* FromSlotSpanMetadata(
      const SlotSpanMetadata* slot_span);

  // These two functions work unconditionally for normal buckets_.
  // For direct map, they only work for the first super page of a reservation,
  // (see partition_alloc_constants.h for the direct map allocation layout).
  // In particular, the functions always work for a pointer to the start of a
  // reservation.
  PA_ALWAYS_INLINE static PartitionRoot* FromFirstSuperPage(
      uintptr_t super_page);
  PA_ALWAYS_INLINE static PartitionRoot* FromAddrInFirstSuperpage(
      tagging::UntaggedAddr address);

  PA_ALWAYS_INLINE void DecreaseTotalSizeOfAllocatedBytes(uintptr_t slot_start,
                                                          size_t len);
  PA_ALWAYS_INLINE void IncreaseTotalSizeOfAllocatedBytes(uintptr_t addr,
                                                          size_t len,
                                                          size_t raw_size);
  PA_ALWAYS_INLINE void IncreaseCommittedPages(size_t len);
  PA_ALWAYS_INLINE void DecreaseCommittedPages(size_t len);
  PA_ALWAYS_INLINE void DecommitSystemPagesForData(
      uintptr_t address,
      size_t length,
      PageAccessibilityDisposition accessibility_disposition)
      PA_EXCLUSIVE_LOCKS_REQUIRED(internal::PartitionRootLock(this));
  PA_ALWAYS_INLINE void RecommitSystemPagesForData(
      uintptr_t address,
      size_t length,
      PageAccessibilityDisposition accessibility_disposition,
      bool request_tagging)
      PA_EXCLUSIVE_LOCKS_REQUIRED(internal::PartitionRootLock(this));

  template <bool already_locked>
  PA_ALWAYS_INLINE bool TryRecommitSystemPagesForDataInternal(
      uintptr_t address,
      size_t length,
      PageAccessibilityDisposition accessibility_disposition,
      bool request_tagging);

  // TryRecommitSystemPagesForDataWithAcquiringLock() locks this root internally
  // before invoking DecommitEmptySlotSpans(), which needs the lock. So the root
  // must not be locked when invoking this method.
  PA_ALWAYS_INLINE bool TryRecommitSystemPagesForDataWithAcquiringLock(
      uintptr_t address,
      size_t length,
      PageAccessibilityDisposition accessibility_disposition,
      bool request_tagging)
      PA_LOCKS_EXCLUDED(internal::PartitionRootLock(this));

  // TryRecommitSystemPagesForDataLocked() doesn't lock this root internally
  // before invoking DecommitEmptySlotSpans(), which needs the lock. So the root
  // must have been already locked when invoking this method.
  PA_ALWAYS_INLINE bool TryRecommitSystemPagesForDataLocked(
      uintptr_t address,
      size_t length,
      PageAccessibilityDisposition accessibility_disposition,
      bool request_tagging)
      PA_EXCLUSIVE_LOCKS_REQUIRED(internal::PartitionRootLock(this));

  [[noreturn]] PA_NOINLINE void OutOfMemory(size_t size);

  // Returns a pointer aligned on |alignment|, or nullptr.
  //
  // |alignment| has to be a power of two and a multiple of sizeof(void*) (as in
  // posix_memalign() for POSIX systems). The returned pointer may include
  // padding, and can be passed to |Free()| later.
  //
  // NOTE: This is incompatible with anything that adds extras before the
  // returned pointer, such as in-slot metadata.
  template <AllocFlags flags = AllocFlags::kNone>
  PA_NOINLINE void* AlignedAlloc(size_t alignment, size_t requested_size);

  PA_ALWAYS_INLINE size_t GetAdjustedSizeForAlignment(size_t alignment,
                                                      size_t requested_size);
  template <AllocFlags flags = AllocFlags::kNone>
  PA_ALWAYS_INLINE void* AlignedAllocInline(size_t alignment,
                                            size_t requested_size);

  // PartitionAlloc supports multiple partitions, and hence multiple callers to
  // these functions. Setting PA_ALWAYS_INLINE bloats code, and can be
  // detrimental to performance, for instance if multiple callers are hot (by
  // increasing cache footprint). Set PA_NOINLINE on the "basic" top-level
  // functions to mitigate that for "vanilla" callers.
  //
  // |type_name == nullptr|: ONLY FOR TESTS except internal uses.
  // You should provide |type_name| to make debugging easier.
  template <AllocFlags flags = AllocFlags::kNone>
  PA_NOINLINE PA_MALLOC_FN void* Alloc(size_t requested_size,
                                       const char* type_name = nullptr);

  // AllocInternal exposed for testing.
  template <AllocFlags flags = AllocFlags::kNone>
  PA_NOINLINE PA_MALLOC_FN void* AllocInternalForTesting(
      size_t requested_size,
      size_t alignment,
      const char* type_name);  // IN-TEST

  template <AllocFlags alloc_flags = AllocFlags::kNone,
            FreeFlags free_flags = FreeFlags::kNone>
  PA_NOINLINE void* Realloc(void* ptr, size_t new_size, const char* type_name);
  template <AllocFlags alloc_flags = AllocFlags::kNone,
            FreeFlags free_flags = FreeFlags::kNone>
  PA_ALWAYS_INLINE void* ReallocInline(void* ptr,
                                       size_t new_size,
                                       const char* type_name);

  // Because clients directly invoke FreeInline(), temporary keep Free()
  // PA_ALWAYS_INLINE. Instead, FreeInline() is PA_NOINLINE.
  template <FreeFlags flags = FreeFlags::kNone, FreeHint... Hint>
  PA_ALWAYS_INLINE void Free(void* object, Hint... hint) {
    FreeInline<flags>(object, hint...);
  }

  template <FreeFlags flags = FreeFlags::kNone>
  PA_NOINLINE void AlignedFree(void* object);

  // After making all callers depend on Free<flags>() instead of
  // FreeInline<flags>(), make FreeInline<flags> PA_ALWAYS_INLINE again. If
  // possible, make FreeInline private.
  template <FreeFlags flags = FreeFlags::kNone, FreeHint... Hint>
  PA_NOINLINE void FreeInline(void* object, Hint... hint);
  // |object| must be a non-null pointer.
  PA_ALWAYS_INLINE std::pair<SlotStart, internal::SlotSpanMetadata*>
  GetSlotStartAndSlotSpanFromAddress(void* object);

  template <FreeFlags flags = FreeFlags::kNone, FreeHint... Hint>
  PA_NOINLINE static void FreeInUnknownRoot(void* object, Hint... hint);
  // |object| must be a non-null pointer.
  PA_ALWAYS_INLINE static PartitionRoot* GetRootFromAddressInFirstSuperpage(
      void* object);

  PA_NOINLINE static PartitionRoot* GetRootFromAddress(void* object);

  template <FreeFlags flags, FreeHint... Hint>
  PA_ALWAYS_INLINE void FreeNoHooksImmediate(SlotStart slot_start,
                                             SlotSpanMetadata* slot_span,
                                             Hint... hint);
  // Immediately frees the pointer bypassing the quarantine. `slot_start` is the
  // beginning of the slot that contains `object`.
  template <FreeFlags flags, FreeHint... Hint>
  PA_ALWAYS_INLINE void FreeNoHooksImmediateInternal(
      SlotStart slot_start,
      SlotSpanMetadata* slot_span,
      internal::BucketSizeDetails size_details,
      Hint... hint);

  // Since this is primarily used internally, it does not check for
  // Checked Span's "smuggled requested size" (4 bytes), returning the
  // _entire_ usable size of the slot. This is fine for
  // 1. accounting purposes or
  // 2. zapping (i.e. the allocation is dead and / or dangling), and
  //    further Checked Spans pointing at this are bogus anyway.
  //
  // Prefer the override with `BucketSizeDetails` if one is available:
  // this can avoid touching the `SlotSpanMetadata`, improving
  // performance.
  PA_ALWAYS_INLINE size_t
  GetSlotUsableSize(const SlotSpanMetadata* slot_span) const;
  PA_ALWAYS_INLINE size_t
  GetSlotUsableSize(internal::BucketSizeDetails size_details,
                    const SlotSpanMetadata* slot_span) const;

  // Note: this static method is the most friendly to external callers.
  // It always defaults to checking for Checked Span's "smuggled
  // requested size" (4 bytes) and subtracting if necessary.
  PA_NOINLINE static size_t GetExternalUsableSize(const void* ptr);

  PA_ALWAYS_INLINE PageAccessibilityConfiguration
  GetPageAccessibility(bool request_tagging) const;
  PA_ALWAYS_INLINE PageAccessibilityConfiguration
      PageAccessibilityWithThreadIsolationIfEnabled(
          PageAccessibilityConfiguration::Permissions) const;

  PA_ALWAYS_INLINE size_t
  AllocationCapacityFromSlotStart(UntaggedSlotStart slot_start) const;
  PA_NOINLINE size_t AllocationCapacityFromRequestedSize(size_t size) const;

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  PA_ALWAYS_INLINE internal::InSlotMetadata*
  InSlotMetadataPointerFromObjectForTesting(void* object) const;
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  PA_NOINLINE size_t GetSlotSizeForTesting(const void* object) const;

  [[nodiscard]] PA_ALWAYS_INLINE bool IsMemoryTaggingEnabled() const;
  [[nodiscard]] PA_ALWAYS_INLINE bool ShouldTagSlotsOfSize(
      size_t slot_size) const;
  [[nodiscard]] PA_ALWAYS_INLINE TagViolationReportingMode
  memory_tagging_reporting_mode() const;

  // Frees memory from this partition, if possible, by decommitting pages or
  // even entire slot spans. `flags` is an OR of base::PartitionPurgeFlags.
  // Caller is responsible to persist `purge_state` when calling this
  // periodically.
  // For single-time use, prefer one-param version.
  // Returns what was freed, see PurgeResult. Callers that do not care about
  // the outcome can ignore it.
  PA_NOINLINE PurgeResult PurgeMemory(int flags, PurgeState& purge_state);
  PA_NOINLINE PurgeResult PurgeMemory(int flags);

  // Reduces the size of the empty slot spans ring, until the dirty size is <=
  // |limit|.
  void ShrinkEmptySlotSpansRing(size_t limit)
      PA_EXCLUSIVE_LOCKS_REQUIRED(internal::PartitionRootLock(this));

  void DumpStats(const char* partition_name,
                 bool is_light_dump,
                 bool populate_discardable_bytes,
                 PartitionStatsDumper* partition_stats_dumper);

  PA_NOINLINE static void DumpIntendedLeakStats(PartitionStatsDumper* dumper);
  PA_NOINLINE static void ClearIntendedLeakStatsForTesting();

  static void DeleteForTesting(PartitionRoot* partition_root);
  void ResetForTesting(bool allow_leaks);
  void ResetBookkeepingForTesting();
  void SetGlobalEmptySlotSpanRingIndexForTesting(int16_t index);

  PA_ALWAYS_INLINE BucketDistribution GetBucketDistribution() const;

  static uint16_t SizeToBucketIndex(size_t size,
                                    BucketDistribution bucket_distribution);

  PA_ALWAYS_INLINE internal::BucketSizeDetails SlotSpanToBucketSizeDetails(
      const SlotSpanMetadata* slot_span) const;

  PA_ALWAYS_INLINE internal::BucketSizeDetails SizeToBucketSizeDetails(
      size_t requested_size,
      const SlotSpanMetadata* slot_span) const;

  PA_ALWAYS_INLINE void FreeInSlotSpan(SlotStart slot_start,
                                       SlotSpanMetadata* slot_span)
      PA_EXCLUSIVE_LOCKS_REQUIRED(internal::PartitionRootLock(this));

  // Frees memory, with |slot_start| as returned by |RawAlloc()|.
  PA_ALWAYS_INLINE void RawFree(SlotStart slot_start,
                                SlotSpanMetadata* slot_span)
      PA_LOCKS_EXCLUDED(internal::PartitionRootLock(this));

  PA_ALWAYS_INLINE void RawFreeWithThreadCache(
      SlotStart slot_start,
      internal::BucketSizeDetails size_details,
      SlotSpanMetadata* slot_span);
  PA_ALWAYS_INLINE void RawFreeWithThreadCache(
      SlotStart slot_start,
      internal::BucketSizeDetails size_details,
      SlotSpanMetadata* slot_span,
      internal::ThreadCache* thread_cache,
      uint16_t active_bucket_count);

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  // Sets a new MTE tag on the slot and returns the newly tagged `SlotStart`.
  // This must not be called when an object enters BRP quarantine because it
  // might cause a race with |raw_ptr|'s ref-count decrement.
  // (crbug.com/357526108)
  [[nodiscard]] PA_ALWAYS_INLINE SlotStart
  RetagSlotIfNeeded(SlotStart slot_start, size_t slot_size);
#endif

  // This is safe to do because we are switching to a bucket distribution with
  // more buckets_, meaning any allocations we have done before the switch are
  // guaranteed to have a bucket under the new distribution when they are
  // eventually deallocated. We do not need synchronization here.
  PA_NOINLINE void SwitchToDenserBucketDistribution();
  // Switching back to the less dense bucket distribution is ok during tests.
  // At worst, we end up with deallocations that are sent to a bucket that we
  // cannot allocate from, which will not cause problems besides wasting
  // memory.
  PA_NOINLINE void ResetBucketDistributionForTesting();

  PA_NOINLINE internal::ThreadCache* thread_cache_for_testing() const;

  size_t get_total_size_of_committed_pages() const;
  size_t get_max_size_of_committed_pages() const;

  size_t get_total_size_of_allocated_bytes() const;

  size_t get_max_size_of_allocated_bytes() const;

  PA_ALWAYS_INLINE bool allow_giga_allocations() const {
    return settings_.allow_giga_allocations;
  }

  template <AllocFlags flags>
  PA_ALWAYS_INLINE size_t GetMaxAllocationSize() const {
    if constexpr (ContainsFlags(flags, AllocFlags::kAllowGigaAllocations)) {
      if (settings_.allow_giga_allocations) {
        return MaxGigaAllocationSize();
      }
    }
    return MaxAllocationSize();
  }

  internal::pool_handle ChoosePool() const;
#if PA_BUILDFLAG(HAS_64_BIT_POINTERS)
  PA_ALWAYS_INLINE const internal::PoolOffsetLookup& GetOffsetLookup() const;
#endif  // PA_BUILDFLAG(HAS_64_BIT_POINTERS)
  PA_ALWAYS_INLINE const internal::ReservationOffsetTable&
  GetReservationOffsetTable() const;

  PA_ALWAYS_INLINE static PAGE_ALLOCATOR_CONSTANTS_DECLARE_CONSTEXPR size_t
  GetDirectMapMetadataAndGuardPagesSize();

  PA_ALWAYS_INLINE static PAGE_ALLOCATOR_CONSTANTS_DECLARE_CONSTEXPR size_t
  GetDirectMapSlotSize(size_t raw_size);

  PA_ALWAYS_INLINE static size_t GetDirectMapReservationSize(
      size_t padded_raw_size);

  PA_ALWAYS_INLINE bool IsDirectMapped(
      partition_alloc::internal::SlotSpanMetadata* slot_span) const;

  PA_ALWAYS_INLINE size_t AdjustSize0IfNeeded(size_t size) const;

  // Adjusts the size by adding extras. Also include the 0->1 adjustment if
  // needed. Crashes on overflow.
  PA_ALWAYS_INLINE size_t AdjustSizeForExtrasAdd(size_t size) const;

  // Adjusts the size by subtracing extras. Doesn't include the 0->1 adjustment,
  // which leads to an asymmetry with AdjustSizeForExtrasAdd, but callers of
  // AdjustSizeForExtrasSubtract either expect the adjustment to be included, or
  // are indifferent.
  PA_ALWAYS_INLINE size_t AdjustSizeForExtrasSubtract(size_t size) const;

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT) || \
    PA_BUILDFLAG(USE_ASAN_BACKUP_REF_PTR)
  PA_ALWAYS_INLINE bool brp_enabled() const;
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT) ||
        // PA_BUILDFLAG(USE_ASAN_BACKUP_REF_PTR)

  // When a SlotSpan becomes empty, the allocator tries to avoid reusing it
  // immediately, to help with fragmentation. At this point, it becomes dirty
  // committed memory, which we want to minimize. This could be decommitted
  // immediately, but that would imply doing a lot of system calls. In
  // particular, for single-slot SlotSpans, a malloc() / free() loop would cause
  // a *lot* of system calls.
  //
  // As an intermediate step, empty SlotSpans are placed into a per-partition
  // global ring buffer, giving the newly-empty SlotSpan a chance to be reused
  // before getting decommitted. A new entry (i.e. a newly empty SlotSpan)
  // taking the place used by a previous one will lead the previous SlotSpan to
  // be decommitted immediately, provided that it is still empty.
  //
  // Increasing the ring size means giving more time for reuse to happen, at the
  // cost of possibly increasing peak committed memory usage (and increasing the
  // size of PartitionRoot a bit, since the ring buffer is there). Note that the
  // ring buffer doesn't necessarily contain an empty SlotSpan, as SlotSpans are
  // *not* removed from it when reused. So the ring buffer really is a buffer
  // of *possibly* empty SlotSpans.
  //
  // In all cases, PartitionRoot::PurgeMemory() with the
  // PurgeFlags::kDecommitEmptySlotSpans flag will eagerly decommit all entries
  // in the ring buffer, so with periodic purge enabled, this typically happens
  // every few seconds.
  PA_NOINLINE void AdjustSlotSpanRing(int16_t ring_size, int dirty_bytes_shift);

  // To make tests deterministic, it is necessary to uncap the amount of memory
  // waste incurred by empty slot spans. Otherwise, the size of various
  // freelists, and committed memory becomes harder to reason about (and
  // brittle) with a single thread, and non-deterministic with several.
  void UncapEmptySlotSpanMemoryForTesting() {
    max_empty_slot_spans_dirty_bytes_shift_ = 0;
  }

  // Enables/disables the sorting of active slot spans in PurgeMemory().
  static void SetSortActiveSlotSpansEnabled(bool new_value);

  // Sets the minimum number of bytes worth of slots provisioned at once when
  // a slot span runs out of provisioned slots. With lazy commit (Windows),
  // this is also the granularity at which slot span memory is committed, so a
  // larger value means fewer `VirtualAlloc(MEM_COMMIT)` system calls (each of
  // which is made with the partition lock held) at the cost of committing
  // slightly more memory ahead of time. Values <= `SystemPageSize()` (the
  // default) mean "one system page at a time". The value is capped by the
  // slot span size.
  static void SetMinProvisioningSize(size_t new_value);
  PA_ALWAYS_INLINE static size_t GetMinProvisioningSize() {
    return min_provisioning_size_.load(std::memory_order_relaxed);
  }

  PA_NOINLINE void ReconfigureSchedulerLoopQuarantineForCurrentThread(
      const internal::SchedulerLoopQuarantineConfig& config);
  // Activates the lazily configured SchedulerLoopQuarantine branch for the
  // current thread, if any.
  PA_NOINLINE void ActivateSchedulerLoopQuarantineForCurrentThread();

#if PA_CONFIG(MOVE_METADATA_OUT_OF_GIGACAGE)
  PA_ALWAYS_INLINE std::ptrdiff_t MetadataOffset() const;
#else
  PA_ALWAYS_INLINE
  PAGE_ALLOCATOR_CONSTANTS_DECLARE_CONSTEXPR
  size_t MetadataOffset() const;
#endif  // PA_CONFIG(MOVE_METADATA_OUT_OF_GIGACAGE)

  // Returns `slot_size` of the bucket for `requested_size` memory allocation.
  PA_NOINLINE size_t
  GetSlotSizeFromRequestedSizeForTesting(size_t requested_size) const;

  PA_ALWAYS_INLINE bool IsSchedulerLoopQuarantineTarget(
      internal::BucketSizeDetails size_details);

  PA_ALWAYS_INLINE const internal::SchedulerLoopQuarantineConfig&
  GetThreadBoundSchedulerLoopQuarantineConfigForTesting() const {
    return settings_.scheduler_loop_quarantine_thread_local_config;
  }

 private:
  static inline bool sort_active_slot_spans_ = false;
  static inline std::atomic<size_t> min_provisioning_size_ = 0;

  // `hint` are the caller's `FreeHint`s, if it passed any.
  template <FreeFlags flags = FreeFlags::kNone, FreeHint... Hint>
  PA_ALWAYS_INLINE void FreeInlineInternal(void* object, Hint... hint);
  template <FreeFlags flags = FreeFlags::kNone, FreeHint... Hint>
  PA_ALWAYS_INLINE static void FreeInlineInUnknownRoot(void* object,
                                                       Hint... hint);

  // What `FreeInlineInternal()` does after `FreeProlog()`: frees a non-null
  // `object`. `hint` are the caller's `FreeHint`s, if it passed any.
  template <FreeFlags flags = FreeFlags::kNone, FreeHint... Hint>
  PA_ALWAYS_INLINE void FreeAfterProlog(void* object, Hint... hint);

  // What `ReallocInline()` does for a non-null `ptr` and a valid, non-zero
  // `new_size`: resizes `ptr` in place if it can, and moves it otherwise.
  template <AllocFlags alloc_flags, FreeFlags free_flags>
  PA_ALWAYS_INLINE void* ReallocInPlaceOrMove(void* ptr,
                                              size_t new_size,
                                              const char* type_name);
  // Allocates the object a reallocation moves to: `size` bytes from `root`,
  // with the reallocation's `alloc_flags`. Returns null only with
  // `AllocFlags::kReturnNull`.
  template <AllocFlags alloc_flags>
  PA_ALWAYS_INLINE static void* AllocForRealloc(PartitionRoot* root,
                                                size_t size,
                                                const char* type_name);

  // Common path of Free() and FreeInUnknownRoot(). Returns
  // true if the caller should return immediately.
  template <FreeFlags flags>
  PA_ALWAYS_INLINE static bool FreeProlog(void* object,
                                          const PartitionRoot* root);

  // Returns true if PartitionAllocHook overrides the memory deallocation.
  template <FreeFlags flags>
  PA_ALWAYS_INLINE static bool FreeObserverAndFilterFreeOverrideHook(
      void* object,
      const PartitionRoot* root);

  // Returns whether a |bucket| from |this| root is direct-mapped. This function
  // does not touch |bucket|, contrary to  PartitionBucket::is_direct_mapped().
  //
  // This is meant to be used in hot paths, and particularly *before* going into
  // the thread cache fast path. Indeed, real-world profiles show that accessing
  // an allocation's bucket is responsible for a sizable fraction of *total*
  // deallocation time. This can be understood because
  // - All deallocations have to access the bucket to know whether it is
  //   direct-mapped. If not (vast majority of allocations), it can go through
  //   the fast path, i.e. thread cache.
  // - The bucket is relatively frequently written to, by *all* threads
  //   (e.g. every time a slot span becomes full or empty), so accessing it will
  //   result in some amount of cacheline ping-pong.
  PA_ALWAYS_INLINE bool IsDirectMappedBucket(const Bucket* bucket) const;

  // Same as |Alloc()|, but allows specifying |slot_span_alignment|. It
  // has to be a multiple of partition page size, greater than 0 and no greater
  // than kMaxSupportedAlignment. If it equals exactly 1 partition page, no
  // special action is taken as PartitionAlloc naturally guarantees this
  // alignment, otherwise a sub-optimal allocation strategy is used to
  // guarantee the higher-order alignment.
  template <AllocFlags flags>
  PA_ALWAYS_INLINE AllocInternalResult AllocInternal(size_t requested_size,
                                                     size_t alignment,
                                                     const char* type_name);
  // Returns true if allocation override hooks is enabled and the hook overrides
  // the memory allocation. In the case, the allocated memory is returned via
  // `out`. Otherwise, returns false.
  template <AllocFlags flags>
  PA_ALWAYS_INLINE bool FilterAllocationOverrideHook(size_t requested_size,
                                                     size_t alignment,
                                                     const char* type_name,
                                                     AllocInternalResult* out);
#if PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
  // Returns true if memory tools overrides the memory allocation. Otherwise,
  // returns false. In the case, the allocated memory is returned via
  // `out`. Otherwise, returns false.
  template <AllocFlags flags>
  PA_ALWAYS_INLINE bool FilterAllocationMemoryToolOverride(
      size_t requested_size,
      size_t alignment,
      const char* type_name,
      AllocInternalResult* out);
#endif  //  PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)

  // Same as |AllocInternal()|, but don't handle allocation hooks.
  template <AllocFlags flags = AllocFlags::kNone>
  PA_ALWAYS_INLINE AllocInternalResult
  AllocInternalNoHooks(size_t requested_size, size_t slot_span_alignment);
  // Allocates a memory slot, without initializing extras.
  //
  // - |flags| are as in Alloc().
  // - |raw_size| accommodates for extras on top of Alloc()'s
  //   |requested_size|.
  // - |usable_size|, |slot_and_size| and |is_already_zeroed| are returned in
  //   |RawAllocResult|.
  //   Note, |usable_size| is guaranteed to be no smaller than Alloc()'s
  //   |requested_size|, and no larger than |slot_and_size.size|.
  template <AllocFlags flags>
  PA_ALWAYS_INLINE std::optional<RawAllocResult>
  RawAlloc(Bucket* bucket, size_t raw_size, size_t slot_span_alignment);
  template <AllocFlags flags>
  PA_ALWAYS_INLINE std::optional<RawAllocResult>
  AllocFromBucket(Bucket* bucket, size_t raw_size, size_t slot_span_alignment)
      PA_EXCLUSIVE_LOCKS_REQUIRED(internal::PartitionRootLock(this));

  // We use this to make MEMORY_TOOL_REPLACES_ALLOCATOR behave the same for max
  // size as other alloc code.
  template <AllocFlags flags>
  PA_ALWAYS_INLINE bool AllocWithMemoryToolProlog(size_t size);

  bool TryReallocInPlaceForNormalBuckets(void* object,
                                         SlotSpanMetadata* slot_span,
                                         size_t new_size)
      PA_LOCKS_EXCLUDED(internal::PartitionRootLock(this),
                        thread_cache_construction_lock_);
  bool TryReallocInPlaceForDirectMap(SlotSpanMetadata* slot_span,
                                     size_t requested_size)
      PA_EXCLUSIVE_LOCKS_REQUIRED(internal::PartitionRootLock(this));
  void DecommitEmptySlotSpans()
      PA_EXCLUSIVE_LOCKS_REQUIRED(internal::PartitionRootLock(this));
  PA_ALWAYS_INLINE void RawFreeLocked(SlotStart slot_start,
                                      SlotSpanMetadata* slot_span)
      PA_EXCLUSIVE_LOCKS_REQUIRED(internal::PartitionRootLock(this));
  internal::ThreadCache* MaybeInitThreadCache()
      PA_LOCKS_EXCLUDED(thread_cache_construction_lock_);
  internal::ThreadCache* ForceInitThreadCache()
      PA_LOCKS_EXCLUDED(thread_cache_construction_lock_);

  struct ActiveThreadCache {
    internal::ThreadCache* thread_cache = nullptr;
    uint16_t active_bucket_count = 0;
  };

  // Returns the current thread's active `ThreadCache` together with its loaded
  // `active_bucket_count_` (avoiding a second atomic load on fast paths), or
  // `{nullptr, 0}` if thread cache is disabled or unavailable.
  PA_ALWAYS_INLINE ActiveThreadCache GetActiveThreadCache() const;
  PA_ALWAYS_INLINE ActiveThreadCache GetOrCreateActiveThreadCache();
  // May return nullptr if thread cache is disabled or unavailable.
  PA_ALWAYS_INLINE internal::ThreadCache* GetOrCreateThreadCache();
  PA_ALWAYS_INLINE internal::ThreadCache* GetThreadCache();
  // Similar to `GetOrCreateThreadCache()`, but this creates a new thread cache
  // with `ForceInitThreadCache()`. This can be slow since it acquires a lock,
  // and hence with a risk of deadlock.
  // Must NOT be used inside (de)allocation code path.
  PA_ALWAYS_INLINE internal::ThreadCache* EnsureThreadCache();

  PA_ALWAYS_INLINE internal::SchedulerLoopQuarantineRoot<
      internal::PartitionAllocQuarantineTraits>&
  GetSchedulerLoopQuarantineRoot();

  PA_ALWAYS_INLINE void SchedulerLoopQuarantine(
      SlotStart slot_start,
      SlotSpanMetadata* slot_span,
      internal::BucketSizeDetails size_details);

  PA_ALWAYS_INLINE AllocationNotificationData
  CreateAllocationNotificationData(void* object,
                                   size_t size,
                                   const char* type_name,
                                   AllocFlags flags) const;
  PA_ALWAYS_INLINE static FreeNotificationData
  CreateDefaultFreeNotificationData(void* address);
  PA_ALWAYS_INLINE FreeNotificationData
  CreateFreeNotificationData(void* address) const;

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  PA_NOINLINE void QuarantineForBrp(const SlotSpanMetadata* slot_span,
                                    SlotStart slot_start);
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

  static void Zap(SlotStart slot_start,
                  SlotSpanMetadata* slot_span,
                  uint32_t type_id);
  static void RecordLeakSizePerTypeId(uint32_t type_id, size_t slot_size);
  // Internally used for recording leak size per typeid.
  static internal::Lock& GetLeakSizeMapLock();

#if PA_CONFIG(USE_PARTITION_ROOT_ENUMERATOR)
  static internal::Lock& GetEnumeratorLock();

  PartitionRoot* PA_GUARDED_BY(GetEnumeratorLock()) next_root = nullptr;
  PartitionRoot* PA_GUARDED_BY(GetEnumeratorLock()) prev_root = nullptr;

  friend class internal::PartitionRootEnumerator;
#endif  // PA_CONFIG(USE_PARTITION_ROOT_ENUMERATOR)

  std::atomic<uint64_t> intended_leak_size_;

  friend class internal::QuarantineCoordinator;
  friend class internal::ThreadCache;
  template <internal::QuarantineTarget>
  friend class internal::BatchFreeQueue;
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  friend class internal::InSlotMetadata;
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  template <bool, internal::QuarantineTarget, typename Traits>
  friend class internal::SchedulerLoopQuarantineBranch;
  friend struct internal::PartitionAllocQuarantineTraits::AllocatorInterface;
};

PA_ALWAYS_INLINE bool PartitionRoot::IsMemoryTaggingEnabled() const {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  return settings_.memory_tagging_enabled_;
#else
  return false;
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)
}

PA_ALWAYS_INLINE bool PartitionRoot::ShouldTagSlotsOfSize(
    size_t slot_size) const {
  return IsMemoryTaggingEnabled() &&
         slot_size <= internal::kMaxMemoryTaggingSize;
}

PA_ALWAYS_INLINE TagViolationReportingMode
PartitionRoot::memory_tagging_reporting_mode() const {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  return settings_.memory_tagging_reporting_mode_;
#else
  return TagViolationReportingMode::kUndefined;
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)
}

#include "partition_alloc/internal/partition_root_exports.h"

#if PA_BUILDFLAG(IS_APPLE) && PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
void PartitionAllocMallocHookOnBeforeForkInParent();
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
void PartitionAllocMallocHookOnAfterForkInParent();
PA_COMPONENT_EXPORT(PARTITION_ALLOC)
void PartitionAllocMallocHookOnAfterForkInChild();
#endif  // PA_BUILDFLAG(IS_APPLE) && PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

}  // namespace partition_alloc

#endif  // PARTITION_ALLOC_PARTITION_ROOT_H_
