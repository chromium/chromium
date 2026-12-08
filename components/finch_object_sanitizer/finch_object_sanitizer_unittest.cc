// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/finch_object_sanitizer/finch_object_sanitizer.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "base/compiler_specific.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/finch_object_sanitizer/config.h"
#include "partition_alloc/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
#include "partition_alloc/partition_alloc_constants.h"  // nogncheck
#include "partition_alloc/partition_root.h"             // nogncheck
#include "partition_alloc/shim/allocator_dispatch.h"
#include "partition_alloc/shim/allocator_shim.h"
#include "partition_alloc/shim/allocator_shim_default_dispatch_to_partition_alloc.h"
#include "partition_alloc/tagging.h"  // nogncheck

#if PA_BUILDFLAG(SHIM_SUPPORTS_ALLOC_TOKEN)
#if BUILDFLAG(IS_APPLE)
// On Apple, C malloc family __alloc_token_* symbols route through malloc zones
// without carrying an alloc_token parameter, whereas C++ operator new forwards
// the token directly to ShimCppNew().
extern "C" {
void* __alloc_token__Znwm(size_t size, size_t token_id);
}
#else
extern "C" {
void* __alloc_token_malloc(size_t size, size_t token_id) noexcept;
}
#endif
#endif

namespace finch_object_sanitizer {
namespace {

constexpr allocator_shim::AllocToken kHardenedToken(123);
constexpr allocator_shim::AllocToken kControlToken(456);

Config CreateTestConfig() {
  base::flat_map<allocator_shim::AllocToken, Mitigation> sites;
  sites.insert({kHardenedToken, Mitigation::kIntendedLeak});
  return Config(std::move(sites));
}

partition_alloc::PartitionRoot* GetIntendedLeakRootFromAddress(void* ptr) {
  auto* root = partition_alloc::PartitionRoot::GetRootFromAddress(ptr);
  return (root && root == allocator_shim::internal::PartitionAllocMalloc::
                              IntendedLeakAllocator())
             ? root
             : nullptr;
}

// Verifies the returned buffer is zeroed (fresh intended-leak pages are
// zero-filled regardless, so this checks the observable postcondition).
void ExpectZeroFilled(const void* ptr, size_t size) {
  // SAFETY: Callers allocate at least `size` bytes via the shim before calling.
  auto byte_span =
      UNSAFE_BUFFERS(base::span(static_cast<const uint8_t*>(ptr), size));
  for (uint8_t b : byte_span) {
    EXPECT_EQ(b, 0);
  }
}

TEST(FinchObjectSanitizerTest, EndToEndRoutingAndControl) {
  Config config = CreateTestConfig();
  ScopedFinchObjectSanitizerForTesting scoper(config);

  const allocator_shim::AllocatorDispatch* chain_head =
      allocator_shim::GetAllocatorDispatchChainHeadForTesting();
  ASSERT_NE(chain_head, nullptr);

  // Hardened allocation should route to intended-leak root.
  void* hardened_ptr = chain_head->alloc_function(64, kHardenedToken, nullptr);
  ASSERT_NE(hardened_ptr, nullptr);
  EXPECT_NE(GetIntendedLeakRootFromAddress(hardened_ptr), nullptr);

  // Control unhardened allocation should NOT route to intended-leak root.
  void* control_ptr = chain_head->alloc_function(64, kControlToken, nullptr);
  ASSERT_NE(control_ptr, nullptr);
  EXPECT_EQ(GetIntendedLeakRootFromAddress(control_ptr), nullptr);

  chain_head->free_function(hardened_ptr, nullptr);
  chain_head->free_function(control_ptr, nullptr);
}

TEST(FinchObjectSanitizerTest, FreeIntendedLeaksAndSanitizes) {
  Config config = CreateTestConfig();
  ScopedFinchObjectSanitizerForTesting scoper(config);

  const allocator_shim::AllocatorDispatch* chain_head =
      allocator_shim::GetAllocatorDispatchChainHeadForTesting();
  ASSERT_NE(chain_head, nullptr);

  constexpr size_t kSize = 128;
  // Neither free entry is intercepted; the default dispatch finds the root from
  // the pointer in both.
  for (bool sized_free : {false, true}) {
    SCOPED_TRACE(sized_free ? "free_with_size_function" : "free_function");
    void* ptr = chain_head->alloc_function(kSize, kHardenedToken, nullptr);
    ASSERT_NE(ptr, nullptr);

    // SAFETY: `ptr` is a valid allocation of at least `kSize` bytes.
    UNSAFE_BUFFERS(std::memset(ptr, 0x5A, kSize));
    if (sized_free) {
      chain_head->free_with_size_function(ptr, kSize, nullptr);
    } else {
      chain_head->free_function(ptr, nullptr);
    }

    // Intended-leak frees zap memory with kIntendedLeakQuarantineMarker. Retag
    // before reading so the post-free inspection is MTE-safe.
    void* tagged_ptr = partition_alloc::tagging::LoadTagFromMemory(ptr);
    // SAFETY: Intended-leak slots remain mapped and readable after free.
    auto word_span = UNSAFE_BUFFERS(base::span(
        static_cast<const uint64_t*>(tagged_ptr), kSize / sizeof(uint64_t)));
    for (uint64_t word : word_span) {
      EXPECT_EQ(word & partition_alloc::internal::kIntendedLeakQuarantineMask,
                partition_alloc::internal::kIntendedLeakQuarantineMarker);
    }
  }
}

TEST(FinchObjectSanitizerTest, ReallocStaysInIntendedLeakRoot) {
  Config config = CreateTestConfig();
  ScopedFinchObjectSanitizerForTesting scoper(config);

  const allocator_shim::AllocatorDispatch* chain_head =
      allocator_shim::GetAllocatorDispatchChainHeadForTesting();
  ASSERT_NE(chain_head, nullptr);

  void* ptr = chain_head->alloc_function(64, kHardenedToken, nullptr);
  ASSERT_NE(ptr, nullptr);
  EXPECT_NE(GetIntendedLeakRootFromAddress(ptr), nullptr);

  // realloc is not intercepted. The default dispatch keeps a pointer from the
  // intended-leak root in that root, whatever token the realloc call carries.
  void* grown_ptr =
      chain_head->realloc_function(ptr, 4096, kControlToken, nullptr);
  ASSERT_NE(grown_ptr, nullptr);
  EXPECT_NE(GetIntendedLeakRootFromAddress(grown_ptr), nullptr);

  chain_head->free_function(grown_ptr, nullptr);
}

TEST(FinchObjectSanitizerTest, AllocationEntryPoints) {
  Config config = CreateTestConfig();
  ScopedFinchObjectSanitizerForTesting scoper(config);

  const allocator_shim::AllocatorDispatch* chain_head =
      allocator_shim::GetAllocatorDispatchChainHeadForTesting();
  ASSERT_NE(chain_head, nullptr);

  // alloc_unchecked_function
  {
    void* ptr =
        chain_head->alloc_unchecked_function(64, kHardenedToken, nullptr);
    ASSERT_NE(ptr, nullptr);
    EXPECT_NE(GetIntendedLeakRootFromAddress(ptr), nullptr);
    chain_head->free_function(ptr, nullptr);
  }

  // alloc_zero_initialized_function
  {
    constexpr size_t kNum = 4;
    constexpr size_t kElemSize = 16;
    void* ptr = chain_head->alloc_zero_initialized_function(
        kNum, kElemSize, kHardenedToken, nullptr);
    ASSERT_NE(ptr, nullptr);
    EXPECT_NE(GetIntendedLeakRootFromAddress(ptr), nullptr);

    ExpectZeroFilled(ptr, kNum * kElemSize);
    chain_head->free_function(ptr, nullptr);
  }

  // Aligned entry points across sub-pointer (4), default (16), and
  // over-aligned (64) alignments.
  for (size_t alignment : {4u, 16u, 64u}) {
    // alloc_aligned_function (alignment, size)
    {
      void* ptr = chain_head->alloc_aligned_function(alignment, 64,
                                                     kHardenedToken, nullptr);
      ASSERT_NE(ptr, nullptr);
      EXPECT_NE(GetIntendedLeakRootFromAddress(ptr), nullptr);
      EXPECT_EQ(reinterpret_cast<uintptr_t>(ptr) % alignment, 0u);
      chain_head->free_function(ptr, nullptr);
    }

    // alloc_aligned_unchecked_function (alignment, size)
    {
      void* ptr = chain_head->alloc_aligned_unchecked_function(
          alignment, 64, kHardenedToken, nullptr);
      ASSERT_NE(ptr, nullptr);
      EXPECT_NE(GetIntendedLeakRootFromAddress(ptr), nullptr);
      EXPECT_EQ(reinterpret_cast<uintptr_t>(ptr) % alignment, 0u);
      chain_head->free_function(ptr, nullptr);
    }

    // aligned_malloc_function (size, alignment)
    {
      void* ptr = chain_head->aligned_malloc_function(64, alignment,
                                                      kHardenedToken, nullptr);
      ASSERT_NE(ptr, nullptr);
      EXPECT_NE(GetIntendedLeakRootFromAddress(ptr), nullptr);
      EXPECT_EQ(reinterpret_cast<uintptr_t>(ptr) % alignment, 0u);
      EXPECT_GE(partition_alloc::PartitionRoot::GetExternalUsableSize(ptr),
                64u);
      chain_head->free_function(ptr, nullptr);
    }
  }
}

#if PA_BUILDFLAG(SHIM_SUPPORTS_ALLOC_TOKEN)
TEST(FinchObjectSanitizerTest, AllocTokenABISymbolRouting) {
  Config config = CreateTestConfig();
  ScopedFinchObjectSanitizerForTesting scoper(config);

#if BUILDFLAG(IS_APPLE)
  auto alloc_with_token = [](size_t size, size_t token) {
    return __alloc_token__Znwm(size, token);
  };
  auto free_ptr = [](void* ptr) { ::operator delete(ptr); };
#else
  auto alloc_with_token = [](size_t size, size_t token) {
    return __alloc_token_malloc(size, token);
  };
  auto free_ptr = [](void* ptr) { free(ptr); };
#endif

  void* hardened_ptr = alloc_with_token(64, kHardenedToken.value());
  ASSERT_NE(hardened_ptr, nullptr);
  EXPECT_NE(GetIntendedLeakRootFromAddress(hardened_ptr), nullptr);
  free_ptr(hardened_ptr);

  void* control_ptr = alloc_with_token(64, kControlToken.value());
  ASSERT_NE(control_ptr, nullptr);
  EXPECT_EQ(GetIntendedLeakRootFromAddress(control_ptr), nullptr);
  free_ptr(control_ptr);
}
#endif

TEST(FinchObjectSanitizerTest, ScopedUninstallRestoresAllocator) {
  {
    Config config = CreateTestConfig();
    ScopedFinchObjectSanitizerForTesting scoper(config);

    const allocator_shim::AllocatorDispatch* chain_head =
        allocator_shim::GetAllocatorDispatchChainHeadForTesting();
    void* ptr = chain_head->alloc_function(64, kHardenedToken, nullptr);
    EXPECT_NE(GetIntendedLeakRootFromAddress(ptr), nullptr);
    chain_head->free_function(ptr, nullptr);
  }

  // After scoper exits, the dispatch is uninstalled.
  const allocator_shim::AllocatorDispatch* chain_head =
      allocator_shim::GetAllocatorDispatchChainHeadForTesting();
  void* ptr = chain_head->alloc_function(64, kHardenedToken, nullptr);
  EXPECT_EQ(GetIntendedLeakRootFromAddress(ptr), nullptr);
  chain_head->free_function(ptr, nullptr);
}

TEST(FinchObjectSanitizerTest, DuplicateInstallIsIgnored) {
  Config config = CreateTestConfig();
  ScopedFinchObjectSanitizerForTesting scoper(config);
  EXPECT_FALSE(InstallForTesting(config));
}

TEST(FinchObjectSanitizerTest, InitializeViaFeatureList) {
  constexpr allocator_shim::AllocToken kFeatureHardenedToken(777);

  // Each block uninstalls on scope exit, so that a failed assertion does not
  // leave the dispatch installed for the tests that follow.

  // Disabled feature does not install.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(kFinchObjectSanitizer);
    Initialize();
    base::ScopedClosureRunner uninstall(base::BindOnce(&UninstallForTesting));
    const allocator_shim::AllocatorDispatch* chain_head =
        allocator_shim::GetAllocatorDispatchChainHeadForTesting();
    void* ptr = chain_head->alloc_function(64, kFeatureHardenedToken, nullptr);
    EXPECT_EQ(GetIntendedLeakRootFromAddress(ptr), nullptr);
    chain_head->free_function(ptr, nullptr);
  }

