// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PARTITION_ALLOC_PARTITION_ADDRESS_SPACE_H_
#define PARTITION_ALLOC_PARTITION_ADDRESS_SPACE_H_

#include <bit>
#include <cstddef>

#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/page_allocator_constants.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/component_export.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_config.h"
#include "partition_alloc/partition_alloc_public_constants.h"
#include "partition_alloc/thread_isolation/alignment.h"
#include "partition_alloc/thread_isolation/pkey.h"
#include "partition_alloc/untagged_addr.h"
#include "partition_alloc/zero_segment.h"

#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
#include "partition_alloc/thread_isolation/thread_isolation.h"
#endif

#if PA_CONFIG(MOVE_METADATA_OUT_OF_GIGACAGE)
#include <array>
#endif

#if PA_BUILDFLAG(IS_FUCHSIA)
#include <lib/zx/vmar.h>
#include <zircon/types.h>
#endif

// The feature is not applicable to 32-bit address space.
#if PA_BUILDFLAG(HAS_64_BIT_POINTERS)

namespace partition_alloc {

namespace internal {

// Utility class to calculate offset within a known pool.
class PA_COMPONENT_EXPORT(PARTITION_ALLOC) PoolOffsetLookup {
 public:
  // Under default-constructed values all lookup will hit DCHECK.
  PoolOffsetLookup()
      : base_address_(0), base_mask_(static_cast<uintptr_t>(-1)) {}

  [[nodiscard]] PA_ALWAYS_INLINE uintptr_t
  GetOffset(tagging::UntaggedAddr address) const {
    PA_DCHECK(Includes(address));
    return address.value() & ~base_mask_;
  }

  // Compresses `ptr` into a pool offset while preserving its pointer tag bits.
  [[nodiscard]] PA_ALWAYS_INLINE uintptr_t GetTaggedOffset(void* ptr) const {
    auto [address, tag] = tagging::SplitTag(ptr);
#if PA_X86_DCHECK_POISON_TOP_BYTE
    if (address && tag == 0) {
      tag = tagging::kX86DcheckPoisonTag;
    }
#endif
    PA_DCHECK(Includes(address));
    const uintptr_t offset = address.value() & ~base_mask_;
    return static_cast<uintptr_t>(tagging::SlotTagSpec::Attach(offset, tag));
  }

  [[nodiscard]] PA_ALWAYS_INLINE void* GetPointer(
      uintptr_t tagged_offset) const {
    PA_DCHECK(IsValidTaggedOffset(tagged_offset));
    const uintptr_t offset =
        static_cast<uintptr_t>(tagging::SlotTagSpec::Strip(tagged_offset));
    const uint8_t tag = tagging::SlotTagSpec::Extract(tagged_offset);
    return (tagging::UntaggedAddr::FromUntaggedValue(base_address_) + offset)
        .WithTag(tag);
  }

  // Determines if a given address belongs to address range for this pool.
  [[nodiscard]] PA_ALWAYS_INLINE bool Includes(
      tagging::UntaggedAddr address) const {
    return (address.value() & base_mask_) == base_address_;
  }

  // Ensures that a given offset does not contain bits in the pool base mask or
  // non-tag upper bits.
  [[nodiscard]] PA_ALWAYS_INLINE bool IsValidTaggedOffset(
      uintptr_t tagged_offset) const {
    return (tagged_offset & (base_mask_ | tagging::kTopByteMask) &
            ~tagging::SlotTagSpec::kTagMask) == 0;
  }

 private:
  PoolOffsetLookup(uintptr_t base_address, uintptr_t base_mask)
      : base_address_(base_address), base_mask_(base_mask) {}

  uintptr_t base_address_;
  uintptr_t base_mask_;

  friend class PartitionAddressSpace;
};

// Manages PartitionAlloc address space, which is split into pools.
// See `glossary.md`.
class PA_COMPONENT_EXPORT(PARTITION_ALLOC) PartitionAddressSpace {
 public:
  // Represents pool-specific information about a given address.
  struct PoolInfo {
    pool_handle handle;
    uintptr_t base;
    uintptr_t base_mask;
    uintptr_t offset;
  };

#if PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
  PA_ALWAYS_INLINE static uintptr_t CorePoolBaseMask() {
    return setup_.core_pool_base_mask_;
  }
#else
  PA_ALWAYS_INLINE static constexpr uintptr_t CorePoolBaseMask() {
    return kCorePoolBaseMask;
  }
#endif

