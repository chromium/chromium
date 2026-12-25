// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "partition_alloc/tagging.h"

#include <concepts>
#include <cstdint>
#include <tuple>

#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/page_allocator.h"
#include "partition_alloc/partition_address_space.h"
#include "partition_alloc/partition_alloc_base/cpu.h"
#include "partition_alloc/partition_alloc_config.h"
#include "partition_alloc/partition_alloc_for_testing.h"
#include "partition_alloc/partition_page.h"
#include "partition_alloc/partition_root.h"
#include "partition_alloc/reservation_offset_table.h"
#include "partition_alloc/slot_address_and_size.h"
#include "partition_alloc/slot_start.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace partition_alloc::internal {

// Check whether we can call the tagging intrinsics safely on all architectures.
TEST(PartitionAllocMemoryTaggingTest, AssignRandomTagToMemoryRangeSafe) {
  uintptr_t buffer =
      AllocPages(PageAllocationGranularity(), PageAllocationGranularity(),
                 PageAccessibilityConfiguration(
                     PageAccessibilityConfiguration::kReadWriteTagged),
                 PageTag::kChromium);
  ASSERT_TRUE(buffer);
  const auto untagged = tagging::UntaggedAddr::FromUntaggedValue(buffer);
  void* bufferp =
      tagging::AssignRandomTagToMemoryRange(untagged, 4 * kMemTagGranuleSize);
  ASSERT_TRUE(bufferp);
  int* buffer0 = static_cast<int*>(bufferp);
  *buffer0 = 42;
  EXPECT_EQ(42, *buffer0);
  FreePages(buffer, PageAllocationGranularity());
}

TEST(PartitionAllocMemoryTaggingTest,
     ChooseRandomTagAndAssignTagToMemoryRange) {
  uintptr_t buffer =
      AllocPages(PageAllocationGranularity(), PageAllocationGranularity(),
                 PageAccessibilityConfiguration(
                     PageAccessibilityConfiguration::kReadWriteTagged),
                 PageTag::kChromium);
  ASSERT_TRUE(buffer);
  const auto untagged = tagging::UntaggedAddr::FromUntaggedValue(buffer);

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  if (base::CPU::GetInstanceNoAllocation().has_mte()) {
    ScopedEnableMemoryTaggingForTesting enable_mte(true);
    // Tag 0 is always excluded, even with `TagExclusionMask::Empty()`.
    const uint8_t chosen = tagging::ChooseRandomTag();
    EXPECT_NE(chosen, 0u);
    EXPECT_LE(chosen, tagging::kMteTagValueMask);

    // Exclude every tag except `0x07` so `ChooseRandomTag()` deterministically
    // picks `7`.
    constexpr uint16_t kAllExcept7 =
        static_cast<uint16_t>(~(uint16_t{1} << 7) & 0xffffu);
    const uint8_t forced = tagging::ChooseRandomTag(
        tagging::TagExclusionMask::FromBitmask(kAllExcept7));
    EXPECT_EQ(forced, 7u);

    void* tagged =
        tagging::AssignTagToMemoryRange(untagged, 4 * kMemTagGranuleSize, 7u);
    EXPECT_EQ(tagging::ExtractTag(tagged), 7u);
    *static_cast<int*>(tagged) = 123;
    EXPECT_EQ(*static_cast<int*>(tagged), 123);
    EXPECT_EQ(untagged.LoadTagFromMemory(), tagged);
    {
      ScopedEnableMemoryTaggingForTesting disable_mte(false);
      EXPECT_EQ(tagging::ChooseRandomTag(), 0u);
      EXPECT_EQ(untagged.LoadTagFromMemory(), reinterpret_cast<void*>(buffer));
    }
    FreePages(buffer, PageAllocationGranularity());
    return;
  }
#endif

  EXPECT_EQ(tagging::ChooseRandomTag(), 0u);
  void* tagged =
      tagging::AssignTagToMemoryRange(untagged, 4 * kMemTagGranuleSize, 7u);
  ASSERT_TRUE(tagged);
  *static_cast<int*>(tagged) = 123;
  EXPECT_EQ(*static_cast<int*>(tagged), 123);
  FreePages(buffer, PageAllocationGranularity());
}

