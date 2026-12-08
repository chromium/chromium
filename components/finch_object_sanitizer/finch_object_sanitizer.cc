// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/finch_object_sanitizer/finch_object_sanitizer.h"

#include "base/feature_list.h"
#include "partition_alloc/buildflags.h"

// Guarded on USE_PARTITION_ALLOC_AS_MALLOC rather than also
// SHIM_SUPPORTS_ALLOC_TOKEN so unit tests can exercise dispatch routing with
// explicit AllocToken values on builds without compiler alloc_token support.
// Production MemorySystem::Initialize() calls Initialize() only when both
// buildflags are enabled.
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
#include <atomic>
#include <bit>
#include <cstddef>
#include <memory>
#include <string>
#include <tuple>

#include "base/allocator/partition_alloc_support.h"  // nogncheck
#include "base/metrics/field_trial_params.h"
#include "base/no_destructor.h"
#include "base/numerics/checked_math.h"
#include "base/synchronization/lock.h"
#include "partition_alloc/allocation_guard.h"  // nogncheck
#include "partition_alloc/partition_alloc_base/compiler_specific.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_constants.h"  // nogncheck
#include "partition_alloc/partition_root.h"             // nogncheck
#include "partition_alloc/shim/allocator_dispatch.h"
#include "partition_alloc/shim/allocator_shim.h"
#include "partition_alloc/shim/allocator_shim_default_dispatch_to_partition_alloc.h"
#endif

