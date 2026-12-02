// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "partition_alloc/shim/allocator_shim_default_dispatch_to_partition_alloc.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "partition_alloc/build_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_base/cpu.h"
#include "partition_alloc/partition_alloc_base/memory/page_size.h"
#include "partition_alloc/partition_alloc_constants.h"
#include "partition_alloc/tagging.h"
#include "testing/gtest/include/gtest/gtest.h"

#if PA_BUILDFLAG(IS_LINUX) || PA_BUILDFLAG(IS_CHROMEOS)
#include <malloc.h>
#endif

#if PA_BUILDFLAG(IS_APPLE)
#include <malloc/malloc.h>

#include "partition_alloc/partition_root.h"
#include "partition_alloc/shim/early_zone_registration_utils_apple.h"
#endif

#if !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR) && \
    PA_BUILDFLAG(USE_PARTITION_ALLOC)

namespace allocator_shim::internal {

namespace {

#if PA_BUILDFLAG(SHIM_SUPPORTS_ALLOC_TOKEN)
struct OnlySimpleData {
  int x = 3;
  float y = 3.1f;
  double z = 3.14;
};

struct HasPointer {
  int* x = nullptr;
  float y = 3.1f;
};

// TypeFuncHash modes are not supported in constant expressions.
AllocToken OnlySimpleDataAllocToken() {
  return AllocToken(__builtin_infer_alloc_token(sizeof(OnlySimpleData)));
}
AllocToken HasPointerAllocToken() {
  return AllocToken(__builtin_infer_alloc_token(sizeof(HasPointer)));
}
AllocToken HasPointerArrayAllocToken() {
  return AllocToken(
      __builtin_infer_alloc_token(sizeof(std::array<HasPointer, 3>)));
}
AllocToken UintptrAllocToken() {
  return AllocToken(__builtin_infer_alloc_token(sizeof(uintptr_t)));
}
#endif

auto AllocTokensForTesting() {
  return std::array{
      AllocToken(0),
      AllocToken(1),
      AllocToken(std::numeric_limits<size_t>::max() / 2),
      AllocToken(std::numeric_limits<size_t>::max()),
#if PA_BUILDFLAG(SHIM_SUPPORTS_ALLOC_TOKEN)
      OnlySimpleDataAllocToken(),
      HasPointerAllocToken(),
      HasPointerArrayAllocToken(),
      UintptrAllocToken(),
#endif
  };
}
}  // namespace

class PartitionAllocAsMallocTest : public testing::TestWithParam<AllocToken> {};

INSTANTIATE_TEST_SUITE_P(All,
                         PartitionAllocAsMallocTest,
                         testing::ValuesIn(AllocTokensForTesting()));

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

// Platforms on which we override weak libc symbols.
#if PA_BUILDFLAG(IS_LINUX) || PA_BUILDFLAG(IS_CHROMEOS)

PA_NOINLINE void FreeForTest(void* data) {
  free(data);
}

TEST(PartitionAllocAsMalloc, Mallinfo) {
  // mallinfo was deprecated in glibc 2.33. The Chrome OS device sysroot has
  // a new-enough glibc, but the Linux one doesn't yet, so we can't switch to
  // the replacement mallinfo2 yet.
  // Once we update the Linux sysroot to be new enough, this warning will
  // start firing on Linux too. At that point, s/mallinfo/mallinfo2/ in this
  // file and remove the pragma here and and the end of this function.
#if defined(__GLIBC_PREREQ) && __GLIBC_PREREQ(2, 33)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
  constexpr int kLargeAllocSize = 10 * 1024 * 1024;
  struct mallinfo before = mallinfo();
  void* data = malloc(1000);
  ASSERT_TRUE(data);
  void* aligned_data;
  ASSERT_EQ(0, posix_memalign(&aligned_data, 1024, 1000));
  ASSERT_TRUE(aligned_data);
  void* direct_mapped_data = malloc(kLargeAllocSize);
  ASSERT_TRUE(direct_mapped_data);
  struct mallinfo after_alloc = mallinfo();

  // Something is reported.
  EXPECT_GT(after_alloc.hblks, 0);
  EXPECT_GT(after_alloc.hblkhd, 0);
  EXPECT_GT(after_alloc.uordblks, 0);

  EXPECT_GT(after_alloc.hblks, kLargeAllocSize);

  // malloc() can reuse memory, so sizes are not necessarily changing, which
  // would mean that we need EXPECT_G*E*() rather than EXPECT_GT().
  //
  // However since we allocate direct-mapped memory, this increases the total.
  EXPECT_GT(after_alloc.hblks, before.hblks);
  EXPECT_GT(after_alloc.hblkhd, before.hblkhd);
  EXPECT_GT(after_alloc.uordblks, before.uordblks);

  // a simple malloc() / free() pair can be discarded by the compiler (and is),
  // making the test fail. It is sufficient to make |FreeForTest()| a
  // PA_NOINLINE function for the call to not be eliminated, but this is
  // required.
  FreeForTest(data);
  FreeForTest(aligned_data);
  FreeForTest(direct_mapped_data);
  struct mallinfo after_free = mallinfo();

  EXPECT_LT(after_free.hblks, after_alloc.hblks);
  EXPECT_LT(after_free.hblkhd, after_alloc.hblkhd);
  EXPECT_LT(after_free.uordblks, after_alloc.uordblks);
#if defined(__GLIBC_PREREQ) && __GLIBC_PREREQ(2, 33)
#pragma clang diagnostic pop
#endif
}

#if PA_BUILDFLAG(HAS_64_BIT_POINTERS)
TEST(PartitionAllocAsMalloc, MallinfoSaturatesAbove2GiB) {
#if defined(__GLIBC_PREREQ) && __GLIBC_PREREQ(2, 33)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
  // Untouched direct maps: about 3 GiB mapped and allocated, little resident.
  constexpr size_t kAllocSize = 256 * 1024 * 1024;
  constexpr size_t kAllocCount = 12;
  std::array<void*, kAllocCount> allocations;
  for (void*& allocation : allocations) {
    allocation = malloc(kAllocSize);
    ASSERT_TRUE(allocation);
  }

  struct mallinfo info = mallinfo();
  EXPECT_EQ(info.hblks, std::numeric_limits<decltype(info.hblks)>::max());
  EXPECT_EQ(info.uordblks, std::numeric_limits<decltype(info.uordblks)>::max());

  for (void* allocation : allocations) {
    FreeForTest(allocation);
  }
#if defined(__GLIBC_PREREQ) && __GLIBC_PREREQ(2, 33)
#pragma clang diagnostic pop
#endif
}
#endif  // PA_BUILDFLAG(HAS_64_BIT_POINTERS)

#endif  // PA_BUILDFLAG(IS_LINUX) || PA_BUILDFLAG(IS_CHROMEOS)

#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

// Note: the tests below are quite simple, they are used as simple smoke tests
// for PartitionAlloc-Everywhere. Most of these directly dispatch to
// PartitionAlloc, which has much more extensive tests.
TEST_P(PartitionAllocAsMallocTest, Simple) {
  const AllocToken alloc_token = GetParam();
  void* data = PartitionAllocFunctions::Malloc(10, alloc_token, nullptr);
  EXPECT_TRUE(data);
  PartitionAllocFunctions::Free(data, nullptr);
}

TEST_P(PartitionAllocAsMallocTest, SimpleWithSize) {
  const AllocToken alloc_token = GetParam();
  void* data = PartitionAllocFunctions::Malloc(10, alloc_token, nullptr);
  EXPECT_TRUE(data);
  PartitionAllocFunctions::FreeWithSize(data, 10, nullptr);
}

TEST_P(PartitionAllocAsMallocTest, MallocUnchecked) {
  const AllocToken alloc_token = GetParam();
  void* data =
      PartitionAllocFunctions::MallocUnchecked(10, alloc_token, nullptr);
  EXPECT_TRUE(data);
  PartitionAllocFunctions::Free(data, nullptr);

  void* too_large =
      PartitionAllocFunctions::MallocUnchecked(4e9, alloc_token, nullptr);
  EXPECT_FALSE(too_large);  // No crash.
}

TEST_P(PartitionAllocAsMallocTest, Calloc) {
  const AllocToken alloc_token = GetParam();
  constexpr size_t alloc_size = 100;
  void* data =
      PartitionAllocFunctions::Calloc(1, alloc_size, alloc_token, nullptr);
  EXPECT_TRUE(data);

  char* zeroes[alloc_size];
  PA_UNSAFE_TODO(memset(zeroes, 0, alloc_size));

  EXPECT_EQ(0, PA_UNSAFE_TODO(memcmp(zeroes, data, alloc_size)));
  PartitionAllocFunctions::Free(data, nullptr);
}

TEST_P(PartitionAllocAsMallocTest, CallocUnchecked) {
  const AllocToken alloc_token = GetParam();
  constexpr size_t alloc_size = 100;
  void* data = PartitionAllocFunctions::CallocUnchecked(1, alloc_size,
                                                        alloc_token, nullptr);
  EXPECT_TRUE(data);

  char* zeroes[alloc_size];
  PA_UNSAFE_TODO(memset(zeroes, 0, alloc_size));

  EXPECT_EQ(0, PA_UNSAFE_TODO(memcmp(zeroes, data, alloc_size)));
  PartitionAllocFunctions::Free(data, nullptr);
}

TEST_P(PartitionAllocAsMallocTest, Memalign) {
  const AllocToken alloc_token = GetParam();
  constexpr size_t alloc_size = 100;
  constexpr size_t alignment = 1024;
  void* data = PartitionAllocFunctions::Memalign(alignment, alloc_size,
                                                 alloc_token, nullptr);
  EXPECT_TRUE(data);
  EXPECT_EQ(0u, reinterpret_cast<uintptr_t>(data) % alignment);
  PartitionAllocFunctions::Free(data, nullptr);
}

TEST_P(PartitionAllocAsMallocTest, AlignedAlloc) {
  const AllocToken alloc_token = GetParam();
  for (size_t alloc_size : {100, 100000, 10000000}) {
    for (size_t alignment = 1;
         alignment <= partition_alloc::internal::kMaxSupportedAlignment;
         alignment <<= 1) {
      void* data = PartitionAllocFunctions::AlignedAlloc(alloc_size, alignment,
                                                         alloc_token, nullptr);
      EXPECT_TRUE(data);
      EXPECT_EQ(0u, reinterpret_cast<uintptr_t>(data) % alignment);
      PartitionAllocFunctions::Free(data, nullptr);
    }
  }
}

TEST_P(PartitionAllocAsMallocTest, AlignedRealloc) {
  const AllocToken alloc_token = GetParam();
  for (size_t alloc_size : {100, 100000, 10000000}) {
    for (size_t alignment = 1;
         alignment <= partition_alloc::internal::kMaxSupportedAlignment;
         alignment <<= 1) {
      void* data = PartitionAllocFunctions::AlignedAlloc(alloc_size, alignment,
                                                         alloc_token, nullptr);
      EXPECT_TRUE(data);

      void* data2 = PartitionAllocFunctions::AlignedRealloc(
          data, alloc_size, alignment, alloc_token, nullptr);
      EXPECT_TRUE(data2);

      // Aligned realloc always relocates.
      EXPECT_NE(reinterpret_cast<uintptr_t>(data),
                reinterpret_cast<uintptr_t>(data2));
      PartitionAllocFunctions::Free(data2, nullptr);
    }
  }
}

TEST_P(PartitionAllocAsMallocTest, Realloc) {
  const AllocToken alloc_token = GetParam();
  constexpr size_t alloc_size = 100;
  void* data =
      PartitionAllocFunctions::Malloc(alloc_size, alloc_token, nullptr);
  EXPECT_TRUE(data);
  void* data2 = PartitionAllocFunctions::Realloc(data, 2u * alloc_size,
                                                 alloc_token, nullptr);
  EXPECT_TRUE(data2);
  EXPECT_NE(data2, data);
  PartitionAllocFunctions::Free(data2, nullptr);
}

// crbug.com/1141752
TEST(PartitionAllocAsMalloc, Alignment) {
  EXPECT_EQ(0u, reinterpret_cast<uintptr_t>(PartitionAllocMalloc::Allocator()) %
                    alignof(partition_alloc::PartitionRoot));
  // This works fine even if nullptr is returned.
  EXPECT_EQ(0u, reinterpret_cast<uintptr_t>(
                    PartitionAllocMalloc::OriginalAllocator()) %
                    alignof(partition_alloc::PartitionRoot));
}

#if PA_BUILDFLAG(IS_APPLE) && PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
// Make sure that a sequence a "good sizes" grows fast enough. This is
// implicitly required by CoreFoundation, and to match Apple's implementation.
// Non-regression test for crbug.com/1501312
TEST(PartitionAllocAsMalloc, GoodSize) {
  size_t size = 1;
  int iterations = 0;
  while (size < 256 * 1024) {
    iterations++;
    size = malloc_good_size(size + 1);
  }
  EXPECT_LT(iterations, 100);
}

#if PA_MALLOC_WITH_OPTIONS_IS_AVAILABLE
// Tests that `malloc_zone_malloc_with_options` serves normal, aligned, and
// zero-initialized allocations through PartitionAlloc.
TEST(PartitionAllocAsMalloc, MallocWithOptions) {
  if (__builtin_available(macOS 26.0, iOS 26.0, tvOS 26.0, watchOS 26.0,
                          visionOS 26.0, *)) {
    EXPECT_EQ(GetDefaultMallocZoneOrDie()->version, kZoneVersionWithOptions);

    constexpr size_t kSize = 64;
    void* ptr = malloc_zone_malloc_with_options(
        nullptr, MALLOC_ZONE_MALLOC_DEFAULT_ALIGN, kSize,
        MALLOC_ZONE_MALLOC_OPTION_NONE);
    ASSERT_TRUE(ptr);
    EXPECT_TRUE(partition_alloc::IsManagedByPartitionAlloc(
        partition_alloc::UntagPtr(ptr)));
    EXPECT_GE(malloc_size(ptr), kSize);
    free(ptr);

    constexpr size_t kAlignment = 64;
    constexpr size_t kAlignedSize = 128;
    auto* cleared = static_cast<std::array<uint8_t, kAlignedSize>*>(
        malloc_zone_malloc_with_options(nullptr, kAlignment, kAlignedSize,
                                        MALLOC_ZONE_MALLOC_OPTION_CLEAR));
    ASSERT_TRUE(cleared);
    EXPECT_TRUE(partition_alloc::IsManagedByPartitionAlloc(
        partition_alloc::UntagPtr(cleared)));
    EXPECT_EQ(partition_alloc::UntagPtr(cleared) % kAlignment, 0u);
    for (uint8_t byte : *cleared) {
      EXPECT_EQ(byte, 0u);
    }
    free(cleared);
  }
}

// Tests that `MALLOC_ZONE_MALLOC_OPTION_CANONICAL_TAG` allocations are
// forwarded to the underlying system zone and returned with a canonical (zero)
// top-byte tag.
TEST(PartitionAllocAsMalloc, MallocWithOptionsCanonicalTag) {
  if (__builtin_available(macOS 26.0, iOS 26.0, tvOS 26.0, watchOS 26.0,
                          visionOS 26.0, *)) {
    constexpr size_t kSize = 64;
    constexpr auto kOptions = static_cast<malloc_zone_malloc_options_t>(
        MALLOC_ZONE_MALLOC_OPTION_CANONICAL_TAG |
        MALLOC_ZONE_MALLOC_OPTION_CLEAR);
    auto* ptr = static_cast<std::array<uint8_t, kSize>*>(
        malloc_zone_malloc_with_options(
            nullptr, MALLOC_ZONE_MALLOC_DEFAULT_ALIGN, kSize, kOptions));
    ASSERT_TRUE(ptr);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(ptr) >> 56, 0u);
    const bool expect_forwarded =
        internal::PartitionAllocMalloc::AllocatorConfigurationFinalized()
            ? internal::PartitionAllocMalloc::Allocator(kDefaultPartitionIndex)
                  ->IsMemoryTaggingEnabled()
            : partition_alloc::internal::base::CPU::GetInstanceNoAllocation()
                  .has_mte();
    EXPECT_EQ(partition_alloc::IsManagedByPartitionAlloc(
                  partition_alloc::UntagPtr(ptr)),
              !expect_forwarded);
    EXPECT_GE(malloc_size(ptr), kSize);
    for (uint8_t& byte : *ptr) {
      EXPECT_EQ(byte, 0u);
      byte = 0xab;
    }

    auto* resized =
        static_cast<std::array<uint8_t, kSize>*>(realloc(ptr, kSize * 2));
    ASSERT_TRUE(resized);
    for (uint8_t byte : *resized) {
      EXPECT_EQ(byte, 0xabu);
    }
    free(resized);
  }
}
#endif  // PA_MALLOC_WITH_OPTIONS_IS_AVAILABLE
#endif  // PA_BUILDFLAG(IS_APPLE) && PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