TEST(PartitionAllocMemoryTaggingTest,
     AssignTagToMemoryRangeBulkAllSizesAndAlignments) {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  if (!base::CPU::GetInstanceNoAllocation().has_mte()) {
    GTEST_SKIP() << "Requires hardware MTE";
  }
  const size_t page_size = PageAllocationGranularity();
  uintptr_t buffer =
      AllocPages(page_size, page_size,
                 PageAccessibilityConfiguration(
                     PageAccessibilityConfiguration::kReadWriteTagged),
                 PageTag::kChromium);
  ASSERT_TRUE(buffer);

  ScopedEnableMemoryTaggingForTesting enable_mte(true);
#if PA_BUILDFLAG(IS_APPLE)
  const size_t saved_dc_gva =
      g_dc_gva_block_size.load(std::memory_order_relaxed);
  const size_t kDcGvaModes[] = {saved_dc_gva, size_t{0}};
#else
  const size_t kDcGvaModes[] = {size_t{0}};
#endif
  constexpr size_t kOffsets[] = {16, 32, 48, 64};
  constexpr size_t kSizes[] = {16,  32,  48,  64,  80,  96,
                               112, 128, 144, 192, 256, 1024};

  for (const size_t dc_gva_mode : kDcGvaModes) {
#if PA_BUILDFLAG(IS_APPLE)
    g_dc_gva_block_size.store(dc_gva_mode, std::memory_order_relaxed);
#endif
    for (const size_t offset : kOffsets) {
      for (const size_t size : kSizes) {
        // Pre-fill `[buffer, buffer + offset + size + 16)` with sentinel tag 3.
        const size_t guard_total = offset + size + kMemTagGranuleSize;
        const auto base_untagged =
            tagging::UntaggedAddr::FromUntaggedValue(buffer);
        ASSERT_TRUE(
            tagging::AssignTagToMemoryRange(base_untagged, guard_total, 3u));

        // Retag only `[buffer + offset, buffer + offset + size)` to tag 5.
        const auto target_untagged =
            tagging::UntaggedAddr::FromUntaggedValue(buffer + offset);
        void* tagged =
            tagging::AssignTagToMemoryRange(target_untagged, size, 5u);
        EXPECT_EQ(tagging::ExtractTag(tagged), 5u);

        // Guard granule immediately before must still carry tag 3.
        const auto before_untagged = tagging::UntaggedAddr::FromUntaggedValue(
            buffer + offset - kMemTagGranuleSize);
        EXPECT_EQ(tagging::ExtractTag(before_untagged.LoadTagFromMemory()), 3u)
            << "dc_gva=" << dc_gva_mode << " offset=" << offset
            << " size=" << size;

        // Every granule inside `[offset, offset + size)` must carry tag 5.
        for (size_t i = 0; i < size; i += kMemTagGranuleSize) {
          const auto g =
              tagging::UntaggedAddr::FromUntaggedValue(buffer + offset + i);
          EXPECT_EQ(tagging::ExtractTag(g.LoadTagFromMemory()), 5u)
              << "dc_gva=" << dc_gva_mode << " offset=" << offset
              << " size=" << size << " i=" << i;
        }

        // Guard granule immediately after must still carry tag 3.
        const auto after_untagged =
            tagging::UntaggedAddr::FromUntaggedValue(buffer + offset + size);
        EXPECT_EQ(tagging::ExtractTag(after_untagged.LoadTagFromMemory()), 3u)
            << "dc_gva=" << dc_gva_mode << " offset=" << offset
            << " size=" << size;
      }
    }
  }

#if PA_BUILDFLAG(IS_APPLE)
  g_dc_gva_block_size.store(saved_dc_gva, std::memory_order_relaxed);
#endif
  FreePages(buffer, page_size);
#endif
}