  // Empty param, invalid JSON, and a config that only has a block for another
  // process type do not install.
  for (const char* bad_config :
       {"", "not-json", "{\"renderer\": {\"777\": \"intended_leak\"}}"}) {
    SCOPED_TRACE(bad_config);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kFinchObjectSanitizer,
        {{kFinchObjectSanitizerConfigParamName, bad_config}});
    Initialize();
    base::ScopedClosureRunner uninstall(base::BindOnce(&UninstallForTesting));
    const allocator_shim::AllocatorDispatch* chain_head =
        allocator_shim::GetAllocatorDispatchChainHeadForTesting();
    void* ptr = chain_head->alloc_function(64, kFeatureHardenedToken, nullptr);
    EXPECT_EQ(GetIntendedLeakRootFromAddress(ptr), nullptr);
    chain_head->free_function(ptr, nullptr);
  }

  // Valid config for the current process type ("browser" in unit tests)
  // installs and routes matching allocations.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kFinchObjectSanitizer,
        {{kFinchObjectSanitizerConfigParamName,
          "{\"browser\": {\"777\": \"intended_leak\"}}"}});
    Initialize();
    base::ScopedClosureRunner uninstall(base::BindOnce(&UninstallForTesting));

    const allocator_shim::AllocatorDispatch* chain_head =
        allocator_shim::GetAllocatorDispatchChainHeadForTesting();
    ASSERT_NE(chain_head, nullptr);

    void* hardened_ptr =
        chain_head->alloc_function(64, kFeatureHardenedToken, nullptr);
    ASSERT_NE(hardened_ptr, nullptr);
    EXPECT_NE(GetIntendedLeakRootFromAddress(hardened_ptr), nullptr);

    void* control_ptr = chain_head->alloc_function(64, kControlToken, nullptr);
    ASSERT_NE(control_ptr, nullptr);
    EXPECT_EQ(GetIntendedLeakRootFromAddress(control_ptr), nullptr);

    chain_head->free_function(hardened_ptr, nullptr);
    chain_head->free_function(control_ptr, nullptr);
  }
}

}  // namespace
}  // namespace finch_object_sanitizer

#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