#if PA_BUILDFLAG(IS_APPLE)
TEST(PartitionAllocAsMalloc, TryFreeDefaultFallbackToFindZoneAndFree_Nullptr) {
  TryFreeDefaultFallbackToFindZoneAndFree(nullptr);
}
#endif  // PA_BUILDFLAG(IS_APPLE)

#if PA_BUILDFLAG(IS_APPLE) && PA_BUILDFLAG(HAS_MEMORY_TAGGING)
// Tests that the malloc zone functions recognize pointers carrying a non-zero
// tag in their top byte as belonging to PartitionAlloc.
TEST(PartitionAllocAsMalloc, ZoneFunctionsAcceptTaggedPointers) {
  constexpr size_t kSize = 64;
  const auto apply_distinct_tag = [](void* ptr) {
    const uintptr_t tag =
        (partition_alloc::internal::ExtractTagFromPtr(ptr) % 15) + 1;
    return reinterpret_cast<void*>(
        partition_alloc::UntagPtr(ptr) |
        (tag << partition_alloc::internal::kPtrTagShift));
  };

  void* data =
      PartitionAllocFunctions::Malloc(kSize, kDefaultAllocToken, nullptr);
  ASSERT_TRUE(data);

  // Apply a distinct non-zero tag without dereferencing the pointer, so that
  // this doesn't depend on MTE being enabled for the process.
  void* tagged = apply_distinct_tag(data);
  ASSERT_NE(data, tagged);

  EXPECT_TRUE(PartitionAllocFunctions::ClaimedAddress(tagged, nullptr));
  EXPECT_GE(PartitionAllocFunctions::GetSizeEstimate(tagged, nullptr), kSize);

  if (!partition_alloc::internal::base::CPU::GetInstanceNoAllocation()
           .has_mte()) {
    // Without active MTE tag checks, arm64 TBI ignores the top byte on
    // dereference, so `Realloc`, `Free`, and `TryFreeDefault` can also be
    // exercised directly with synthesized tags.
    void* resized = PartitionAllocFunctions::Realloc(
        tagged, kSize * 2, kDefaultAllocToken, nullptr);
    ASSERT_TRUE(resized);
    PartitionAllocFunctions::Free(apply_distinct_tag(resized), nullptr);

    void* other =
        PartitionAllocFunctions::Malloc(kSize, kDefaultAllocToken, nullptr);
    ASSERT_TRUE(other);
    PartitionAllocFunctions::TryFreeDefault(apply_distinct_tag(other), nullptr);
  } else {
    PartitionAllocFunctions::Free(data, nullptr);
  }
}
#endif  // PA_BUILDFLAG(IS_APPLE) && PA_BUILDFLAG(HAS_MEMORY_TAGGING)