TEST(PartitionAllocMemoryTaggingTest, ShouldTagSlotsOfSizeChecks) {
#if !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
  PartitionOptions opts;
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  opts.memory_tagging = {.enabled = PartitionOptions::kEnabled};
#endif
  partition_alloc::PartitionAllocatorForTesting allocator(opts);
  PartitionRoot* root = allocator.root();

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  const bool expect_tagged = base::CPU::GetInstanceNoAllocation().has_mte();
#else
  const bool expect_tagged = false;
#endif
  EXPECT_EQ(root->IsMemoryTaggingEnabled(), expect_tagged);
  EXPECT_EQ(root->ShouldTagSlotsOfSize(32), expect_tagged);
  EXPECT_EQ(root->ShouldTagSlotsOfSize(kMaxMemoryTaggingSize), expect_tagged);
  EXPECT_FALSE(root->ShouldTagSlotsOfSize(kMaxMemoryTaggingSize + 16));
#endif  // !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
}

#if PA_BUILDFLAG(PA_ARCH_CPU_64_BITS)
TEST(PartitionAllocMemoryTaggingTest,
     UntaggedAddrAddressAndTagAndTagExclusionMask) {
  using HwasanX86Spec = tagging::TagSpec<44, 4>;
  using IntelLam57Spec = tagging::TagSpec<57, 6>;
  using RiscvPmSpec = tagging::TagSpec<57, 7>;

  constexpr uintptr_t kBase = 0x00000abc12340000ULL;

  const auto mte_untagged =
      tagging::BasicUntaggedAddr<tagging::MteTagSpec>::FromUntaggedValue(kBase);
  EXPECT_TRUE(static_cast<bool>(mte_untagged));
  EXPECT_EQ(mte_untagged.value(), kBase);
  EXPECT_EQ((mte_untagged + 0x20u) - mte_untagged, 0x20);
  EXPECT_LT(mte_untagged, mte_untagged + 0x10u);

  // Wraparound arithmetic for OOB bounds checks must not DCHECK.
  const auto underflowed = mte_untagged - (uintptr_t{512} << 30);
  EXPECT_NE(underflowed, mte_untagged);

  auto* mte_ptr = mte_untagged.WithTag<uint8_t>(0x0d);
  auto [split_addr, split_tag] =
      tagging::SplitTag<tagging::MteTagSpec>(mte_ptr);
  EXPECT_EQ(split_addr, mte_untagged);
  EXPECT_EQ(split_tag, 0x0du);

  // Verify non-top-byte `TagSpec` layouts.
  const auto hwasan_untagged =
      tagging::BasicUntaggedAddr<HwasanX86Spec>::FromUntaggedValue(kBase);
  const auto hwasan_raw =
      reinterpret_cast<uintptr_t>(hwasan_untagged.WithTag(0x0b));
  EXPECT_EQ(
      tagging::SplitTag<HwasanX86Spec>(hwasan_raw),
      (tagging::BasicAddressAndTag<HwasanX86Spec>{hwasan_untagged, 0x0b}));

  const auto lam_untagged =
      tagging::BasicUntaggedAddr<IntelLam57Spec>::FromUntaggedValue(kBase);
  const auto lam_raw = reinterpret_cast<uintptr_t>(lam_untagged.WithTag(0x2a));
  EXPECT_EQ(tagging::SplitTag<IntelLam57Spec>(lam_raw),
            (tagging::BasicAddressAndTag<IntelLam57Spec>{lam_untagged, 0x2a}));

  const auto riscv_untagged =
      tagging::BasicUntaggedAddr<RiscvPmSpec>::FromUntaggedValue(kBase);
  const auto riscv_raw =
      reinterpret_cast<uintptr_t>(riscv_untagged.WithTag(0x55));
  EXPECT_EQ(tagging::SplitTag<RiscvPmSpec>(riscv_raw),
            (tagging::BasicAddressAndTag<RiscvPmSpec>{riscv_untagged, 0x55}));

  // Verify `TagExclusionMask` polarity vs `kPrctlTagAllowList`.
  const auto excl = tagging::TagExclusionMask::Excluding(0) |
                    tagging::TagExclusionMask::Excluding(5);
  EXPECT_TRUE(excl.Excludes(0));
  EXPECT_TRUE(excl.Excludes(5));
  EXPECT_FALSE(excl.Excludes(1));
  EXPECT_EQ(tagging::kPrctlTagAllowList & 1UL, 0UL);
}
#endif  // PA_BUILDFLAG(PA_ARCH_CPU_64_BITS)

