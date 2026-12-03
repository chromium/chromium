// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <concepts>
#include <tuple>

#include "partition_alloc/buildflags.h"
#include "partition_alloc/internal/partition_page_internal.h"
#include "partition_alloc/internal/partition_root_internal.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_for_testing.h"
#include "partition_alloc/partition_page.h"
#include "partition_alloc/use_death_tests.h"
#include "testing/gtest/include/gtest/gtest.h"

// These tests are default-disabled when PA passes through to a
// sanitizer, in which case the values returned from `Alloc()` are not
// managed by PartitionAlloc.
#if !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)

namespace partition_alloc::internal {
namespace {

constexpr PartitionOptions kOptions{};

class SlotStartTest : public testing::Test {
 protected:
  SlotStartTest()
      : allocator_(partition_alloc::PartitionAllocatorForTesting(kOptions)) {}

  partition_alloc::PartitionAllocatorForTesting allocator_;
};

TEST_F(SlotStartTest, SlotStartDoesntCrash) {
  void* buffer = allocator_.root()->Alloc(16, "");

  // `buffer` _is_ a slot start, so this must not crash.
  std::ignore = SlotStart::Checked(buffer, allocator_.root());

#if !PA_BUILDFLAG(DCHECKS_ARE_ON)
  // This is _not_ a slot start, but with enforcement off, this also
  // must not crash.
  std::ignore = SlotStart::Checked(
      SlotStart::Unchecked(buffer).Offset<char>(1, 16), allocator_.root());
#endif

  allocator_.root()->Free(buffer);
}

#if PA_X86_DCHECK_POISON_TOP_BYTE
TEST_F(SlotStartTest, X86DcheckTopBytePoisonPopulatesTagBits) {
  void* small = allocator_.root()->Alloc(16, "");
  SlotStart small_slot = SlotStart::Checked(small, allocator_.root());
  EXPECT_EQ(small_slot.ExtractTag(), tagging::kX86DcheckPoisonTag);
  EXPECT_NE(small_slot.tagged_address_ & tagging::kTopByteMask, 0u);
  EXPECT_EQ(small_slot.StripTag().value() & tagging::kTopByteMask, 0u);
  EXPECT_EQ(small_slot.ToObject<void>(), small);
  EXPECT_EQ(small_slot.Offset<uint8_t>(8, 16),
            reinterpret_cast<uint8_t*>(small_slot.StripTag().value() + 8));

  constexpr size_t kDirectMapSize = BucketIndexLookup::kMaxBucketSize + 1;
  void* direct = allocator_.root()->Alloc(kDirectMapSize, "");
  SlotStart direct_slot = SlotStart::Checked(direct, allocator_.root());
  EXPECT_EQ(direct_slot.ExtractTag(), tagging::kX86DcheckPoisonTag);
  EXPECT_NE(direct_slot.tagged_address_ & tagging::kTopByteMask, 0u);
  EXPECT_EQ(direct_slot.ToObject<void>(), direct);

  const auto lookup =
      PartitionAddressSpace::GetOffsetLookup(GetPool(tagging::StripTag(small)));
  const uintptr_t tagged_offset = lookup.GetTaggedOffset(small);
  EXPECT_EQ(tagging::SlotTagSpec::Extract(tagged_offset),
            tagging::kX86DcheckPoisonTag);
  EXPECT_EQ(lookup.GetPointer(tagged_offset), small);

  allocator_.root()->Free(direct);
  allocator_.root()->Free(small);
}
#endif  // PA_X86_DCHECK_POISON_TOP_BYTE

#if PA_USE_DEATH_TESTS() && PA_BUILDFLAG(DCHECKS_ARE_ON)
TEST_F(SlotStartTest, SlotStartCrashes) {
  void* buffer = allocator_.root()->Alloc(16, "");

  // `buffer + 1` is not a slot start, so this must crash.
  EXPECT_DEATH_IF_SUPPORTED(
      std::ignore = SlotStart::Checked(
          SlotStart::Unchecked(buffer).Offset<char>(1, 16), allocator_.root()),
      "");

  allocator_.root()->Free(buffer);
}

// In general, a `SlotStart` should not be constructed from a freed
// pointer, but this is only _really_ crashy when the freed pointer
// points to a direct map, which is decommitted immediately in
// `PartitionDirectUnmap()`. Normal buckets may or may not be subject
// to the same restriction, depending on the presence of the
// `MemoryReclaimer`.
TEST_F(SlotStartTest, SlotStartCrashesOnFreedDirectMap) {
  constexpr size_t kDirectMapSize = BucketIndexLookup::kMaxBucketSize + 1;
  void* buffer = allocator_.root()->Alloc(kDirectMapSize, "");
  ASSERT_TRUE(buffer);
  allocator_.root()->Free(buffer);

  // `buffer` was decommitted by the `Free()` above. We expect this
  // to crash.
  EXPECT_DEATH_IF_SUPPORTED(
      std::ignore = SlotStart::Checked(buffer, allocator_.root()).StripTag(),
      "");
}

TEST_F(SlotStartTest, OffsetOutOfBoundsCrashes) {
  void* buffer = allocator_.root()->Alloc(16, "");
  SlotStart slot_start = SlotStart::Checked(buffer, allocator_.root());
  const size_t slot_size =
      SlotSpanMetadata::FromSlotStart(slot_start.StripTag(), allocator_.root())
          ->bucket->slot_size;

  // End-of-slot (`slot_size`) is permitted as a one-past-the-end address, while
  // `slot_size + 1` must fail the in-slot DCHECK.
  EXPECT_NE(nullptr, slot_start.Offset(slot_size, slot_size));
  EXPECT_DEATH_IF_SUPPORTED(
      std::ignore = slot_start.Offset(slot_size + 1, slot_size), "");

  allocator_.root()->Free(buffer);
}

#if PA_BUILDFLAG(PA_ARCH_CPU_64_BITS) && !PA_BUILDFLAG(IS_HWASAN)
TEST_F(SlotStartTest, UntaggedSlotStartRejectsNonZeroTopByte) {
  constexpr uintptr_t kTaggedFakeAddr =
      (uintptr_t{0x05} << tagging::kMteTagShift) | 0x1000u;
  EXPECT_DEATH_IF_SUPPORTED(
      std::ignore = UntaggedSlotStart::Unchecked(kTaggedFakeAddr), "");
}
#endif  // PA_BUILDFLAG(PA_ARCH_CPU_64_BITS) && !PA_BUILDFLAG(IS_HWASAN)

#if PA_X86_DCHECK_POISON_TOP_BYTE
TEST_F(SlotStartTest, X86DcheckUnstrippedSlotStartAddressCrashes) {
  void* buffer = allocator_.root()->Alloc(16, "");
  SlotStart slot_start = SlotStart::Checked(buffer, allocator_.root());

  // Passing `slot_start.tagged_address_` without `.StripTag()` hits the
  // top-byte DCHECK in `UntaggedSlotStart::Unchecked()`, and dereferencing it
  // directly faults on the non-canonical x86-64 address.
  EXPECT_DEATH_IF_SUPPORTED(
      std::ignore = UntaggedSlotStart::Unchecked(slot_start.tagged_address_),
      "");
  EXPECT_DEATH_IF_SUPPORTED(
      *reinterpret_cast<volatile uint8_t*>(slot_start.tagged_address_) = 1, "");

  allocator_.root()->Free(buffer);
}
#endif  // PA_X86_DCHECK_POISON_TOP_BYTE
#endif  // PA_USE_DEATH_TESTS() && PA_BUILDFLAG(DCHECKS_ARE_ON)

template <typename T>
concept HasValueMethod = requires(const T& v) { v.value(); };

template <typename T>
concept ComparableWithUintptr = requires(const T& v, uintptr_t raw) {
  { v == raw } -> std::convertible_to<bool>;
};

static_assert(!HasValueMethod<SlotStart>);
static_assert(!ComparableWithUintptr<SlotStart>);
static_assert(HasValueMethod<UntaggedSlotStart>);
static_assert(ComparableWithUintptr<UntaggedSlotStart>);

TEST_F(SlotStartTest, WithTagAndOffsetPreserveTag) {
  void* buffer = allocator_.root()->Alloc(32, "");
  SlotStart slot_start = SlotStart::Checked(buffer, allocator_.root());
  const uint8_t tag = slot_start.ExtractTag();
  UntaggedSlotStart untagged = slot_start.StripTag();

  EXPECT_EQ(untagged.WithTag(tag), slot_start);
  if (tag == 0) {
    EXPECT_EQ(untagged.WithoutTag(), slot_start);
  }
  auto* byte_at_8 = slot_start.Offset<uint8_t>(8, 32);
#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  EXPECT_EQ(
      tagging::ActiveTagSpec::Extract(reinterpret_cast<uintptr_t>(byte_at_8)),
      tag);
#else
  EXPECT_EQ(
      tagging::MteTagSpec::Extract(reinterpret_cast<uintptr_t>(byte_at_8)), 0u);
#endif
  EXPECT_EQ(tagging::StripTag(byte_at_8), untagged.AsUntaggedAddr() + 8);

  allocator_.root()->Free(buffer);
}

}  // namespace
}  // namespace partition_alloc::internal

#endif  // !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR)