TEST(PartitionAllocAsMalloc, AllocTokenHasPointerValue) {
  EXPECT_FALSE(AllocTokenHasPointerValue(AllocToken(0)));
  EXPECT_FALSE(AllocTokenHasPointerValue(AllocToken(1)));
  EXPECT_FALSE(AllocTokenHasPointerValue(
      AllocToken(std::numeric_limits<size_t>::max() / 2)));
  EXPECT_TRUE(AllocTokenHasPointerValue(
      AllocToken((std::numeric_limits<size_t>::max() / 2) + 1)));
  EXPECT_TRUE(AllocTokenHasPointerValue(
      AllocToken(std::numeric_limits<size_t>::max())));

#if PA_BUILDFLAG(SHIM_SUPPORTS_ALLOC_TOKEN)
  EXPECT_FALSE(AllocTokenHasPointerValue(OnlySimpleDataAllocToken()));
  EXPECT_TRUE(AllocTokenHasPointerValue(HasPointerAllocToken()));
  EXPECT_TRUE(AllocTokenHasPointerValue(HasPointerArrayAllocToken()));
  EXPECT_TRUE(AllocTokenHasPointerValue(UintptrAllocToken()));
#endif
}

}  // namespace allocator_shim::internal
#endif  // !PA_BUILDFLAG(MEMORY_TOOL_REPLACES_ALLOCATOR) &&
        // PA_BUILDFLAG(USE_PARTITION_ALLOC)