#if PA_BUILDFLAG(PA_ARCH_CPU_64_BITS) && defined(GTEST_HAS_DEATH_TEST) && \
    (PA_BUILDFLAG(HAS_MEMORY_TAGGING) || PA_BUILDFLAG(DCHECKS_ARE_ON))
// Size / alignment constraints are enforced on 64-bit architectures via CHECK
// on MTE hardware and DCHECK in no-op stubs.
TEST(PartitionAllocMemoryTaggingDeathTest, AssignRandomTagToMemoryRangeBadSz) {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  ScopedEnableMemoryTaggingForTesting enable_mte(
      base::CPU::GetInstanceNoAllocation().has_mte());
#endif
#if !PA_BUILDFLAG(DCHECKS_ARE_ON)
  if (!base::CPU::GetInstanceNoAllocation().has_mte()) {
    GTEST_SKIP();
  }
#endif
  uintptr_t buffer =
      AllocPages(PageAllocationGranularity(), PageAllocationGranularity(),
                 PageAccessibilityConfiguration(
                     PageAccessibilityConfiguration::kReadWriteTagged),
                 PageTag::kChromium);
  ASSERT_TRUE(buffer);
  const auto untagged = tagging::UntaggedAddr::FromUntaggedValue(buffer);
  EXPECT_DEATH_IF_SUPPORTED(std::ignore = tagging::AssignRandomTagToMemoryRange(
                                untagged, 4 * kMemTagGranuleSize - 1),
                            "");
  FreePages(buffer, PageAllocationGranularity());
}

TEST(PartitionAllocMemoryTaggingDeathTest, AssignRandomTagToMemoryRangeNoSz) {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  ScopedEnableMemoryTaggingForTesting enable_mte(
      base::CPU::GetInstanceNoAllocation().has_mte());
#endif
#if !PA_BUILDFLAG(DCHECKS_ARE_ON)
  if (!base::CPU::GetInstanceNoAllocation().has_mte()) {
    GTEST_SKIP();
  }
#endif
  uintptr_t buffer =
      AllocPages(PageAllocationGranularity(), PageAllocationGranularity(),
                 PageAccessibilityConfiguration(
                     PageAccessibilityConfiguration::kReadWriteTagged),
                 PageTag::kChromium);
  ASSERT_TRUE(buffer);
  const auto untagged = tagging::UntaggedAddr::FromUntaggedValue(buffer);
  EXPECT_DEATH_IF_SUPPORTED(
      std::ignore = tagging::AssignRandomTagToMemoryRange(untagged, 0), "");
  FreePages(buffer, PageAllocationGranularity());
}

TEST(PartitionAllocMemoryTaggingDeathTest,
     AssignRandomTagToMemoryRangeBadAlign) {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  ScopedEnableMemoryTaggingForTesting enable_mte(
      base::CPU::GetInstanceNoAllocation().has_mte());
#endif
#if !PA_BUILDFLAG(DCHECKS_ARE_ON)
  if (!base::CPU::GetInstanceNoAllocation().has_mte()) {
    GTEST_SKIP();
  }
#endif
  uintptr_t buffer =
      AllocPages(PageAllocationGranularity(), PageAllocationGranularity(),
                 PageAccessibilityConfiguration(
                     PageAccessibilityConfiguration::kReadWriteTagged),
                 PageTag::kChromium);
  ASSERT_TRUE(buffer);
  const auto misaligned = tagging::UntaggedAddr::FromUntaggedValue(buffer + 1);
  EXPECT_DEATH_IF_SUPPORTED(std::ignore = tagging::AssignRandomTagToMemoryRange(
                                misaligned, 4 * kMemTagGranuleSize),
                            "");
  FreePages(buffer, PageAllocationGranularity());
}

