// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/shared_image/external_vk_image_backing_factory.h"

#include "base/check.h"
#include "base/debug/dump_without_crashing.h"
#include "base/feature_list.h"
#include "base/logging.h"
#include "base/notreached.h"
#include "build/build_config.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/shared_image/external_vk_image_backing.h"
#include "gpu/command_buffer/service/shared_image/shared_image_format_service_utils.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/command_buffer/service/vulkan_context_provider.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/vulkan/vulkan_command_buffer.h"
#include "gpu/vulkan/vulkan_command_pool.h"
#include "gpu/vulkan/vulkan_device_queue.h"
#include "gpu/vulkan/vulkan_fence_helper.h"
#include "gpu/vulkan/vulkan_function_pointers.h"
#include "gpu/vulkan/vulkan_implementation.h"
#include "ui/gfx/gpu_memory_buffer_handle.h"
#include "ui/gl/buildflags.h"

namespace gpu {

namespace {
#if BUILDFLAG(USE_WEBGPU_ON_VULKAN_VIA_GL_INTEROP)
constexpr SharedImageUsageSet kWebGPUUsages =
    SHARED_IMAGE_USAGE_WEBGPU_READ | SHARED_IMAGE_USAGE_WEBGPU_WRITE |
    SHARED_IMAGE_USAGE_WEBGPU_SWAP_CHAIN_TEXTURE |
    SHARED_IMAGE_USAGE_WEBGPU_STORAGE_TEXTURE;
#endif

VkImageUsageFlags GetMaximalImageUsageFlags(
    VkFormatFeatureFlags feature_flags) {
  VkImageUsageFlags usage_flags = 0;
  // The TRANSFER_SRC/DST format features were added in Vulkan 1.1 and their
  // support is required when SAMPLED_IMAGE is supported. In Vulkan 1.0 all
  // formats support these features implicitly. See discussion in
  // https://github.com/KhronosGroup/Vulkan-Docs/issues/1223
  // FILTER_LINEAR is additionally required to match ANGLE as the
  // image may be exported to it.
  if ((feature_flags & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) &&
      (feature_flags & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)) {
    usage_flags |= VK_IMAGE_USAGE_SAMPLED_BIT |
                   VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                   VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  }

  // VUID-VkImageViewCreateInfo-usage-02652: support for INPUT_ATTACHMENT is
  // implied by both of COLOR_ATTACHNENT and DEPTH_STENCIL_ATTACHMENT
  if (feature_flags & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)
    usage_flags |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                   VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
  if (feature_flags & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
    usage_flags |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                   VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;

  if (feature_flags & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)
    usage_flags |= VK_IMAGE_USAGE_STORAGE_BIT;
  if (feature_flags & VK_FORMAT_FEATURE_TRANSFER_SRC_BIT)
    usage_flags |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  if (feature_flags & VK_FORMAT_FEATURE_TRANSFER_DST_BIT)
    usage_flags |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;

  return usage_flags;
}

base::flat_map<VkFormat, VkImageUsageFlags> CreateImageUsageCache(
    VkPhysicalDevice vk_physical_device) {
  base::flat_map<VkFormat, VkImageUsageFlags> image_usage_cache;

  auto add_to_cache_if_supported = [&image_usage_cache, &vk_physical_device](
                                       viz::SharedImageFormat format) {
    if (!HasVkFormat(format)) {
      return;
    }
    // External sampler should only be used when creating shared image out of
    // GpuMemoryBuffer.
    CHECK(!format.PrefersExternalSampler());
    VkFormat vk_format = ToVkFormatSinglePlanar(format);
    DCHECK_NE(vk_format, VK_FORMAT_UNDEFINED);
    VkFormatProperties format_props = {};
    vkGetPhysicalDeviceFormatProperties(vk_physical_device, vk_format,
                                        &format_props);
    image_usage_cache[vk_format] =
        GetMaximalImageUsageFlags(format_props.optimalTilingFeatures);
  };

  for (auto format : viz::SinglePlaneFormat::kAll) {
    add_to_cache_if_supported(format);
  }

  return image_usage_cache;
}

bool IsFormatSupported(viz::SharedImageFormat format,
                       gfx::GpuMemoryBufferType gmb_type,
                       gpu::SharedImageUsageSet usage) {
  // Accessing via GL does not work with external sampling. Also, see
  // https://crbug.com/1394888.
  // NOTE: At the current time this check is elided on Fuchsia as there is no
  // alternative backing that can be used in this case on Fuchsia, which results
  // in test failures if this short-circuit is applied. Fuchsia does not
  // actually rely on GL interop via ExternalVkImageBacking - instead, it relies
  // on Skia to do YUV/RGB conversion using Vulkan before accessing textures via
  // GL (implemented by setting VideoFrame's ClientSharedImage::texture_target
  // to zero on Fuchsia and checking it everywhere necessary).
  // TODO(crbug.com/40219694): Enable ImageBackingOzone to be used for all
  // planes in Fuchsia and enable this check for Fuchsia.
#if !BUILDFLAG(IS_FUCHSIA)
  if (HasGLES2ReadOrWriteUsage(usage)) {
    if (format.PrefersExternalSampler()) {
      return false;
    }
  }

  // Don't allow creating for a client provided GMB outside of Fuchsia. That is
  // handled by OzoneImageBacking instead.
  if (gmb_type != gfx::GpuMemoryBufferType::EMPTY_BUFFER) {
    return false;
  }
#endif

  if (format.is_multi_plane()) {
    if (gmb_type != gfx::GpuMemoryBufferType::EMPTY_BUFFER) {
      // Must prefer external sampler for GpuMemoryBuffers.
      if (!format.PrefersExternalSampler()) {
        return false;
      }
      if (ToVkFormatExternalSampler(format) == VK_FORMAT_UNDEFINED) {
        return false;
      }
    } else {
      // Cannot prefer external sampler for non-GMB cases.
      if (format.PrefersExternalSampler()) {
        return false;
      }
      for (int plane = 0; plane < format.NumberOfPlanes(); plane++) {
        if (ToVkFormat(format, plane) == VK_FORMAT_UNDEFINED) {
          return false;
        }
      }
    }
  }

  return true;
}

SharedImageUsageSet SupportedUsage() {
  SharedImageUsageSet supported_usage =
#if BUILDFLAG(IS_LINUX) && BUILDFLAG(USE_DAWN)
      SHARED_IMAGE_USAGE_WEBGPU_READ | SHARED_IMAGE_USAGE_WEBGPU_WRITE |
      SHARED_IMAGE_USAGE_WEBGPU_SWAP_CHAIN_TEXTURE |
      SHARED_IMAGE_USAGE_WEBGPU_STORAGE_TEXTURE |
#endif
      SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_GLES2_WRITE |
      SHARED_IMAGE_USAGE_DISPLAY_WRITE | SHARED_IMAGE_USAGE_DISPLAY_READ |
      SHARED_IMAGE_USAGE_RASTER_READ | SHARED_IMAGE_USAGE_RASTER_WRITE |
      SHARED_IMAGE_USAGE_VIDEO_DECODE |
      SHARED_IMAGE_USAGE_HIGH_PERFORMANCE_GPU | SHARED_IMAGE_USAGE_CPU_UPLOAD |
      SHARED_IMAGE_USAGE_CPU_WRITE_ONLY |
      SHARED_IMAGE_USAGE_RASTER_COPY_SOURCE | SHARED_IMAGE_USAGE_CPU_READ;

#if BUILDFLAG(IS_FUCHSIA)
  supported_usage |= SHARED_IMAGE_USAGE_SCANOUT;
#endif

  return supported_usage;
}

}  // namespace

ExternalVkImageBackingFactory::ExternalVkImageBackingFactory(
    scoped_refptr<SharedContextState> context_state,
    bool enable_webgpu_on_vk_via_gl_interop)
    : SharedImageBackingFactory(SupportedUsage()),
      context_state_(std::move(context_state)),
      enable_webgpu_on_vk_via_gl_interop_(enable_webgpu_on_vk_via_gl_interop),
      command_pool_(context_state_->vk_context_provider()
                        ->GetDeviceQueue()
                        ->CreateCommandPool()),
      image_usage_cache_(
          CreateImageUsageCache(context_state_->vk_context_provider()
                                    ->GetDeviceQueue()
                                    ->GetVulkanPhysicalDevice())) {}

ExternalVkImageBackingFactory::~ExternalVkImageBackingFactory() {
  if (command_pool_) {
    context_state_->vk_context_provider()
        ->GetDeviceQueue()
        ->GetFenceHelper()
        ->EnqueueVulkanObjectCleanupForSubmittedWork(std::move(command_pool_));
  }
}

std::unique_ptr<SharedImageBacking>
ExternalVkImageBackingFactory::CreateSharedImage(const Mailbox& mailbox,
                                                 const SharedImageInfo& si_info,
                                                 SurfaceHandle surface_handle,
                                                 bool is_thread_safe) {
  if (si_info.array_layers > 1) {
    return nullptr;
  }
  CHECK(!is_thread_safe);
  return ExternalVkImageBacking::Create(
      context_state_, enable_webgpu_on_vk_via_gl_interop_, command_pool_.get(),
      mailbox, si_info, image_usage_cache_, base::span<const uint8_t>());
}

std::unique_ptr<SharedImageBacking>
ExternalVkImageBackingFactory::CreateSharedImage(
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    bool is_thread_safe,
    base::span<const uint8_t> pixel_data) {
  if (si_info.array_layers > 1) {
    return nullptr;
  }
  CHECK(!is_thread_safe);
  return ExternalVkImageBacking::Create(
      context_state_, enable_webgpu_on_vk_via_gl_interop_, command_pool_.get(),
      mailbox, si_info, image_usage_cache_, pixel_data);
}

std::unique_ptr<SharedImageBacking>
ExternalVkImageBackingFactory::CreateSharedImage(
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    bool is_thread_safe,
    gfx::GpuMemoryBufferHandle handle) {
  if (si_info.array_layers > 1) {
    return nullptr;
  }
  DCHECK(!is_thread_safe);
  CHECK(CanImportGpuMemoryBuffer(handle.type));
  return ExternalVkImageBacking::CreateFromGMB(
      context_state_, enable_webgpu_on_vk_via_gl_interop_, command_pool_.get(),
      mailbox, si_info, std::move(handle));
}

std::unique_ptr<SharedImageBacking>
ExternalVkImageBackingFactory::CreateSharedImage(
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    SurfaceHandle surface_handle,
    bool is_thread_safe,
    gfx::BufferUsage buffer_usage) {
  if (si_info.array_layers > 1) {
    return nullptr;
  }
  DCHECK(!is_thread_safe);
#if BUILDFLAG(IS_OZONE)
  // Creating the backing with a native pixmap so that it can be CPU mappable.
  return ExternalVkImageBacking::CreateWithPixmap(
      context_state_, enable_webgpu_on_vk_via_gl_interop_, command_pool_.get(),
      mailbox, si_info, surface_handle, buffer_usage);
#else
  // A CPU mappable backing of this type can only be requested for OZONE
  // platforms.
  NOTREACHED();
#endif  // BUILDFLAG(IS_OZONE)
}

bool ExternalVkImageBackingFactory::CanImportGpuMemoryBuffer(
    gfx::GpuMemoryBufferType memory_buffer_type) {
  auto* device_queue = context_state_->vk_context_provider()->GetDeviceQueue();
  return context_state_->vk_context_provider()
      ->GetVulkanImplementation()
      ->CanImportGpuMemoryBuffer(device_queue, memory_buffer_type);
}

bool ExternalVkImageBackingFactory::IsSupported(
    SharedImageUsageSet usage,
    viz::SharedImageFormat format,
    const gfx::Size& size,
    bool thread_safe,
    gfx::GpuMemoryBufferType gmb_type,
    GrContextType gr_context_type,
    base::span<const uint8_t> pixel_data) {
  if (!IsFormatSupported(format, gmb_type, usage)) {
    return false;
  }

  if (!format.PrefersExternalSampler()) {
    constexpr SharedImageUsageSet kUsagesNeedingColorAttachment =
        SHARED_IMAGE_USAGE_GLES2_WRITE | SHARED_IMAGE_USAGE_RASTER_WRITE |
        SHARED_IMAGE_USAGE_DISPLAY_WRITE | SHARED_IMAGE_USAGE_WEBGPU_WRITE;
    if (usage.HasAny(kUsagesNeedingColorAttachment)) {
      if (format.is_single_plane() && !HasVkFormat(format)) {
        // TODO(crbug.com/586662561): Use DwC to see if any real world usecases
        // trigger this violation before permanently restricting it.
        base::debug::DumpWithoutCrashing();
      } else {
        for (int plane = 0; plane < format.NumberOfPlanes(); ++plane) {
          VkFormat vk_format = ToVkFormat(format, plane);
          auto it = image_usage_cache_.find(vk_format);
          if (it == image_usage_cache_.end() ||
              !(it->second & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
            // TODO(crbug.com/586662561): Use DwC to see if any real world
            // usecases trigger this violation before permanently restricting
            // it.
            base::debug::DumpWithoutCrashing();
            break;
          }
        }
      }
    }
  }

  if (gmb_type == gfx::EMPTY_BUFFER &&
      usage.Has(SHARED_IMAGE_USAGE_CPU_WRITE_ONLY)) {
    // Only CPU writable when the client provides a NativePixmap.
    return false;
  }
  if (gmb_type != gfx::EMPTY_BUFFER && !CanImportGpuMemoryBuffer(gmb_type)) {
    return false;
  }

  if (thread_safe) {
    DVLOG(1) << "ExternalVkImageBackingFactory currently do not support "
                "cross-thread usage.";
    return false;
  }

#if BUILDFLAG(USE_WEBGPU_ON_VULKAN_VIA_GL_INTEROP)
  if (enable_webgpu_on_vk_via_gl_interop_) {
    if (!usage.HasAny(kWebGPUUsages)) {
      // Only support GL vulkan webgpu interop.
      return false;
    }

    // WebGPU-on-Vulkan-via-GL interop requires aliasing a single external
    // VkImage into both Vulkan and GL. ExternalVkImageBacking does not support
    // GL access when CanImportIntoGL() is false. The drivers interop is enabled
    // on all support external objects, and Blink always allocates the WebGPU
    // swap texture with the preferred canvas format (RGBA on Linux; see
    // GPU::GetPreferredCanvasFormat()), but the format is renderer-controlled,
    // so enforce the invariant here.
    if (!ExternalVkImageBacking::CanImportIntoGL(context_state_.get(),
                                                 format)) {
      return false;
    }
  }
#endif
  return true;
}

bool ExternalVkImageBackingFactory::IsSupportedForAccessStream(
    SharedImageAccessStream stream,
    viz::SharedImageFormat format,
    const AccessParams* params) const {
  // `ExternalVkImageBackingFactory` is strictly bound to the
  // `SharedContextState` it was created with. If a request is made from a
  // different thread/context, we must return false early to protect the
  // subsequent `IsSupported` call which accesses `context_state_`.
  // Note that this currently restricts this factory to only be selected and
  // used on the GPU main thread. If it's refactored in the future to remove its
  // dependency on `SharedContextState` in `IsSupported`, this restriction can
  // be relaxed.
  if (params && params->context_state &&
      params->context_state != context_state_) {
    return false;
  }

  AccessParams access_params = params ? *params : AccessParams();
  if (!access_params.context_state) {
    access_params.context_state = context_state_;
  }
  return ExternalVkImageBacking::CheckSupportForAccessStream(stream, format,
                                                             access_params);
}

SharedImageBackingType ExternalVkImageBackingFactory::GetBackingType() {
  return SharedImageBackingType::kExternalVkImage;
}

}  // namespace gpu
