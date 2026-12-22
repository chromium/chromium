// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/vulkan/vulkan_allocation_callbacks.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <utility>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace gpu {
namespace {

class TestVulkanAllocationCallbacks : private VulkanAllocationCallbacks {
 public:
  using VulkanAllocationCallbacks::callbacks;

  void* Alloc(
      size_t size,
      size_t alignment,
      VkSystemAllocationScope scope = VK_SYSTEM_ALLOCATION_SCOPE_OBJECT) const {
    const VkAllocationCallbacks* cb = callbacks();
    return cb->pfnAllocation(cb->pUserData, size, alignment, scope);
  }

  void* Realloc(void* original,
                size_t size,
                size_t alignment,
                VkSystemAllocationScope scope =
                    VK_SYSTEM_ALLOCATION_SCOPE_COMMAND) const {
    const VkAllocationCallbacks* cb = callbacks();
    return cb->pfnReallocation(cb->pUserData, original, size, alignment, scope);
  }

  void Free(void* memory) const {
    const VkAllocationCallbacks* cb = callbacks();
    cb->pfnFree(cb->pUserData, memory);
  }
};

// Verifies aligned allocation across power-of-2 alignments, size 0, and
// null-pointer frees.
TEST(VulkanAllocationCallbacksTest, BasicAllocAndFree) {
  TestVulkanAllocationCallbacks allocator;
  const VkAllocationCallbacks* cb = allocator.callbacks();
  ASSERT_NE(cb, nullptr);
  ASSERT_NE(cb->pfnAllocation, nullptr);
  ASSERT_NE(cb->pfnReallocation, nullptr);
  ASSERT_NE(cb->pfnFree, nullptr);

  // Freeing nullptr must be a safe no-op per the Vulkan specification.
  allocator.Free(nullptr);

  // Test power-of-2 alignments from 1 up to 4096.
  for (size_t align = 1; align <= 4096; align <<= 1) {
    for (size_t size : {size_t{0}, size_t{1}, size_t{7}, size_t{64},
                        size_t{1024}, size_t{8192}}) {
      void* ptr = allocator.Alloc(size, align);
      ASSERT_NE(ptr, nullptr);
      EXPECT_EQ(reinterpret_cast<uintptr_t>(ptr) % align, 0u)
          << "alignment=" << align << " size=" << size;
      if (size > 0) {
        // SAFETY: `Alloc` succeeded for `size` bytes.
        auto bytes =
            UNSAFE_BUFFERS(base::span(static_cast<uint8_t*>(ptr), size));
        std::ranges::fill(bytes, uint8_t{0xAB});
      }
      allocator.Free(ptr);
    }
  }
}

// Verifies allocations are zero-initialized even when reusing a recently freed
// dirty slot across both standard (calloc) and over-aligned (memalign+memset)
// paths.
TEST(VulkanAllocationCallbacksTest, ReusedSlotsAreZeroInitialized) {
  base::test::ScopedFeatureList features(kVulkanAllocationCallbacksZeroInit);
  TestVulkanAllocationCallbacks allocator;
  for (size_t align : {size_t{8}, size_t{16}, size_t{64}, size_t{256}}) {
    constexpr size_t kSize = 128;
    void* dirty = allocator.Alloc(kSize, align);
    ASSERT_NE(dirty, nullptr);
    // SAFETY: `Alloc` succeeded for `kSize` bytes.
    std::ranges::fill(
        UNSAFE_BUFFERS(base::span(static_cast<uint8_t*>(dirty), kSize)),
        uint8_t{0xCD});
    allocator.Free(dirty);

    void* fresh = allocator.Alloc(kSize, align);
    ASSERT_NE(fresh, nullptr);
    // SAFETY: `Alloc` succeeded for `kSize` bytes.
    auto bytes =
        UNSAFE_BUFFERS(base::span(static_cast<uint8_t*>(fresh), kSize));
    EXPECT_TRUE(std::ranges::all_of(bytes, [](uint8_t b) { return b == 0; }))
        << "alignment=" << align;
    allocator.Free(fresh);
  }
}

// Verifies Realloc's Vulkan-spec edge cases (null original pointer,
// growing/shrinking while preserving data and alignment, zero-initialized grown
// tails across both standard/calloc and over-aligned/memalign paths, and size 0
// freeing).
TEST(VulkanAllocationCallbacksTest, ReallocationSemantics) {
  base::test::ScopedFeatureList features(kVulkanAllocationCallbacksZeroInit);
  TestVulkanAllocationCallbacks allocator;

  for (const auto [initial_size, align] :
       {std::pair{size_t{33}, size_t{16}}, std::pair{size_t{32}, size_t{64}}}) {
    // Dirty a slightly larger slot of the same alignment first so any unzeroed
    // allocator slack bytes beyond `initial_size` are deterministically
    // non-zero if reused.
    void* dirty =
        allocator.Alloc(64, align, VK_SYSTEM_ALLOCATION_SCOPE_COMMAND);
    ASSERT_NE(dirty, nullptr);
    // SAFETY: `Alloc` succeeded for 64 bytes.
    std::ranges::fill(
        UNSAFE_BUFFERS(base::span(static_cast<uint8_t*>(dirty), 64u)),
        uint8_t{0xEE});
    allocator.Free(dirty);

    // Reallocating nullptr behaves like allocation.
    auto* ptr =
        static_cast<uint8_t*>(allocator.Realloc(nullptr, initial_size, align));
    ASSERT_NE(ptr, nullptr);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(ptr) % align, 0u);
    // SAFETY: `Realloc` succeeded for `initial_size` bytes.
    auto initial = UNSAFE_BUFFERS(base::span(ptr, initial_size));
    for (size_t i = 0; i < initial.size(); ++i) {
      initial[i] = static_cast<uint8_t>(i + 1);
    }

    // Grow allocation and verify data preservation, alignment, and zeroed tail.
    ptr = static_cast<uint8_t*>(allocator.Realloc(ptr, 256, align));
    ASSERT_NE(ptr, nullptr);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(ptr) % align, 0u);
    // SAFETY: `Realloc` succeeded for 256 bytes.
    auto grown = UNSAFE_BUFFERS(base::span(ptr, 256u));
    for (size_t i = 0; i < initial_size; ++i) {
      EXPECT_EQ(grown[i], static_cast<uint8_t>(i + 1));
    }
    EXPECT_TRUE(std::ranges::all_of(grown.subspan(initial_size),
                                    [](uint8_t b) { return b == 0; }))
        << "initial_size=" << initial_size << " align=" << align;
    std::ranges::fill(grown.subspan(initial_size), uint8_t{0x5A});