TEST(PartitionAllocMemoryTaggingDeathTest, AssignTagToMemoryRangeBadParams) {
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  ScopedEnableMemoryTaggingForTesting enable_mte(
      base::CPU::GetInstanceNoAllocation().has_mte());
#endif
#if !PA_BUILDFLAG(DCHECKS_ARE_ON)
  if (!base::CPU::GetInstanceNoAllocation().has_mte()) {
    GTEST_SKIP();
  }
#endif
  uintptr_t buffer =
      AllocPages(PageAllocationGranularity(), PageAllocationGranularity(),
                 PageAccessibilityConfiguration(
                     PageAccessibilityConfiguration::kReadWriteTagged),
                 PageTag::kChromium);
  ASSERT_TRUE(buffer);
  const auto untagged = tagging::UntaggedAddr::FromUntaggedValue(buffer);
  EXPECT_DEATH_IF_SUPPORTED(
      std::ignore = tagging::AssignTagToMemoryRange(untagged, 0, 1), "");
  EXPECT_DEATH_IF_SUPPORTED(std::ignore = tagging::AssignTagToMemoryRange(
                                untagged, kMemTagGranuleSize, 0x10),
                            "");
  FreePages(buffer, PageAllocationGranularity());
}
#endif  // PA_BUILDFLAG(PA_ARCH_CPU_64_BITS) && defined(GTEST_HAS_DEATH_TEST) &&
        // (PA_BUILDFLAG(HAS_MEMORY_TAGGING) || PA_BUILDFLAG(DCHECKS_ARE_ON))

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
#if PA_BUILDFLAG(IS_ANDROID)
TEST(PartitionAllocMemoryTaggingTest,
     ChangeMemoryTaggingModeForAllThreadsPerProcess) {
  // If the underlying platform does not support MTE, skip this test to avoid
  // hiding failures.
  if (!base::CPU::GetInstanceNoAllocation().has_mte()) {
    GTEST_SKIP();
  }

  // The mode should be set to synchronous on startup by AndroidManifest.xml
  // for base_unittests.
  EXPECT_EQ(GetMemoryTaggingModeForCurrentThread(),
            TagViolationReportingMode::kSynchronous);

  // Skip changing to kDisabled, because scudo does not support enabling MTE
  // once it is disabled.
  bool success = ChangeMemoryTaggingModeForAllThreadsPerProcess(
      TagViolationReportingMode::kAsynchronous);
  EXPECT_TRUE(success);
  EXPECT_EQ(GetMemoryTaggingModeForCurrentThread(),
            TagViolationReportingMode::kAsynchronous);
  success = ChangeMemoryTaggingModeForAllThreadsPerProcess(
      TagViolationReportingMode::kSynchronous);
  EXPECT_TRUE(success);
  // End with mode changed back to synchronous.
  EXPECT_EQ(GetMemoryTaggingModeForCurrentThread(),
            TagViolationReportingMode::kSynchronous);
}
#endif  // PA_BUILDFLAG(IS_ANDROID)

