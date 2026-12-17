// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef PARTITION_ALLOC_INTERNAL_ALLOCATOR_H_
#define PARTITION_ALLOC_INTERNAL_ALLOCATOR_H_

#include <new>
#include <type_traits>

#include "partition_alloc/internal_allocator_forward.h"
#include "partition_alloc/partition_alloc_base/component_export.h"
#include "partition_alloc/partition_alloc_constants.h"
#include "partition_alloc/partition_alloc_public_constants.h"
#include "partition_alloc/partition_root.h"

#if defined(LEAK_SANITIZER)
#include <sanitizer/lsan_interface.h>
#endif

// Internal Allocator can be used to get heap allocations required to
// implement PartitionAlloc's feature.
// As Internal Allocator being PartitionAlloc with minimal configuration,
// it is not allowed to use this allocator for PA's core implementation to avoid
// reentrancy issues. Also don't use this when satisfying the very first PA-E
// allocation of the process.

namespace partition_alloc::internal {

PA_COMPONENT_EXPORT(PARTITION_ALLOC)
PartitionRoot& InternalAllocatorRoot();

// The flags of every allocation from the internal partition. It holds
// PartitionAlloc's own data (e.g. thread caches), so no hook may observe or
// serve the allocation. `kNoOverrideHooks` is spelled out rather than left
// implied by `kNoHooks`, so that the partition stays unhooked even if
// `kNoHooks` stops covering override hooks.
// `kNoMemoryToolOverride` is required not to replace InternalAllocator
// with sanitizers' (e.g. Asan) allocator.
// If using Asan allocator, one of the client:
// `SchedulerLoopQuarantineBranch::slots_`, which is used inside Asan's
// `IgnoreFreeHook()`, will cause reentering `IgnoreFreeHook()` again. The
// reentering is guarded but may cause memory leak or performance regressions.
// We should avoid the reentering as possible.
inline constexpr AllocFlags kInternalAllocFlags =
    AllocFlags::kNoHooks | AllocFlags::kNoOverrideHooks |
    AllocFlags::kNoMemoryToolOverride;
inline constexpr FreeFlags kInternalFreeFlags =
    FreeFlags::kNoHooks | FreeFlags::kNoMemoryToolOverride;

// A class that meets C++ named requirements, Allocator.
template <typename T>
typename InternalAllocator<T>::value_type* InternalAllocator<T>::allocate(
    std::size_t count) {
  PA_CHECK(count <=
           std::numeric_limits<std::size_t>::max() / sizeof(value_type));
  std::size_t size = count * sizeof(value_type);
  void* allocated_ptr =
      InternalAllocatorRoot().Alloc<kInternalAllocFlags>(size);
#if defined(LEAK_SANITIZER)
  // Register the allocated memory as a root region. Since root regions are
  // not considered as reachable, we have to register the regions which
  // point to quarantined allocations and early allocations.
  // So lsan_do_check_leak() will not detect quarantined allocations and
  // early allocations as direct leaks.
  // This is mainly not to treat quarantined objects by
  // `SchedulerLoopQuarantineBranch` as leaked.
  if (size > 0) [[likely]] {
    __lsan_register_root_region(allocated_ptr, size);
  }
#endif  // defined(LEAK_SANITIZER)
  return static_cast<value_type*>(allocated_ptr);
}
template <typename T>
void InternalAllocator<T>::deallocate(value_type* ptr, std::size_t count) {
#if defined(LEAK_SANITIZER)
  std::size_t size = count * sizeof(value_type);
  if (ptr && size > 0) [[likely]] {
    __lsan_unregister_root_region(ptr, size);
  }
#endif  // defined(LEAK_SANITIZER)
  InternalAllocatorRoot().Free<kInternalFreeFlags>(ptr);
}

// Create an object on heap in the internal partition.
template <typename T, typename... Args>
T* ConstructAtInternalPartition(Args&&... args) {
  void* memory = nullptr;
  if constexpr (alignof(T) > kAlignment) {
    memory = InternalAllocatorRoot().AlignedAlloc<kInternalAllocFlags>(
        alignof(T), sizeof(T));
  } else {
    memory = InternalAllocatorRoot().Alloc<kInternalAllocFlags>(sizeof(T));
  }
#if defined(LEAK_SANITIZER)
  // Register the allocated memory as a root region. Since root regions are
  // not considered as reachable, we have to register the regions which
  // point to quarantined allocations and early allocations.
  // So lsan_do_check_leak() will not detect quarantined allocations and
  // early allocations as direct leaks.
  __lsan_register_root_region(memory, sizeof(T));
#endif  // defined(LEAK_SANITIZER)
  return new (memory) T(std::forward<Args>(args)...);
}

// Destroy an object on heap in the internal partition.
template <typename T>
void DestroyAtInternalPartition(T* ptr) {
  // Destroying an array is not supported.
  static_assert(!std::is_array_v<T>);
  ptr->~T();
#if defined(LEAK_SANITIZER)
  __lsan_unregister_root_region(ptr, sizeof(T));
#endif  // defined(LEAK_SANITIZER)
  InternalAllocatorRoot().Free<kInternalFreeFlags>(ptr);
}

}  // namespace partition_alloc::internal

#endif  // PARTITION_ALLOC_INTERNAL_ALLOCATOR_H_
