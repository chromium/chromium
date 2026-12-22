// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/vulkan/vulkan_allocation_callbacks.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <type_traits>

#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/immediate_crash.h"
#include "base/memory/aligned_memory.h"
#include "build/build_config.h"
#include "partition_alloc/buildflags.h"

#if BUILDFLAG(IS_APPLE)
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif

namespace gpu {

BASE_FEATURE(kVulkanAllocationCallbacks, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kVulkanAllocationCallbacksCrashOnOOM,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kVulkanAllocationCallbacksZeroInit,
             base::FEATURE_DISABLED_BY_DEFAULT);

namespace {

constinit std::atomic<bool> g_track_allocations{false};
constinit std::atomic<bool> g_saw_allocation{false};

void SawAllocation() {
  if (g_track_allocations.load(std::memory_order_relaxed)) [[unlikely]] {
    g_saw_allocation.store(true, std::memory_order_relaxed);
  }
}

size_t EffectiveAlignment(size_t alignment) {
  // Crash if the driver requested a bogus alignment from us.
  CHECK(alignment == 0 || std::has_single_bit(alignment));
  return std::max(alignment, sizeof(void*));
}

#if BUILDFLAG(IS_ANDROID)
#if PA_BUILDFLAG(USE_ALLOCATOR_SHIM)
// On Android, Chromium links with -Wl,-wrap,<alloc> to route Chromium code to
// PartitionAlloc while external driver libraries use Bionic's libc allocator
// (Scudo). Call the __real_* symbols to keep Vulkan driver host allocations on
// Scudo for the moment.
// TODO(https://crbug.com/594350824): This is done to make these hooks initially
// less disruptive. Most likely, we'll want to fully replace these with
// PartitionAlloc.
extern "C" {
void* __real_calloc(size_t nmemb, size_t size);
void* __real_memalign(size_t alignment, size_t size);
void __real_free(void* ptr);
size_t __real_malloc_usable_size(void* ptr);
}  // extern "C"

constexpr auto kRealCalloc = &__real_calloc;
constexpr auto kRealMemalign = &__real_memalign;
constexpr auto kRealFree = &__real_free;
constexpr auto kRealMallocUsableSize = &__real_malloc_usable_size;
#else
// Without the allocator shim, Chromium does not pass -Wl,-wrap,<alloc>, so
// __real_* symbols do not exist and standard libc symbols already resolve
// directly to the process allocator (Bionic's Scudo, or ASan under ASan).
constexpr auto kRealCalloc = &calloc;
constexpr auto kRealMemalign = &memalign;
constexpr auto kRealFree = &free;
constexpr auto kRealMallocUsableSize = &malloc_usable_size;
#endif  // PA_BUILDFLAG(USE_ALLOCATOR_SHIM)
#endif  // BUILDFLAG(IS_ANDROID)

// Only Windows without PartitionAlloc's shim provides both _aligned_realloc()
// and _aligned_recalloc() (and its UCRT _msize() cannot be called on
// _aligned_malloc() pointers). On all other platforms (including Windows with
// PartitionAlloc's shim, where _aligned_recalloc() is an unimplemented
// PA_CHECK(false) stub), Realloc() is implemented via GetUsableSize() +
// Alloc() + memcpy() + Free().
#define HAS_ALIGNED_REALLOC \
  (BUILDFLAG(IS_WIN) && !PA_BUILDFLAG(USE_ALLOCATOR_SHIM))

#if !HAS_ALIGNED_REALLOC
size_t GetUsableSize(void* ptr) {
#if BUILDFLAG(IS_ANDROID)
  return kRealMallocUsableSize(ptr);
#elif BUILDFLAG(IS_WIN)
  return _msize(ptr);
#elif BUILDFLAG(IS_APPLE)
  return malloc_size(ptr);
#else
  return malloc_usable_size(ptr);
#endif
}
#endif

void* AlignedAlloc(size_t size, size_t alignment) {
#if BUILDFLAG(IS_ANDROID)
  // Cannot use base::AlignedAlloc() here because it goes through
  // PartitionAlloc; we forward directly to Scudo for now (see kReal* above).
  // Can be simplified if we switch to using PartitionAlloc on Android.
  return kRealMemalign(alignment, size);
#else
  return base::AlignedAlloc(size, alignment);
#endif
}

void* AlignedCalloc(size_t size, size_t alignment) {
#if BUILDFLAG(IS_ANDROID)
  // Cannot use base::AlignedCalloc() here because it goes through
  // PartitionAlloc; we forward directly to Scudo for now (see kReal* above).
  // Can be simplified if we switch to using PartitionAlloc on Android.

  // Optimization: use calloc() when it already satisfies `alignment`, so the
  // allocator can return zeroed OS pages directly without memset(). Per C/C++,
  // calloc() guarantees alignment up to alignof(std::max_align_t) for
  // allocations of at least that size.
  if (alignment <= alignof(std::max_align_t) && size >= alignment) {
    return kRealCalloc(1, size);
  }
  void* ptr = kRealMemalign(alignment, size);
  if (ptr == nullptr) [[unlikely]] {
    return nullptr;
  }
  // Zero the full usable size (including allocator slack bytes) here rather
  // than in Realloc, because Realloc only knows GetUsableSize(original) and
  // cannot tell where the original requested size ended.
  // SAFETY: `ptr` has at least `GetUsableSize(ptr)` writable bytes.
  UNSAFE_BUFFERS(std::memset(ptr, 0, GetUsableSize(ptr)));
  return ptr;
#elif HAS_ALIGNED_REALLOC
  return base::AlignedCalloc(1, size, alignment);
#else
  void* ptr = base::AlignedCalloc(1, size, alignment);
  // Zero any allocator slack bytes beyond `size` here rather than in Realloc,
  // because Realloc only knows GetUsableSize(original) and cannot tell where
  // the original requested size ended.
  const size_t usable_size = GetUsableSize(ptr);
  if (usable_size > size) {
    // SAFETY: `ptr` has `usable_size` writable bytes and `usable_size > size`.
    UNSAFE_BUFFERS(
        std::memset(static_cast<uint8_t*>(ptr) + size, 0, usable_size - size));
  }
  return ptr;
#endif
}

}  // namespace

VulkanAllocationCallbacks::VulkanAllocationCallbacks()
    : crash_on_oom_(
          base::FeatureList::IsEnabled(kVulkanAllocationCallbacksCrashOnOOM)),
      callbacks_(
          base::FeatureList::IsEnabled(kVulkanAllocationCallbacksZeroInit)
              ? MakeCallbacks<true>()
              : MakeCallbacks<false>()) {}

VulkanAllocationCallbacks::~VulkanAllocationCallbacks() = default;

template <bool kZeroInit>
VkAllocationCallbacks VulkanAllocationCallbacks::MakeCallbacks() {
  static_assert(!std::is_move_constructible_v<VulkanAllocationCallbacks> &&
                !std::is_move_assignable_v<VulkanAllocationCallbacks>);
  return {
      // Class is non-movable, so it's safe to have a self-pointer.
      .pUserData = this,
      // Forward Vulkan C callbacks to the member methods below.
      .pfnAllocation = [](void* pUserData, size_t size, size_t alignment,
                          VkSystemAllocationScope allocationScope)
                           VKAPI_ATTR -> void* {
        return static_cast<VulkanAllocationCallbacks*>(pUserData)
            ->Alloc<kZeroInit>(size, alignment, allocationScope);
      },
      .pfnReallocation =
          [](void* pUserData, void* pOriginal, size_t size, size_t alignment,
             VkSystemAllocationScope allocationScope) VKAPI_ATTR -> void* {
        return static_cast<VulkanAllocationCallbacks*>(pUserData)
            ->Realloc<kZeroInit>(pOriginal, size, alignment, allocationScope);
      },
      .pfnFree =
          [](void* pUserData, void* pMemory) VKAPI_ATTR {
            static_cast<VulkanAllocationCallbacks*>(pUserData)->Free(pMemory);
          },
      .pfnInternalAllocation = nullptr,
      .pfnInternalFree = nullptr,
  };
}

template <bool kZeroInit>
void* VulkanAllocationCallbacks::Alloc(size_t size,
                                       size_t alignment,
                                       VkSystemAllocationScope) {
  SawAllocation();
  alignment = EffectiveAlignment(alignment);
  // Vulkan treats nullptr from pfnAllocation as OOM, and base::AlignedAlloc()
  // DCHECKs size > 0 (and memalign/calloc(0) may return nullptr), so allocate
  // at least 1 byte.
  size = std::max(size, size_t{1});
  void* ptr = kZeroInit ? AlignedCalloc(size, alignment)
                        : AlignedAlloc(size, alignment);
  if (ptr == nullptr) [[unlikely]] {
    if (crash_on_oom_) {
      base::ImmediateCrash();
    }
    return nullptr;
  }
  return ptr;
}

void VulkanAllocationCallbacks::Free(void* memory) {
  if (memory == nullptr) {
    return;
  }
  // TODO(https://crbug.com/594350824): If calling a dedicated PartitionRoot's
  // Free() directly (rather than the allocator shim's free()), check
  // IsManagedByPartitionAlloc(memory) and fall back to the system free for
  // mismatched driver frees (PowerVR 26.1 DDK; https://crbug.com/593445747).
#if BUILDFLAG(IS_ANDROID)
  kRealFree(memory);
#else
  base::AlignedFree(memory);
#endif
}

template <bool kZeroInit>
void* VulkanAllocationCallbacks::Realloc(
    void* original,
    size_t size,
    size_t alignment,
    VkSystemAllocationScope allocation_scope) {
  if (original == nullptr) {
    return Alloc<kZeroInit>(size, alignment, allocation_scope);
  }
  if (size == 0) {
    // Per the Vulkan spec, reallocating to size 0 frees `original` and returns
    // nullptr.
    Free(original);
    return nullptr;
  }

#if HAS_ALIGNED_REALLOC
  SawAllocation();
  alignment = EffectiveAlignment(alignment);
  void* new_ptr = kZeroInit ? _aligned_recalloc(original, 1, size, alignment)
                            : _aligned_realloc(original, size, alignment);
  if (new_ptr == nullptr) [[unlikely]] {
    if (crash_on_oom_) {
      base::ImmediateCrash();
    }
    return nullptr;
  }
  return new_ptr;
#else
  const size_t old_size = GetUsableSize(original);
  void* new_ptr = Alloc<kZeroInit>(size, alignment, allocation_scope);
  if (new_ptr == nullptr) [[unlikely]] {
    // Per the Vulkan spec, if reallocation fails, return nullptr and leave
    // `original` intact.
    return nullptr;
  }
  const size_t copy_size = std::min(old_size, size);
  if (copy_size > 0) {
    // SAFETY: `original` has at least `old_size` valid bytes and `new_ptr`
    // has at least `size` writable bytes; `copy_size = min(old_size, size)`.
    UNSAFE_BUFFERS(std::memcpy(new_ptr, original, copy_size));
  }
  Free(original);
  return new_ptr;
#endif
}

ScopedVulkanAllocationObserver::ScopedVulkanAllocationObserver() {
  g_saw_allocation.store(false, std::memory_order_relaxed);
  g_track_allocations.store(true, std::memory_order_release);
}

ScopedVulkanAllocationObserver::~ScopedVulkanAllocationObserver() {
  g_track_allocations.store(false, std::memory_order_release);
}

bool ScopedVulkanAllocationObserver::saw_allocation() const {
  return g_saw_allocation.load(std::memory_order_acquire);
}

}  // namespace gpu