  PA_ALWAYS_INLINE static PoolInfo GetPoolInfo(tagging::UntaggedAddr address);
  PA_ALWAYS_INLINE static constexpr size_t ConfigurablePoolMaxSize() {
    return kConfigurablePoolMaxSize;
  }
  PA_ALWAYS_INLINE static constexpr size_t ConfigurablePoolMinSize() {
    return kConfigurablePoolMinSize;
  }

  PA_ALWAYS_INLINE static PoolOffsetLookup GetOffsetLookup(pool_handle pool);

  // Initialize pools (except for the configurable one).
  //
  // This function must only be called from the main thread.
  static void Init();
  // Configuration for initializing the ConfigurablePool via
  // InitConfigurablePool().
  struct ConfigurablePoolConfig {
    // Base address of the pre-reserved address space region. Must be non-zero
    // and aligned to `size`.
    uintptr_t pool_base = 0;
    // Size of the pool in bytes. Must be a power of two within
    // [kConfigurablePoolMinSize, kConfigurablePoolMaxSize].
    size_t size = 0;
    // Memory protection key to tag the pool with so freed regions are
    // re-tagged upon decommit, or `kInvalidPkey` if none.
    int pkey = kInvalidPkey;
#if PA_BUILDFLAG(IS_FUCHSIA)
    // VMAR handle in which the pool's backing VMO is mapped (for example, a
    // child VMAR backing the V8 Sandbox). Must be valid; the caller retains
    // ownership and must keep the handle valid while the pool is initialized.
    zx::unowned_vmar vmar = zx::vmar::root_self();
#endif
  };

  // Initializes the ConfigurablePool using `config`.
  //
  // Must only be called from the main thread.
  static void InitConfigurablePool(const ConfigurablePoolConfig& config);

  // Forwards to InitConfigurablePool(const ConfigurablePoolConfig&).
  // TODO(crbug.com/42050478): Remove once callers migrate to
  // ConfigurablePoolConfig.
  static void InitConfigurablePool(uintptr_t pool_base,
                                   size_t size,
                                   int pkey = kInvalidPkey) {
    InitConfigurablePool(ConfigurablePoolConfig{
        .pool_base = pool_base,
        .size = size,
        .pkey = pkey,
    });
  }
#if PA_BUILDFLAG(IS_FUCHSIA)
  PA_ALWAYS_INLINE static zx::unowned_vmar GetConfigurablePoolVmar() {
    PA_DCHECK(setup_.configurable_pool_vmar_ != ZX_HANDLE_INVALID);
    return zx::unowned_vmar(setup_.configurable_pool_vmar_);
  }
#endif  // PA_BUILDFLAG(IS_FUCHSIA)
#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
  static void InitThreadIsolatedPool(ThreadIsolationOption thread_isolation);
  static void UninitThreadIsolatedPoolForTesting();
#endif
  static void UninitForTesting();
  static void UninitConfigurablePoolForTesting();

  PA_ALWAYS_INLINE static bool IsInitialized();

  PA_ALWAYS_INLINE static size_t GetZeroSegmentSize() {
    return ZeroSegment::GetSize();
  }

  PA_ALWAYS_INLINE static bool IsConfigurablePoolInitialized();

#if PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
  PA_ALWAYS_INLINE static bool IsCorePoolSizeReduced() {
    return is_core_pool_size_reduced_;
  }
#endif

#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
  PA_ALWAYS_INLINE static bool IsThreadIsolatedPoolInitialized() {
    return setup_.thread_isolated_pool_base_address_ !=
           kUninitializedPoolBaseAddress;
  }
#endif

  // Returns false for nullptr.
  PA_ALWAYS_INLINE static bool IsInRegularPool(tagging::UntaggedAddr address) {
#if PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
    const uintptr_t regular_pool_base_mask = setup_.core_pool_base_mask_;
#else
    constexpr uintptr_t regular_pool_base_mask = kCorePoolBaseMask;
#endif
    return (address.value() & regular_pool_base_mask) ==
           setup_.regular_pool_base_address_;
  }

