// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/ipc/service/shared_image_stub_validation.h"

#include "base/logging.h"
#include "build/build_config.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "gpu/command_buffer/common/shared_image_info.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "ui/gfx/gpu_memory_buffer_handle.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/gfx/native_pixmap_handle.h"
#endif

#if BUILDFLAG(IS_APPLE)
#include <IOSurface/IOSurfaceRef.h>

#include "ui/gfx/mac/io_surface.h"
#endif

namespace gpu {
namespace {

bool IsSupportedFormat(viz::SharedImageFormat format) {
#if BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_WIN)
  if (format.PrefersExternalSampler()) {
    LOG(ERROR) << "SharedImageStub: Incompatible format: " << format.ToString();
    return false;
  }
#endif

  if (format == viz::SinglePlaneFormat::kRG_88 ||
      format == viz::SinglePlaneFormat::kR_16 ||
      format == viz::SinglePlaneFormat::kRG_1616) {
    LOG(ERROR) << "SharedImageStub: Incompatible format: " << format.ToString();
    return false;
  }

  // `k16F` channel format does not support UV planes which have 2 channels.
  if (format.is_multi_plane() &&
      format.channel_format() == viz::SharedImageFormat::ChannelFormat::k16F &&
      (format.plane_config() == viz::SharedImageFormat::PlaneConfig::kY_UV ||
       format.plane_config() == viz::SharedImageFormat::PlaneConfig::kY_UV_A)) {
    LOG(ERROR) << "SharedImageStub: Incompatible format: " << format.ToString();
    return false;
  }

  return true;
}

bool IsSupportedUsageForFormat(viz::SharedImageFormat format,
                               SharedImageUsageSet usage,
                               viz::mojom::GpuClientType client_type) {
  if (format != viz::SinglePlaneFormat::kR_8 &&
      format != viz::SinglePlaneFormat::kR_F16) {
    return true;
  }

  // MLContext (WebNN) can create kR_8 and kR_F16 shared images.
  if (usage.Has(SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR)) {
    constexpr SharedImageUsageSet kSupportedWebNNUsages =
        SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR |
        SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR_READ |
        SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR_WRITE |
        SHARED_IMAGE_USAGE_WEBGPU_READ | SHARED_IMAGE_USAGE_WEBGPU_WRITE |
        SHARED_IMAGE_USAGE_WEBGPU_SHARED_BUFFER;
    if (kSupportedWebNNUsages.HasAll(usage)) {
      return true;
    }
  }

#if BUILDFLAG(IS_CHROMEOS)
  // CameraBufferFactory on ChromeOS can create kR_8 shared images.
  if (format == viz::SinglePlaneFormat::kR_8 &&
      client_type == viz::mojom::GpuClientType::kVideoCapture &&
      usage.Has(SHARED_IMAGE_USAGE_CPU_ONLY_READ_WRITE)) {
    constexpr SharedImageUsageSet kSupportedCameraUsages =
        SHARED_IMAGE_USAGE_CPU_ONLY_READ_WRITE | SHARED_IMAGE_USAGE_CPU_READ |
        SHARED_IMAGE_USAGE_CPU_WRITE_ONLY;
    if (kSupportedCameraUsages.HasAll(usage)) {
      return true;
    }
  }
#endif

  LOG(ERROR) << "SharedImageStub: Incompatible usage: " << usage.ToString()
             << " for format: " << format.ToString();
  return false;
}

}  // namespace

bool ValidateClientInfo(viz::mojom::GpuClientType client_type,
                        const SharedImageMetadata& info) {
  if (!IsSupportedFormat(info.format)) {
    return false;
  }

  if (!IsValidClientUsage(info.usage)) {
    LOG(ERROR) << "SharedImageStub: Invalid client usage: "
               << info.usage.ToString();
    return false;
  }

  if (!IsSupportedUsageForFormat(info.format, info.usage, client_type)) {
    return false;
  }

  return true;
}

bool ValidateGpuMemoryBufferHandle(
    viz::mojom::GpuClientType client_type,
    const gfx::GpuMemoryBufferHandle& buffer_handle) {
  if (buffer_handle.is_null()) {
    LOG(ERROR) << "SharedImageStub: GpuMemoryBufferHandle is null.";
    return false;
  }

  // Shared memory always allowed.
  if (buffer_handle.type == gfx::GpuMemoryBufferType::SHARED_MEMORY_BUFFER) {
    return true;
  }

#if BUILDFLAG(IS_ANDROID)
  if (client_type == viz::mojom::GpuClientType::kRenderer) {
    LOG(ERROR) << "AHardwareBuffers are not allowed from renderer processes";
    return false;
  }
#endif

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  if (client_type == viz::mojom::GpuClientType::kRenderer) {
    if (buffer_handle.type == gfx::GpuMemoryBufferType::NATIVE_PIXMAP) {
      auto modifier = buffer_handle.native_pixmap_handle().modifier;
      if (modifier != gfx::NativePixmapHandle::kNoModifier &&
          modifier != gfx::NativePixmapHandle::kLinearModifier) {
        LOG(ERROR) << "Only linear buffers are allowed from renderer processes";
        return false;
      }
    }
  }
#elif BUILDFLAG(IS_APPLE)
  CHECK_EQ(buffer_handle.type, gfx::GpuMemoryBufferType::IO_SURFACE_BUFFER);

  if (!buffer_handle.io_surface()) {
    LOG(ERROR) << "IOSurfaceLookupFromMachPort() failed to find IOSurface";
    return false;
  }
  if (!gfx::IOSurfacePixelFormatSupportsCpuAccess(
          IOSurfaceGetPixelFormat(buffer_handle.io_surface().get()))) {
    LOG(ERROR)
        << "Only uncompressed IOSurfaces are allowed to be sent over IPC";
    return false;
  }
#endif

  // TODO(crbug.com/565252393): Add validation
  return true;
}

bool ValidateGpuMemoryBufferHandleWithMetadata(
    viz::mojom::GpuClientType client_type,
    const gfx::GpuMemoryBufferHandle& buffer_handle,
    const SharedImageMetadata& metadata) {
  if (!ValidateGpuMemoryBufferHandle(client_type, buffer_handle)) {
    return false;
  }

#if BUILDFLAG(IS_OZONE)
  if (client_type == viz::mojom::GpuClientType::kOOPVD &&
      buffer_handle.type == gfx::NATIVE_PIXMAP) {
    const auto& pixmap_handle = buffer_handle.native_pixmap_handle();
    auto format = metadata.format;
    // Video Buffer may be packed to have a tighter stride than shared memory
    // row, examples are NV15 or MT2T, where there's no padding bits within the
    // component.
    if (!gfx::CanFitImageForSizeAndFormat(pixmap_handle, metadata.size, format,
                                          /*assume_single_memory_object=*/false,
                                          /*maybe_packed=*/true)) {
      LOG(ERROR)
          << "SharedImageStub: Unable to import buffer, failed validation.";
      return false;
    }
    if (gfx::CloneHandleForIPC(pixmap_handle).planes.empty()) {
      LOG(ERROR) << "SharedImageStub: Unable to import buffer, failed to dup "
                    "buffer fds.";
      return false;
    }
  }

#endif  // BUILDFLAG(IS_OZONE)

  // TODO(crbug.com/565252393): Add validation
  return true;
}

}  // namespace gpu