#if PA_BUILDFLAG(IS_APPLE)
TEST(PartitionAllocMemoryTaggingTest, ModeIsProcessWide) {
  // XNU enables MTE for the whole process based on its entitlements; it can't
  // be changed per thread, and tag checks are synchronous.
  base::CPU cpu;
  const TagViolationReportingMode expected =
      cpu.has_mte() ? TagViolationReportingMode::kSynchronous
                    : TagViolationReportingMode::kDisabled;
  EXPECT_EQ(GetMemoryTaggingModeForCurrentThread(), expected);
  ChangeMemoryTaggingModeForCurrentThread(TagViolationReportingMode::kDisabled);
  EXPECT_EQ(GetMemoryTaggingModeForCurrentThread(), expected);
}
#else
TEST(PartitionAllocMemoryTaggingTest, ChangeMemoryTaggingModeForCurrentThread) {
  // If the underlying platform does not support MTE, skip this test to avoid
  // hiding failures.
  if (!base::CPU::GetInstanceNoAllocation().has_mte()) {
    GTEST_SKIP();
  }

  TagViolationReportingMode original_mode =
      GetMemoryTaggingModeForCurrentThread();

  ChangeMemoryTaggingModeForCurrentThread(TagViolationReportingMode::kDisabled);
  EXPECT_EQ(GetMemoryTaggingModeForCurrentThread(),
            TagViolationReportingMode::kDisabled);
  ChangeMemoryTaggingModeForCurrentThread(
      TagViolationReportingMode::kSynchronous);
  EXPECT_EQ(GetMemoryTaggingModeForCurrentThread(),
            TagViolationReportingMode::kSynchronous);
  ChangeMemoryTaggingModeForCurrentThread(
      TagViolationReportingMode::kAsynchronous);
  EXPECT_EQ(GetMemoryTaggingModeForCurrentThread(),
            TagViolationReportingMode::kAsynchronous);
  ChangeMemoryTaggingModeForCurrentThread(
      TagViolationReportingMode::kSynchronous);
  EXPECT_EQ(GetMemoryTaggingModeForCurrentThread(),
            TagViolationReportingMode::kSynchronous);
  ChangeMemoryTaggingModeForCurrentThread(TagViolationReportingMode::kDisabled);
  EXPECT_EQ(GetMemoryTaggingModeForCurrentThread(),
            TagViolationReportingMode::kDisabled);
  ChangeMemoryTaggingModeForCurrentThread(
      TagViolationReportingMode::kAsynchronous);
  EXPECT_EQ(GetMemoryTaggingModeForCurrentThread(),
            TagViolationReportingMode::kAsynchronous);

  // Restore mode to original.
  ChangeMemoryTaggingModeForCurrentThread(original_mode);
}
#endif  // PA_BUILDFLAG(IS_APPLE)
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)

template <typename T>
concept ImplicitlyFromUintptr = std::convertible_to<uintptr_t, T>;

template <typename T>
concept ImplicitlyToUintptr = std::convertible_to<T, uintptr_t>;

template <typename T>
concept CanAssignRandomTag =
    requires(T x, size_t sz) { tagging::AssignRandomTagToMemoryRange(x, sz); };

template <typename T>
concept CanAssignSpecificTag = requires(T x, size_t sz, uint8_t tag) {
  tagging::AssignTagToMemoryRange(x, sz, tag);
};

static_assert(!ImplicitlyFromUintptr<tagging::UntaggedAddr>);
static_assert(!ImplicitlyToUintptr<tagging::UntaggedAddr>);
static_assert(!std::equality_comparable_with<tagging::UntaggedAddr, uintptr_t>);
static_assert(!CanAssignRandomTag<void*>);
static_assert(!CanAssignRandomTag<uintptr_t>);
static_assert(!CanAssignRandomTag<SlotStart>);
static_assert(CanAssignRandomTag<tagging::UntaggedAddr>);
static_assert(!CanAssignRandomTag<UntaggedSlotStart>);
static_assert(!CanAssignSpecificTag<void*>);
static_assert(!CanAssignSpecificTag<uintptr_t>);
static_assert(CanAssignSpecificTag<tagging::UntaggedAddr>);
static_assert(!CanAssignSpecificTag<UntaggedSlotStart>);