  PA_ALWAYS_INLINE static uintptr_t RegularPoolBase();
  // Returns false for nullptr.
  PA_ALWAYS_INLINE static bool IsInBRPPool(tagging::UntaggedAddr address) {
#if PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
    const uintptr_t brp_pool_base_mask = setup_.core_pool_base_mask_;
#else
    constexpr uintptr_t brp_pool_base_mask = kCorePoolBaseMask;
#endif
    return (address.value() & brp_pool_base_mask) ==
           setup_.brp_pool_base_address_;
  }

#if PA_CONFIG(MOVE_METADATA_OUT_OF_GIGACAGE)
  PA_ALWAYS_INLINE static uintptr_t BRPPoolBase();
#endif  // PA_CONFIG(MOVE_METADATA_OUT_OF_GIGACAGE)

  // Checks whether the address belongs to either regular or BRP pool.
  // Returns false for nullptr.
  PA_ALWAYS_INLINE static bool IsInCorePools(tagging::UntaggedAddr address) {
#if PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
    const uintptr_t core_pools_base_mask = setup_.glued_pools_base_mask_;
#else
    // The BRP pool is placed at the end of the regular pool, effectively
    // forming one virtual pool of a twice bigger size. Adjust the mask
    // appropriately.
    constexpr uintptr_t core_pools_base_mask = kCorePoolBaseMask << 1;
#endif  // PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
    bool ret = (address.value() & core_pools_base_mask) ==
               setup_.regular_pool_base_address_;
    PA_DCHECK(ret == (IsInRegularPool(address) || IsInBRPPool(address)));
    return ret;
  }

#if PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
  PA_ALWAYS_INLINE static size_t CorePoolsSize() { return CorePoolSize() * 2; }
#else
  PA_ALWAYS_INLINE static constexpr size_t CorePoolsSize() {
    return CorePoolSize() * 2;
  }
#endif  // PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)

  PA_ALWAYS_INLINE static uintptr_t OffsetInBRPPool(
      tagging::UntaggedAddr address);
  // Returns false for nullptr.
  PA_ALWAYS_INLINE static bool IsInConfigurablePool(
      tagging::UntaggedAddr address) {
    return (address.value() & setup_.configurable_pool_base_mask_) ==
           setup_.configurable_pool_base_address_;
  }

  PA_ALWAYS_INLINE static uintptr_t ConfigurablePoolBase();

#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
  // Returns false for nullptr.
  PA_ALWAYS_INLINE static bool IsInThreadIsolatedPool(
      tagging::UntaggedAddr address) {
    return (address.value() & kThreadIsolatedPoolBaseMask) ==
           setup_.thread_isolated_pool_base_address_;
  }
#endif

#if PA_CONFIG(MOVE_METADATA_OUT_OF_GIGACAGE)
  // The MetadataRegionSize() returns the size of address space of metadata.
  // The address space contains all metadata for all pools (i.e. regular, brp,
  // and configurable pools).
#if PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
  PA_ALWAYS_INLINE static size_t MetadataRegionSize();
#else
  PA_ALWAYS_INLINE static constexpr size_t MetadataRegionSize();
#endif

  // Returns a metadata offset. SuperPage address plus the offset contains
  // the metadata for the SuperPage.
  PA_ALWAYS_INLINE static std::ptrdiff_t MetadataOffset(pool_handle pool);

  PA_ALWAYS_INLINE static std::ptrdiff_t MetadataOffsetFromAddr(
      tagging::UntaggedAddr address);

  // TODO(crbug.com/40238514): Confirm we can use kConfigurablePoolMaxSize/4
  // for iOS and confirm iOS EarlyGrey tests pass when the external  metadata
  // is enabled, since IIRC iOS limits virtual address space too.
  static_assert(
      !PA_BUILDFLAG(IS_IOS),
      "kConfigurablePoolMaxSize is too large to run iOS EarlyGrey tests, "
      "because the test process cannot use an extended virtual address space. "
      "Temporarily disable ExternalMetadata feature on iOS");

#if PA_BUILDFLAG(DCHECKS_ARE_ON)
  PA_ALWAYS_INLINE static bool IsInMetadataRegion(uintptr_t address);
#endif  // PA_BUILDFLAG(DCHECKS_ARE_ON)

  PA_ALWAYS_INLINE static pool_handle GetPoolHandle(
      tagging::UntaggedAddr address);

  static void InitMetadataRegionAndOffsets();
#endif  // PA_CONFIG(MOVE_METADATA_OUT_OF_GIGACAGE)

  // PartitionAddressSpace is static_only class.
  PartitionAddressSpace() = delete;
  PartitionAddressSpace(const PartitionAddressSpace&) = delete;
  void* operator new(size_t) = delete;
  void* operator new(size_t, void*) = delete;

#if PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
 private:
  static bool IsIOSTestProcess();
  static bool is_core_pool_size_reduced_;