namespace finch_object_sanitizer {

BASE_FEATURE(kFinchObjectSanitizer, base::FEATURE_DISABLED_BY_DEFAULT);

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
namespace {

std::atomic<const Config*> g_current_config{nullptr};
std::atomic<bool> g_is_installed{false};
allocator_shim::AllocatorDispatch g_dispatch;

// Production calls Initialize() once during early startup; this lock
// synchronizes InstallForTesting() and UninstallForTesting().
base::Lock& GetInstallLock() {
  static base::NoDestructor<base::Lock> lock;
  return *lock;
}

PA_ALWAYS_INLINE bool IsHardenedSite(allocator_shim::AllocToken alloc_token) {
  if (alloc_token.value() == 0) {
    return false;
  }
  // Relaxed, like the plain read of `g_dispatch.next`: InstallInternal() stores
  // the config before InsertAllocatorDispatch() makes this dispatch reachable
  // behind its seq_cst fence, and the pointer is never reset to nullptr.
  const Config* config = g_current_config.load(std::memory_order_relaxed);
  // Compare with the mitigation rather than calling has_value(), so that a
  // mitigation added later is not routed to the intended-leak root by accident.
  return config->FindMitigation(alloc_token) == Mitigation::kIntendedLeak;
}

template <
    partition_alloc::AllocFlags flags = partition_alloc::AllocFlags::kNone>
PA_ALWAYS_INLINE void* AllocFromIntendedLeak(size_t size) {
  // As in the default dispatch, the allocator must not be reentered from here.
  partition_alloc::ScopedDisallowAllocations guard{};
  // `kNoHooks` matches the default PartitionAlloc malloc dispatch. Because this
  // dispatch is installed last and returns directly rather than forwarding to
  // `g_dispatch.next`, hardened allocations bypass downstream samplers and
  // profilers (PoissonAllocationSampler, heap profiler, GWP-ASan), while frees
  // still traverse the full shim chain.
  return allocator_shim::internal::PartitionAllocMalloc::IntendedLeakAllocator()
      ->Alloc<partition_alloc::AllocFlags::kNoHooks | flags>(size);
}

template <
    partition_alloc::AllocFlags flags = partition_alloc::AllocFlags::kNone>
PA_ALWAYS_INLINE void* AlignedAllocFromIntendedLeak(size_t alignment,
                                                    size_t size) {
  partition_alloc::ScopedDisallowAllocations guard{};
  auto* root =
      allocator_shim::internal::PartitionAllocMalloc::IntendedLeakAllocator();
  // Mirror AllocateAlignedMemory() in the default dispatch: PartitionAlloc's
  // regular Alloc() already satisfies alignments up to `kAlignment`, whereas
  // AlignedAlloc() requires alignment to be a multiple of sizeof(void*).
  if (alignment <= partition_alloc::internal::kAlignment) {
    PA_CHECK(std::has_single_bit(alignment));
    return root->Alloc<partition_alloc::AllocFlags::kNoHooks | flags>(size);
  }
  return root->AlignedAlloc<partition_alloc::AllocFlags::kNoHooks | flags>(
      alignment, size);
}

void* HardenedAlloc(size_t size,
                    allocator_shim::AllocToken alloc_token,
                    void* context) {
  if (IsHardenedSite(alloc_token)) [[unlikely]] {
    return AllocFromIntendedLeak(size);
  }
  PA_MUSTTAIL return g_dispatch.next->alloc_function(size, alloc_token,
                                                     context);
}

void* HardenedAllocUnchecked(size_t size,
                             allocator_shim::AllocToken alloc_token,
                             void* context) {
  if (IsHardenedSite(alloc_token)) [[unlikely]] {
    return AllocFromIntendedLeak<partition_alloc::AllocFlags::kReturnNull>(
        size);
  }
  PA_MUSTTAIL return g_dispatch.next->alloc_unchecked_function(
      size, alloc_token, context);
}

void* HardenedAllocZeroInitialized(size_t n,
                                   size_t size,
                                   allocator_shim::AllocToken alloc_token,
                                   void* context) {
  if (IsHardenedSite(alloc_token)) [[unlikely]] {
    size_t total_size = base::CheckMul(n, size).ValueOrDie();
    return AllocFromIntendedLeak<partition_alloc::AllocFlags::kZeroFill>(
        total_size);
  }
  PA_MUSTTAIL return g_dispatch.next->alloc_zero_initialized_function(
      n, size, alloc_token, context);
}

void* HardenedAllocAligned(size_t alignment,
                           size_t size,
                           allocator_shim::AllocToken alloc_token,
                           void* context) {
  if (IsHardenedSite(alloc_token)) [[unlikely]] {
    return AlignedAllocFromIntendedLeak(alignment, size);
  }
  PA_MUSTTAIL return g_dispatch.next->alloc_aligned_function(
      alignment, size, alloc_token, context);
}

void* HardenedAllocAlignedUnchecked(size_t alignment,
                                    size_t size,
                                    allocator_shim::AllocToken alloc_token,
                                    void* context) {
  if (IsHardenedSite(alloc_token)) [[unlikely]] {
    return AlignedAllocFromIntendedLeak<
        partition_alloc::AllocFlags::kReturnNull>(alignment, size);
  }
  PA_MUSTTAIL return g_dispatch.next->alloc_aligned_unchecked_function(
      alignment, size, alloc_token, context);
}

void* HardenedAlignedMalloc(size_t size,
                            size_t alignment,
                            allocator_shim::AllocToken alloc_token,
                            void* context) {
  if (IsHardenedSite(alloc_token)) [[unlikely]] {
    return AlignedAllocFromIntendedLeak(alignment, size);
  }
  PA_MUSTTAIL return g_dispatch.next->aligned_malloc_function(
      size, alignment, alloc_token, context);
}

allocator_shim::AllocatorDispatch CreateDispatch() {
  allocator_shim::AllocatorDispatch dispatch{};
  dispatch.alloc_function = &HardenedAlloc;
  dispatch.alloc_unchecked_function = &HardenedAllocUnchecked;
  dispatch.alloc_zero_initialized_function = &HardenedAllocZeroInitialized;
  dispatch.alloc_aligned_function = &HardenedAllocAligned;
  dispatch.alloc_aligned_unchecked_function = &HardenedAllocAlignedUnchecked;
  dispatch.aligned_malloc_function = &HardenedAlignedMalloc;
  // Entries left nullptr are copied directly from `next` by
  // InsertAllocatorDispatch(), avoiding an extra dispatch hop:
  // - alloc_zero_initialized_unchecked_function,
  //   aligned_malloc_unchecked_function and aligned_calloc_unchecked_function
  //   have no caller that passes a token: allocator_shim::UncheckedCalloc(),
  //   UncheckedAlignedAlloc() and UncheckedAlignedCalloc() use
  //   kDefaultAllocToken.
  // - free_* and size/query hooks require no per-site routing.
  // - realloc_* / aligned_realloc_* of existing hardened pointers already stay
  //   in the intended-leak root via PartitionAlloc and the default dispatch;
  //   realloc(nullptr, n) from a hardened site is not intercepted.
  // - batch_malloc_function (Apple) has no AllocToken parameter.
  return dispatch;
}

bool InstallInternal(const Config& config) {
  if (config.empty()) {
    return false;
  }
  auto owned_config = std::make_unique<Config>(config);
  base::AutoLock lock(GetInstallLock());
  if (g_is_installed.load(std::memory_order_relaxed)) {
    return false;
  }
  // Create the intended-leak root before any allocation can be routed to it, so
  // that the root is never initialized from inside an allocation.
  std::ignore =
      allocator_shim::internal::PartitionAllocMalloc::IntendedLeakAllocator();
  // Published Configs are intentionally immortal because readers on the fast
  // allocation path access `g_current_config` lock-free without
  // synchronization. Re-writing `g_dispatch` happens only in tests after
  // RemoveAllocatorDispatchForTesting().
  g_current_config.store(owned_config.release(), std::memory_order_release);
  g_dispatch = CreateDispatch();
  allocator_shim::InsertAllocatorDispatch(&g_dispatch);
  g_is_installed.store(true, std::memory_order_release);
  return true;
}

}  // namespace

void Initialize() {
  if (!base::FeatureList::IsEnabled(kFinchObjectSanitizer)) {
    return;
  }
  if (g_is_installed.load(std::memory_order_acquire)) {
    return;
  }
  std::string config_json = base::GetFieldTrialParamValueByFeature(
      kFinchObjectSanitizer, kFinchObjectSanitizerConfigParamName);
  if (config_json.empty()) {
    return;
  }
  std::string process_type = base::allocator::GetProcessTypeIdentifier();
  auto config = Config::Create(config_json, process_type);
  if (!config.has_value() || config->empty()) {
    return;
  }
  InstallInternal(*config);
}

bool InstallForTesting(const Config& config) {
  return InstallInternal(config);
}

void UninstallForTesting() {
  base::AutoLock lock(GetInstallLock());
  if (!g_is_installed.load(std::memory_order_relaxed)) {
    return;
  }
  allocator_shim::RemoveAllocatorDispatchForTesting(&g_dispatch);  // IN-TEST
  // Leave the published config instance immortal so in-flight allocations
  // cannot encounter a use-after-free.
  g_is_installed.store(false, std::memory_order_release);
}
#else
void Initialize() {}

bool InstallForTesting(const Config& config) {
  return false;
}

void UninstallForTesting() {}
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

ScopedFinchObjectSanitizerForTesting::ScopedFinchObjectSanitizerForTesting(
    const Config& config)
    : installed_(InstallForTesting(config)) {}

ScopedFinchObjectSanitizerForTesting::~ScopedFinchObjectSanitizerForTesting() {
  if (installed_) {
    UninstallForTesting();  // IN-TEST
  }
}

}  // namespace finch_object_sanitizer