    // Shrink allocation and verify prefix preservation.
    ptr = static_cast<uint8_t*>(allocator.Realloc(ptr, 16, align));
    ASSERT_NE(ptr, nullptr);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(ptr) % align, 0u);
    // SAFETY: `Realloc` succeeded for 16 bytes.
    auto shrunk = UNSAFE_BUFFERS(base::span(ptr, 16u));
    for (size_t i = 0; i < shrunk.size(); ++i) {
      EXPECT_EQ(shrunk[i], static_cast<uint8_t>(i + 1));
    }

    // Reallocating to size 0 frees the block and returns nullptr.
    EXPECT_EQ(allocator.Realloc(ptr, 0, align), nullptr);
  }
}

// Verifies ScopedVulkanAllocationObserver detects allocations made while it is
// active and starts clean on construction.
TEST(VulkanAllocationCallbacksTest, ScopedObserverDetectsAllocation) {
  TestVulkanAllocationCallbacks allocator;
  ScopedVulkanAllocationObserver observer;
  EXPECT_FALSE(observer.saw_allocation());
  void* ptr = allocator.Alloc(16, 8);
  ASSERT_NE(ptr, nullptr);
  EXPECT_TRUE(observer.saw_allocation());
  allocator.Free(ptr);
}

// Verifies we fail fast if a driver violates Vulkan's power-of-2 alignment
// precondition.
TEST(VulkanAllocationCallbacksDeathTest, NonPowerOfTwoAlignmentCrashes) {
  TestVulkanAllocationCallbacks allocator;
  EXPECT_DEATH_IF_SUPPORTED(allocator.Alloc(64, 24), "");
}

// Verifies the core OOM hardening invariant: with
// kVulkanAllocationCallbacksCrashOnOOM enabled, allocation failure crashes
// deterministically rather than returning nullptr to a driver.
TEST(VulkanAllocationCallbacksDeathTest, HugeAllocationCrashes) {
  base::test::ScopedFeatureList features(kVulkanAllocationCallbacksCrashOnOOM);
  TestVulkanAllocationCallbacks allocator;
  EXPECT_DEATH_IF_SUPPORTED(
      allocator.Alloc(std::numeric_limits<size_t>::max() / 2, 16), "");
}

#if BUILDFLAG(IS_ANDROID)
// Verifies that on Android (where Scudo returns nullptr on OOM), disabling
// kVulkanAllocationCallbacksCrashOnOOM returns nullptr instead of crashing and
// leaves `original` intact on failed Realloc.
TEST(VulkanAllocationCallbacksTest, HugeAllocationReturnsNullWhenNotCrashing) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(kVulkanAllocationCallbacksCrashOnOOM);
  TestVulkanAllocationCallbacks allocator;
  EXPECT_EQ(allocator.Alloc(std::numeric_limits<size_t>::max() / 2, 16),
            nullptr);

  void* ptr = allocator.Alloc(32, 16);
  ASSERT_NE(ptr, nullptr);
  EXPECT_EQ(allocator.Realloc(ptr, std::numeric_limits<size_t>::max() / 2, 16),
            nullptr);
  allocator.Free(ptr);
}
#endif

}  // namespace
}  // namespace gpu