 public:
  PA_ALWAYS_INLINE static size_t CorePoolSize() {
    if (IsIOSTestProcess()) {
      return kCorePoolSizeForIOSTestProcess;
    }
    if (is_core_pool_size_reduced_) {
      return kCorePoolSizeForIOSReducedPoolSize;
    }
    return kCorePoolSize;
  }
#else
  // The pool sizes should be as large as maximum whenever possible.
  PA_ALWAYS_INLINE static constexpr size_t CorePoolSize() {
    return kCorePoolSize;
  }
#endif  // PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)

  // Almost always equals to `CorePoolSize()`, except on iOS.
  // Guaranteed to be a compile-time constant.
  PA_ALWAYS_INLINE static constexpr size_t CorePoolMaxSize() {
    return kCorePoolSize;
  }

#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
  PA_ALWAYS_INLINE static constexpr size_t ThreadIsolatedPoolSize() {
    return kThreadIsolatedPoolSize;
  }
#endif

 private:
  // On 64-bit systems, PA allocates from several contiguous, mutually disjoint
  // pools. The BRP pool is where all allocations have a BRP ref-count, thus
  // pointers pointing there can use a BRP protection against UaF. Allocations
  // in the other pools don't have that.
  //
  // Pool sizes have to be the power of two. Each pool will be aligned at its
  // own size boundary.
  //
  // NOTE! The BRP pool must be preceded by an inaccessible region. This is to
  // prevent a pointer to the end of a non-BRP-pool allocation from falling into
  // the BRP pool, thus triggering BRP mechanism and likely crashing. This
  // "forbidden zone" can be as small as 1B, but it's simpler to just reserve an
  // allocation granularity unit.
  //
  // The ConfigurablePool is an optional Pool that can be created inside an
  // existing mapping provided by the embedder. This Pool can be used when
  // certain PA allocations must be located inside a given virtual address
  // region. One use case for this Pool is V8 Sandbox, which requires that
  // ArrayBuffers be located inside of it.
  static constexpr size_t kCorePoolSize = kPoolMaxSize;
  static_assert(std::has_single_bit(kCorePoolSize));
#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
  static constexpr size_t kThreadIsolatedPoolSize = kGiB / 4;
  static_assert(std::has_single_bit(kThreadIsolatedPoolSize));
#endif
  static constexpr size_t kConfigurablePoolMaxSize = kPoolMaxSize;
  static constexpr size_t kConfigurablePoolMinSize = 1 * kGiB;
  static_assert(kConfigurablePoolMinSize <= kConfigurablePoolMaxSize);
  static_assert(std::has_single_bit(kConfigurablePoolMaxSize));
  static_assert(std::has_single_bit(kConfigurablePoolMinSize));

#if PA_BUILDFLAG(IS_IOS)

#if !PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
#error iOS is only supported with a dynamically sized GigaCase.
#endif
  // We can't afford pool sizes as large as kPoolMaxSize in iOS EarlGrey tests,
  // since the test process cannot use an extended virtual address space (see
  // crbug.com/1250788).
  static constexpr size_t kCorePoolSizeForIOSTestProcess = kGiB / 4;
  static_assert(kCorePoolSizeForIOSTestProcess < kCorePoolSize);
  static_assert(std::has_single_bit(kCorePoolSizeForIOSTestProcess));
  static constexpr size_t kCorePoolSizeForIOSReducedPoolSize =
      kCorePoolSize / 2;
  static_assert(kCorePoolSizeForIOSReducedPoolSize < kCorePoolSize);
  static_assert(std::has_single_bit(kCorePoolSizeForIOSReducedPoolSize));
#endif  // PA_BUILDFLAG(IS_IOS)

#if !PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
  // Masks used to easy determine belonging to a pool.
  static constexpr uintptr_t kCorePoolOffsetMask =
      static_cast<uintptr_t>(kCorePoolSize) - 1;
  static constexpr uintptr_t kCorePoolBaseMask = ~kCorePoolOffsetMask;
#endif  // !PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)

#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
  static constexpr uintptr_t kThreadIsolatedPoolOffsetMask =
      static_cast<uintptr_t>(kThreadIsolatedPoolSize) - 1;
  static constexpr uintptr_t kThreadIsolatedPoolBaseMask =
      ~kThreadIsolatedPoolOffsetMask;
#endif

