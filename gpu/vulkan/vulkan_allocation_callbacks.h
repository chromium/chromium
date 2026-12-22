// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GPU_VULKAN_VULKAN_ALLOCATION_CALLBACKS_H_
#define GPU_VULKAN_VULKAN_ALLOCATION_CALLBACKS_H_

#include <vulkan/vulkan_core.h>

#include "base/component_export.h"
#include "base/feature_list.h"

namespace gpu {

// Kill-switch feature controlling whether Vulkan host allocations are routed
// through VulkanAllocationCallbacks.
COMPONENT_EXPORT(VULKAN_ALLOCATOR)
BASE_DECLARE_FEATURE(kVulkanAllocationCallbacks);

// Controls whether VulkanAllocationCallbacks crashes deterministically on
// out-of-memory instead of returning nullptr (relevant on platforms whose
// underlying allocator can return nullptr, e.g. Android Scudo).
COMPONENT_EXPORT(VULKAN_ALLOCATOR)
BASE_DECLARE_FEATURE(kVulkanAllocationCallbacksCrashOnOOM);

// Controls whether Vulkan host allocations routed through
// VulkanAllocationCallbacks are zero-initialized.
COMPONENT_EXPORT(VULKAN_ALLOCATOR)
BASE_DECLARE_FEATURE(kVulkanAllocationCallbacksZeroInit);

// Owns a VkAllocationCallbacks instance forwarding host allocations to Bionic's
// Scudo allocator on Android (or the process allocator on other platforms).
// Must outlive the Vulkan object(s) it is passed to (i.e. destroy after
// vkDestroyInstance / vkDestroyDevice).
class COMPONENT_EXPORT(VULKAN_ALLOCATOR) VulkanAllocationCallbacks {
 public:
  VulkanAllocationCallbacks();
  VulkanAllocationCallbacks(const VulkanAllocationCallbacks&) = delete;
  VulkanAllocationCallbacks& operator=(const VulkanAllocationCallbacks&) =
      delete;
  ~VulkanAllocationCallbacks();

  const VkAllocationCallbacks* callbacks() const { return &callbacks_; }

 private:
  template <bool kZeroInit>
  VkAllocationCallbacks MakeCallbacks();
  template <bool kZeroInit>
  void* Alloc(size_t size,
              size_t alignment,
              VkSystemAllocationScope allocation_scope);
  template <bool kZeroInit>
  void* Realloc(void* original,
                size_t size,
                size_t alignment,
                VkSystemAllocationScope allocation_scope);
  void Free(void* memory);

  const bool crash_on_oom_;
  const VkAllocationCallbacks callbacks_;
};

// Lightweight one-shot startup observer used to verify that vkCreateDevice
// inherits the VkInstance's VkAllocationCallbacks. In steady state (when no
// observer is active), Alloc only performs a single relaxed atomic load.
class COMPONENT_EXPORT(VULKAN_ALLOCATOR) ScopedVulkanAllocationObserver {
 public:
  ScopedVulkanAllocationObserver();
  ScopedVulkanAllocationObserver(const ScopedVulkanAllocationObserver&) =
      delete;
  ScopedVulkanAllocationObserver& operator=(
      const ScopedVulkanAllocationObserver&) = delete;
  ~ScopedVulkanAllocationObserver();

  bool saw_allocation() const;
};

}  // namespace gpu

#endif  // GPU_VULKAN_VULKAN_ALLOCATION_CALLBACKS_H_