TEST(PartitionAllocMemoryTaggingTest, StripTagAndUntagPtrAcceptSentinels) {
  EXPECT_EQ(tagging::StripTag(nullptr).value(), 0u);
  EXPECT_EQ(UntagPtr(nullptr), 0u);

  // `StripTag()` and `UntagPtr()` must be total across arbitrary pointer-shaped
  // values, including `-1` sentinels and poison patterns with non-zero top
  // bytes (`raw_ptr.md`).
  void* minus_one = reinterpret_cast<void*>(static_cast<uintptr_t>(-1));
  const auto stripped_minus_one = tagging::StripTag(minus_one);
  EXPECT_EQ(UntagPtr(minus_one), stripped_minus_one.value());
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  EXPECT_EQ(stripped_minus_one.value(),
            static_cast<uintptr_t>(-1) & ~tagging::kTopByteMask);
#else
  EXPECT_EQ(stripped_minus_one.value(), static_cast<uintptr_t>(-1));
#endif
}

#if PA_BUILDFLAG(HAS_64_BIT_POINTERS)
// Compile-time checks verifying that internal pool, reservation-table, and
// metadata address lookup APIs reject raw `uintptr_t` and `SlotStart`
// arguments (preventing callers from forgetting `StripTag()`), while public
// `IsManagedByPartitionAlloc*` queries accept `uintptr_t` and
// `UntaggedAddr` without accepting `SlotStart` or `UntaggedSlotStart`.
namespace {
template <typename T>
concept CanCheckManaged = requires(T x) { IsManagedByPartitionAlloc(x); };
template <typename T>
concept CanCheckBRPManaged =
    requires(T x) { IsManagedByPartitionAllocBRPPool(x); };
template <typename T>
concept CanCheckRegularPool =
    requires(T x) { IsManagedByPartitionAllocRegularPool(x); };
template <typename T>
concept CanCheckInRegularPool =
    requires(T x) { PartitionAddressSpace::IsInRegularPool(x); };
template <typename T>
concept CanGetReservationTable =
    requires(T x) { ReservationOffsetTable::Get(x); };
template <typename T>
concept CanLookupBRPSlot =
    requires(T x) { SlotAddressAndSize::FromBRPPool(x); };
template <typename T>
concept CanLookupSlotSpan = requires(T x) { SlotSpanMetadata::FromAddr(x); };
}  // namespace

static_assert(
    std::is_same_v<decltype(tagging::StripTag(static_cast<void*>(nullptr))),
                   tagging::UntaggedAddr>);
static_assert(
    std::is_same_v<decltype(UntagPtr(static_cast<void*>(nullptr))), uintptr_t>);
static_assert(CanCheckManaged<uintptr_t>);
static_assert(!CanCheckManaged<SlotStart>);
static_assert(CanCheckManaged<tagging::UntaggedAddr>);
static_assert(!CanCheckManaged<UntaggedSlotStart>);
static_assert(!CanCheckManaged<const void*>);
static_assert(CanCheckBRPManaged<uintptr_t>);
static_assert(!CanCheckBRPManaged<const int*>);
static_assert(!CanCheckBRPManaged<SlotStart>);
static_assert(CanCheckRegularPool<uintptr_t>);
static_assert(!CanCheckInRegularPool<uintptr_t>);
static_assert(CanCheckInRegularPool<tagging::UntaggedAddr>);
static_assert(!CanCheckRegularPool<const void*>);
static_assert(CanCheckRegularPool<tagging::UntaggedAddr>);
static_assert(!CanCheckRegularPool<SlotStart>);
static_assert(!CanGetReservationTable<uintptr_t>);
static_assert(CanGetReservationTable<tagging::UntaggedAddr>);
static_assert(!CanLookupBRPSlot<uintptr_t>);
static_assert(!CanLookupBRPSlot<const void*>);
static_assert(CanLookupBRPSlot<tagging::UntaggedAddr>);
static_assert(!CanLookupSlotSpan<uintptr_t>);
static_assert(!CanLookupSlotSpan<SlotStart>);
static_assert(CanLookupSlotSpan<tagging::UntaggedAddr>);
static_assert(!CanLookupSlotSpan<UntaggedSlotStart>);
#endif  // PA_BUILDFLAG(HAS_64_BIT_POINTERS)

}  // namespace partition_alloc::internal