  // This must be set to such a value that IsIn*Pool() always returns false when
  // the pool isn't initialized.
  static constexpr uintptr_t kUninitializedPoolBaseAddress =
      static_cast<uintptr_t>(-1);

  struct alignas(kPartitionCachelineSize) PA_THREAD_ISOLATED_ALIGN PoolSetup {
    // Before PartitionAddressSpace::Init(), no allocation are allocated from a
    // reserved address space. Therefore, set *_pool_base_address_ initially to
    // -1, so that PartitionAddressSpace::IsIn*Pool() always returns false.
    constexpr PoolSetup() = default;

    // Using a struct to enforce alignment and padding
    uintptr_t regular_pool_base_address_ = kUninitializedPoolBaseAddress;
    uintptr_t brp_pool_base_address_ = kUninitializedPoolBaseAddress;
    uintptr_t configurable_pool_base_address_ = kUninitializedPoolBaseAddress;
#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
    uintptr_t thread_isolated_pool_base_address_ =
        kUninitializedPoolBaseAddress;
#endif
#if PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
    uintptr_t core_pool_base_mask_ = 0;
    uintptr_t glued_pools_base_mask_ = 0;
#endif  // PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
    uintptr_t configurable_pool_base_mask_ = 0;
#if PA_BUILDFLAG(IS_FUCHSIA)
    zx_handle_t configurable_pool_vmar_ = ZX_HANDLE_INVALID;
#endif  // PA_BUILDFLAG(IS_FUCHSIA)
#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
    ThreadIsolationOption thread_isolation_;
#endif

#if PA_CONFIG(MOVE_METADATA_OUT_OF_GIGACAGE)
    std::array<std::ptrdiff_t, kMaxPoolHandle> offsets_to_metadata_ = {
        0, 0, 0, 0,
#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
        0,
#endif  // PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
    };
    uintptr_t metadata_region_start_ = kUninitializedPoolBaseAddress;
#if PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
    size_t metadata_region_size_ = 0;
#endif  // PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
#endif  // PA_CONFIG(MOVE_METADATA_OUT_OF_GIGACAGE)
  };
#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
  static_assert(sizeof(PoolSetup) % SystemPageSize() == 0,
                "PoolSetup has to fill a page(s)");
#else
  static_assert(sizeof(PoolSetup) % kPartitionCachelineSize == 0,
                "PoolSetup has to fill a cacheline(s)");
#endif

  // See the comment describing the address layout above.
  //
  // These are write-once fields, frequently accessed thereafter. Make sure they
  // don't share a cacheline with other, potentially writable data, through
  // alignment and padding.
  constinit static PoolSetup setup_;

#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
  // If we use thread isolation, we need to write-protect its metadata.
  // Allow the function to get access to the PoolSetup.
  friend void WriteProtectThreadIsolatedGlobals(ThreadIsolationOption);
#endif
};

}  // namespace internal

// Returns false for nullptr.
[[nodiscard]] PA_ALWAYS_INLINE bool IsManagedByPartitionAlloc(
    tagging::UntaggedAddr address) {
  // When ENABLE_BACKUP_REF_PTR_SUPPORT is off, BRP pool isn't used.
#if !PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  PA_DCHECK(!internal::PartitionAddressSpace::IsInBRPPool(address));
#endif

  return internal::PartitionAddressSpace::IsInCorePools(address)
#if PA_BUILDFLAG(ENABLE_THREAD_ISOLATION)
         || internal::PartitionAddressSpace::IsInThreadIsolatedPool(address)
#endif
         || internal::PartitionAddressSpace::IsInConfigurablePool(address);
}
[[nodiscard]] PA_ALWAYS_INLINE bool IsManagedByPartitionAlloc(
    uintptr_t address) {
  return IsManagedByPartitionAlloc(tagging::StripTag(address));
}

// Returns false for nullptr.
[[nodiscard]] PA_ALWAYS_INLINE bool IsManagedByPartitionAllocBRPPool(
    tagging::UntaggedAddr address) {
  return internal::PartitionAddressSpace::IsInBRPPool(address);
}
[[nodiscard]] PA_ALWAYS_INLINE bool IsManagedByPartitionAllocBRPPool(
    uintptr_t address) {
  return IsManagedByPartitionAllocBRPPool(tagging::StripTag(address));
}

}  // namespace partition_alloc

#endif  // PA_BUILDFLAG(HAS_64_BIT_POINTERS)

#endif  // PARTITION_ALLOC_PARTITION_ADDRESS_SPACE_H_
