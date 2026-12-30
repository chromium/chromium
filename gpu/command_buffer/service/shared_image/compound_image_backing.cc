// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/shared_image/compound_image_backing.h"

#include <optional>
#include <ostream>

#include "base/check_is_test.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/stack_allocated.h"
#include "base/metrics/histogram_macros.h"
#include "base/strings/stringprintf.h"
#include "base/trace_event/memory_allocator_dump_guid.h"
#include "base/trace_event/process_memory_dump.h"
#include "build/build_config.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "components/viz/common/resources/shared_image_format_utils.h"
#include "gpu/command_buffer/common/mailbox.h"
#include "gpu/command_buffer/common/shared_image_info.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/memory_tracking.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "gpu/command_buffer/service/shared_image/shared_image_backing_factory.h"
#include "gpu/command_buffer/service/shared_image/shared_image_copy_manager.h"
#include "gpu/command_buffer/service/shared_image/shared_image_factory.h"
#include "gpu/command_buffer/service/shared_image/shared_image_format_service_utils.h"
#include "gpu/command_buffer/service/shared_image/shared_image_manager.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/command_buffer/service/shared_image/shared_memory_image_backing_factory.h"
#include "third_party/skia/include/core/SkAlphaType.h"
#include "third_party/skia/include/core/SkSurface.h"
#include "third_party/skia/include/core/SkSurfaceProps.h"
#include "third_party/skia/include/gpu/ganesh/GrDirectContext.h"
#include "third_party/skia/include/gpu/ganesh/GrTypes.h"
#include "third_party/skia/include/gpu/graphite/BackendTexture.h"
#include "third_party/skia/include/private/chromium/GrPromiseImageTexture.h"
#include "ui/gfx/buffer_types.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/gpu_memory_buffer_handle.h"

#if BUILDFLAG(IS_ANDROID)
#include "gpu/command_buffer/service/shared_image/ahardwarebuffer_image_backing_factory.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "ui/gfx/win/d3d_shared_fence.h"
#endif

namespace gpu {
namespace {

constexpr AccessStreamSet kMemoryAndExternalStreamSet = {
    SharedImageAccessStream::kMemory, SharedImageAccessStream::kExternal};
constexpr AccessStreamSet kExternalStreamSet = {
    SharedImageAccessStream::kExternal};

gfx::GpuMemoryBufferType GetNativeBufferType() {
#if BUILDFLAG(IS_APPLE)
  return gfx::GpuMemoryBufferType::IO_SURFACE_BUFFER;
#elif BUILDFLAG(IS_ANDROID)
  return gfx::GpuMemoryBufferType::ANDROID_HARDWARE_BUFFER;
#elif BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_FUCHSIA)
  return gfx::GpuMemoryBufferType::NATIVE_PIXMAP;
#elif BUILDFLAG(IS_WIN)
  return gfx::GpuMemoryBufferType::DXGI_SHARED_HANDLE;
#else
  return gfx::GpuMemoryBufferType::EMPTY_BUFFER;
#endif
}

// Unique GUIDs for child backings.
base::trace_event::MemoryAllocatorDumpGuid GetSubBackingGUIDForTracing(
    const Mailbox& mailbox,
    int backing_index) {
  return base::trace_event::MemoryAllocatorDumpGuid(
      base::StringPrintf("gpu-shared-image/%s/sub-backing/%d",
                         mailbox.ToDebugString().c_str(), backing_index));
}

// LINT.IfChange(ContentSyncReason)
enum class ContentSyncReason { kRead = 0, kWrite = 1, kMaxValue = kWrite };
// LINT.ThenChange(//tools/metrics/histograms/metadata/gpu/enums.xml:ContentSyncReason)

#if BUILDFLAG(IS_WIN)
// Only allow shmem overlays for NV12 on Windows.
// This moves the SCANOUT flag from the GPU backing to the shmem backing in the
// CompoundImageBacking.
constexpr bool kAllowShmOverlays = true;
#else
constexpr bool kAllowShmOverlays = false;
#endif

gpu::SharedImageUsageSet GetShmSharedImageUsage(SharedImageUsageSet usage) {
  gpu::SharedImageUsageSet new_usage = SHARED_IMAGE_USAGE_CPU_WRITE_ONLY;
  if (usage.Has(SHARED_IMAGE_USAGE_CPU_READ)) {
    new_usage |= SHARED_IMAGE_USAGE_CPU_READ;
  }
  if (usage.Has(SHARED_IMAGE_USAGE_RASTER_COPY_SOURCE)) {
    new_usage |= SHARED_IMAGE_USAGE_RASTER_COPY_SOURCE;
  }
  if (kAllowShmOverlays && usage.Has(gpu::SHARED_IMAGE_USAGE_SCANOUT)) {
    new_usage |= SHARED_IMAGE_USAGE_SCANOUT;
  }
  return new_usage;
}

// Returns true if `usage` contains any GPU usage beyond what a standalone
// SharedMemoryImageBackingFactory previously supported directly (CPU read/write
// and raster copy source).
bool HasGpuSharedImageUsage(SharedImageUsageSet usage) {
  constexpr SharedImageUsageSet kShmOnlyUsage =
      SHARED_IMAGE_USAGE_CPU_WRITE_ONLY | SHARED_IMAGE_USAGE_CPU_READ |
      SHARED_IMAGE_USAGE_RASTER_COPY_SOURCE;
  return !kShmOnlyUsage.HasAll(usage);
}

bool IsValidSharedMemoryFormat(const gfx::Size& size,
                               viz::SharedImageFormat format) {
  if (format.PrefersExternalSampler()) {
    DVLOG(1) << "Unsupported external sampler for format: "
             << format.ToString();
    return false;
  }

  if (!IsSizeForBufferHandleValid(size, format)) {
    DVLOG(1) << "Invalid image size: " << size.ToString()
             << " for format: " << format.ToString();
    return false;
  }

  return true;
}

// Remove the SCANOUT flag if |kAllowShmOverlays| and strip CPU-only shared
// memory flags handled by SharedMemoryImageBacking.
SharedImageUsageSet GetGpuSharedImageUsage(SharedImageUsageSet usage) {
  // Allow copying from the shmem backing to the gpu backing.
  usage |= SHARED_IMAGE_USAGE_CPU_UPLOAD;

  if (kAllowShmOverlays) {
    usage.RemoveAll(SharedImageUsageSet(gpu::SHARED_IMAGE_USAGE_SCANOUT));
  }
  usage.RemoveAll(SharedImageUsageSet(gpu::SHARED_IMAGE_USAGE_CPU_READ));
  usage.RemoveAll(SharedImageUsageSet(gpu::SHARED_IMAGE_USAGE_CPU_WRITE_ONLY));
  return usage;
}

void RecordBackingTypeUMA(SharedImageBackingType backing_type) {
  UMA_HISTOGRAM_ENUMERATION("GPU.SharedImage.BackingType", backing_type);
}

// Returns the SharedImageUsageSet used to query SharedImageFactory when
// dynamically allocating a backing for `stream` and `params`. Note that the
// backing usually doesn't know at this point whether the access stream will be
// used for read or write, so both read and write usages are included.
SharedImageUsageSet GetUsageFromAccessStream(SharedImageAccessStream stream,
                                             const AccessParams& params) {
  switch (stream) {
    case SharedImageAccessStream::kGL:
      return SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_GLES2_WRITE;
    case SharedImageAccessStream::kSkia:
      // When the accessing context uses GL (e.g., Ganesh over GL), request
      // GLES2 usages so SharedImageFactory selects a GL-compatible backing
      // (such as GLTextureImageBacking or EGLImageBacking) rather than
      // WrappedSkImageBacking, and so GL factories do not reject the request
      // on RASTER/DISPLAY usage checks when the factory's main GrContextType is
      // non-GL.
      if (params.context_state && params.context_state->IsUsingGL()) {
        return SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_GLES2_WRITE;
      }
      return SHARED_IMAGE_USAGE_RASTER_READ | SHARED_IMAGE_USAGE_RASTER_WRITE |
             SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_DISPLAY_WRITE;
    case SharedImageAccessStream::kDawn:
      return SHARED_IMAGE_USAGE_WEBGPU_READ | SHARED_IMAGE_USAGE_WEBGPU_WRITE;
    case SharedImageAccessStream::kDawnBuffer:
      return SHARED_IMAGE_USAGE_WEBGPU_READ | SHARED_IMAGE_USAGE_WEBGPU_WRITE;
    case SharedImageAccessStream::kOverlay:
      return SHARED_IMAGE_USAGE_SCANOUT;
    case SharedImageAccessStream::kVaapi:
      return SHARED_IMAGE_USAGE_VIDEO_DECODE |
             SHARED_IMAGE_USAGE_VIDEO_ENCODE_ACCELERATOR;
    case SharedImageAccessStream::kWebNNTensor:
      // Note that SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR is the main usage, we
      // always need it for WebNN, the two other(*_TENSOR_READ/WRITE) are for
      // additional functionality in webnn (upload/readback of the tensor).
      return SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR;
    case SharedImageAccessStream::kVulkan:
      return SHARED_IMAGE_USAGE_RASTER_READ | SHARED_IMAGE_USAGE_RASTER_WRITE |
             SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_DISPLAY_WRITE;
    case SharedImageAccessStream::kMemory:
      // Below usage set ensures that only SharedMemoryImageBacking will be able
      // to support this stream.
      return SHARED_IMAGE_USAGE_CPU_WRITE_ONLY | SHARED_IMAGE_USAGE_CPU_READ |
             SHARED_IMAGE_USAGE_RASTER_COPY_SOURCE;
    case SharedImageAccessStream::kExternal:
      // External/GMB backings are only created at initialization time and
      // cannot be dynamically allocated.
      NOTREACHED();
    default:
      NOTREACHED();
  }
}

}  // namespace

// Wrapped representation types are not in the anonymous namespace because they
// need to be friend classes to real representations to access protected
// virtual functions.
template <typename BaseRep>
class WrappedCompoundImageRepresentation : public BaseRep {
 public:
  using BaseRepresentation = BaseRep;

  template <typename... BaseArgs>
  WrappedCompoundImageRepresentation(
      std::unique_ptr<BaseRep> wrapped,
      std::unique_ptr<SharedImageBacking> owned_backing,
      BaseArgs&&... base_args)
      : BaseRep(std::forward<BaseArgs>(base_args)...),
        owned_backing_(std::move(owned_backing)),
        wrapped_(std::move(wrapped)) {
    CHECK(wrapped_);
  }

  WrappedCompoundImageRepresentation(
      SharedImageManager* manager,
      SharedImageBacking* backing,
      MemoryTypeTracker* tracker,
      std::unique_ptr<BaseRep> wrapped,
      std::unique_ptr<SharedImageBacking> owned_backing)
      : WrappedCompoundImageRepresentation(std::move(wrapped),
                                           std::move(owned_backing),
                                           manager,
                                           backing,
                                           tracker) {}

  void SetClearedRect(const gfx::Rect& cleared_rect) override {
    SharedImageRepresentation::SetClearedRect(cleared_rect);
    if (owned_backing_) {
      wrapped_->SetClearedRect(cleared_rect);
    }
  }

  void OnContextLost() override {
    BaseRep::OnContextLost();
    wrapped_->OnContextLost();
  }

 protected:
  using AccessMode = SharedImageRepresentation::AccessMode;

  CompoundImageBacking* compound_backing() const {
    return static_cast<CompoundImageBacking*>(this->backing());
  }

  [[nodiscard]] bool NotifyBeginAccess(AccessMode mode,
                                       SharedImageAccessStream stream) {
    return compound_backing()->NotifyBeginAccess(wrapped_->backing(), mode,
                                                 stream);
  }

  void NotifyEndAccess(AccessMode mode) {
    compound_backing()->NotifyEndAccess(wrapped_->backing(), mode);
  }

  BaseRep* wrapped() const { return wrapped_.get(); }

 private:
  // Declared before `wrapped_` so `wrapped_` is destroyed before the transient
  // `owned_backing_` it references.
  std::unique_ptr<SharedImageBacking> owned_backing_;
  std::unique_ptr<BaseRep> wrapped_;
};

class WrappedGLTextureCompoundImageRepresentation
    : public WrappedCompoundImageRepresentation<GLTextureImageRepresentation> {
 public:
  using WrappedCompoundImageRepresentation::WrappedCompoundImageRepresentation;

  // GLTextureImageRepresentation implementation.
  bool BeginAccess(GLenum mode) final {
    AccessMode access_mode =
        mode == kReadAccessMode ? AccessMode::kRead : AccessMode::kWrite;
    if (!NotifyBeginAccess(access_mode, SharedImageAccessStream::kGL)) {
      return false;
    }
    access_mode_ = access_mode;
    return wrapped()->BeginAccess(mode);
  }

  void EndAccess() override {
    wrapped()->EndAccess();
    NotifyEndAccess(access_mode_);
  }

  gpu::TextureBase* GetTextureBase(size_t plane_index) final {
    return wrapped()->GetTextureBase(plane_index);
  }

  bool SupportsMultipleConcurrentReadAccess() final {
    return wrapped()->SupportsMultipleConcurrentReadAccess();
  }

  gles2::Texture* GetTexture(size_t plane_index) final {
    return wrapped()->GetTexture(plane_index);
  }

  bool IsBackingCleared() const override {
    return wrapped()->IsBackingCleared();
  }

 private:
  AccessMode access_mode_ = AccessMode::kNone;
};

class WrappedGLTexturePassthroughCompoundImageRepresentation
    : public WrappedCompoundImageRepresentation<
          GLTexturePassthroughImageRepresentation> {
 public:
  using WrappedCompoundImageRepresentation::WrappedCompoundImageRepresentation;

  // GLTexturePassthroughImageRepresentation implementation.
  bool BeginAccess(GLenum mode) override {
    AccessMode access_mode =
        mode == kReadAccessMode ? AccessMode::kRead : AccessMode::kWrite;
    if (!NotifyBeginAccess(access_mode, SharedImageAccessStream::kGL)) {
      return false;
    }
    access_mode_ = access_mode;
    return wrapped()->BeginAccess(mode);
  }

  void EndAccess() override {
    wrapped()->EndAccess();
    NotifyEndAccess(access_mode_);
  }

  gpu::TextureBase* GetTextureBase(size_t plane_index) final {
    return wrapped()->GetTextureBase(plane_index);
  }

  bool SupportsMultipleConcurrentReadAccess() final {
    return wrapped()->SupportsMultipleConcurrentReadAccess();
  }

  const scoped_refptr<gles2::TexturePassthrough>& GetTexturePassthrough(
      size_t plane_index) final {
    return wrapped()->GetTexturePassthrough(plane_index);
  }

  bool IsBackingCleared() const override {
    return wrapped()->IsBackingCleared();
  }

 private:
  AccessMode access_mode_ = AccessMode::kNone;
};

class WrappedSkiaGaneshCompoundImageRepresentation
    : public WrappedCompoundImageRepresentation<SkiaGaneshImageRepresentation> {
 public:
  WrappedSkiaGaneshCompoundImageRepresentation(
      SharedImageManager* manager,
      SharedImageBacking* backing,
      MemoryTypeTracker* tracker,
      GrDirectContext* gr_context,
      std::unique_ptr<SkiaGaneshImageRepresentation> wrapped,
      std::unique_ptr<SharedImageBacking> owned_backing)
      : WrappedCompoundImageRepresentation(std::move(wrapped),
                                           std::move(owned_backing),
                                           gr_context,
                                           manager,
                                           backing,
                                           tracker) {}

  // SkiaImageRepresentation implementation.
  bool SupportsMultipleConcurrentReadAccess() final {
    return wrapped()->SupportsMultipleConcurrentReadAccess();
  }

  std::vector<sk_sp<SkSurface>> BeginWriteAccess(
      int final_msaa_count,
      const SkSurfaceProps& surface_props,
      const gfx::Rect& update_rect,
      std::vector<GrBackendSemaphore>* begin_semaphores,
      std::vector<GrBackendSemaphore>* end_semaphores,
      std::unique_ptr<skgpu::MutableTextureState>* end_state) final {
    if (!NotifyBeginAccess(AccessMode::kWrite,
                           SharedImageAccessStream::kSkia)) {
      return {};
    }
    return wrapped()->BeginWriteAccess(final_msaa_count, surface_props,
                                       update_rect, begin_semaphores,
                                       end_semaphores, end_state);
  }

  std::vector<sk_sp<GrPromiseImageTexture>> BeginWriteAccess(
      std::vector<GrBackendSemaphore>* begin_semaphores,
      std::vector<GrBackendSemaphore>* end_semaphores,
      std::unique_ptr<skgpu::MutableTextureState>* end_state) final {
    if (!NotifyBeginAccess(AccessMode::kWrite,
                           SharedImageAccessStream::kSkia)) {
      return {};
    }
    return wrapped()->BeginWriteAccess(begin_semaphores, end_semaphores,
                                       end_state);
  }

  void EndWriteAccess() final {
    wrapped()->EndWriteAccess();
    NotifyEndAccess(AccessMode::kWrite);
  }

  std::vector<sk_sp<GrPromiseImageTexture>> BeginReadAccess(
      std::vector<GrBackendSemaphore>* begin_semaphores,
      std::vector<GrBackendSemaphore>* end_semaphores,
      std::unique_ptr<skgpu::MutableTextureState>* end_state) final {
    if (!NotifyBeginAccess(AccessMode::kRead, SharedImageAccessStream::kSkia)) {
      return {};
    }
    return wrapped()->BeginReadAccess(begin_semaphores, end_semaphores,
                                      end_state);
  }

  void EndReadAccess() final {
    wrapped()->EndReadAccess();
    NotifyEndAccess(AccessMode::kRead);
  }

  std::vector<scoped_refptr<GaneshTextureHolder>> GetGaneshTextureHolders()
      final {
    return wrapped()->GetGaneshTextureHolders();
  }
};

class WrappedSkiaGraphiteCompoundImageRepresentation
    : public WrappedCompoundImageRepresentation<
          SkiaGraphiteImageRepresentation> {
 public:
  using WrappedCompoundImageRepresentation::WrappedCompoundImageRepresentation;

  // SkiaGraphiteImageRepresentation implementation.
  bool SupportsMultipleConcurrentReadAccess() final {
    return wrapped()->SupportsMultipleConcurrentReadAccess();
  }

  bool SupportsDeferredGraphiteSubmit() final {
    return wrapped()->SupportsDeferredGraphiteSubmit();
  }

  std::vector<sk_sp<SkSurface>> BeginWriteAccess(
      const SkSurfaceProps& surface_props,
      const gfx::Rect& update_rect,
      EndAccessState& end_access_state) final {
    if (!NotifyBeginAccess(AccessMode::kWrite,
                           SharedImageAccessStream::kSkia)) {
      return {};
    }
    return wrapped()->BeginWriteAccess(surface_props, update_rect,
                                       end_access_state);
  }

  std::vector<scoped_refptr<GraphiteTextureHolder>> BeginWriteAccess(
      EndAccessState& end_access_state) final {
    if (!NotifyBeginAccess(AccessMode::kWrite,
                           SharedImageAccessStream::kSkia)) {
      return {};
    }
    return wrapped()->BeginWriteAccess(end_access_state);
  }

  void EndWriteAccess() final {
    wrapped()->EndWriteAccess();
    NotifyEndAccess(AccessMode::kWrite);
  }

  std::vector<scoped_refptr<GraphiteTextureHolder>> BeginReadAccess(
      EndAccessState& end_access_state) final {
    if (!NotifyBeginAccess(AccessMode::kRead, SharedImageAccessStream::kSkia)) {
      return {};
    }
    return wrapped()->BeginReadAccess(end_access_state);
  }

  void EndReadAccess() final {
    wrapped()->EndReadAccess();
    NotifyEndAccess(AccessMode::kRead);
  }
};

class WrappedDawnCompoundImageRepresentation
    : public WrappedCompoundImageRepresentation<DawnImageRepresentation> {
 public:
  using WrappedCompoundImageRepresentation::WrappedCompoundImageRepresentation;

  // DawnImageRepresentation implementation.
  wgpu::Texture BeginAccess(wgpu::TextureUsage webgpu_usage,
                            wgpu::TextureUsage internal_usage) override {
    AccessMode access_mode = (webgpu_usage | internal_usage) & kWriteUsage
                                 ? AccessMode::kWrite
                                 : AccessMode::kRead;
    if (!NotifyBeginAccess(access_mode, SharedImageAccessStream::kDawn)) {
      return nullptr;
    }
    access_mode_ = access_mode;
    return wrapped()->BeginAccess(webgpu_usage, internal_usage);
  }

  void EndAccess() override {
    wrapped()->EndAccess();
    NotifyEndAccess(access_mode_);
  }

 private:
  AccessMode access_mode_ = AccessMode::kNone;
};

class WrappedDawnBufferCompoundImageRepresentation
    : public WrappedCompoundImageRepresentation<DawnBufferRepresentation> {
 public:
  using WrappedCompoundImageRepresentation::WrappedCompoundImageRepresentation;

 private:
  wgpu::Buffer BeginAccess(wgpu::BufferUsage usage) override {
    AccessMode access_mode = usage & wgpu::BufferUsage::MapWrite
                                 ? AccessMode::kWrite
                                 : AccessMode::kRead;
    if (!NotifyBeginAccess(access_mode, SharedImageAccessStream::kDawnBuffer)) {
      return nullptr;
    }
    access_mode_ = access_mode;
    return wrapped()->BeginAccess(usage);
  }

  void EndAccess() override {
    wrapped()->EndAccess();
    NotifyEndAccess(access_mode_);
  }

  AccessMode access_mode_ = AccessMode::kNone;
};

class WrappedOverlayCompoundImageRepresentation
    : public WrappedCompoundImageRepresentation<OverlayImageRepresentation> {
 public:
  using WrappedCompoundImageRepresentation::WrappedCompoundImageRepresentation;

  // OverlayImageRepresentation implementation.
  bool BeginReadAccess(gfx::GpuFenceHandle& acquire_fence) final {
    if (!NotifyBeginAccess(AccessMode::kRead,
                           SharedImageAccessStream::kOverlay)) {
      return false;
    }
    return wrapped()->BeginReadAccess(acquire_fence);
  }

  void EndReadAccess(gfx::GpuFenceHandle release_fence) final {
    wrapped()->EndReadAccess(std::move(release_fence));
    NotifyEndAccess(AccessMode::kRead);
  }

#if BUILDFLAG(IS_ANDROID)
  AHardwareBuffer* GetAHardwareBuffer() final {
    return wrapped()->GetAHardwareBuffer();
  }
  std::unique_ptr<base::android::ScopedHardwareBufferFenceSync>
  GetAHardwareBufferFenceSync() final {
    return wrapped()->GetAHardwareBufferFenceSync();
  }
#elif BUILDFLAG(IS_WIN)
  std::optional<gl::DCLayerOverlayImage> GetDCLayerOverlayImage() final {
    return wrapped()->GetDCLayerOverlayImage();
  }
#elif BUILDFLAG(IS_APPLE)
  gfx::ScopedIOSurface GetIOSurface() const final {
    return wrapped()->GetIOSurface();
  }
  std::vector<gfx::MTLSharedEventFence> GetBackpressureFences() const final {
    return wrapped()->GetBackpressureFences();
  }
  bool IsInUseByWindowServer() const final {
    return wrapped()->IsInUseByWindowServer();
  }
#endif
};

class WrappedWebNNTensorCompoundImageRepresentation
    : public WrappedCompoundImageRepresentation<WebNNTensorRepresentation> {
 public:
  using WrappedCompoundImageRepresentation::WrappedCompoundImageRepresentation;

#if BUILDFLAG(IS_WIN)
  scoped_refptr<gfx::D3DSharedFence> GetAcquireFence() const final {
    return wrapped()->GetAcquireFence();
  }

  void SetReleaseFence(scoped_refptr<gfx::D3DSharedFence> release_fence) final {
    wrapped()->SetReleaseFence(std::move(release_fence));
  }

  Microsoft::WRL::ComPtr<ID3D12Resource> GetD3D12Buffer() const final {
    return wrapped()->GetD3D12Buffer();
  }

  base::win::ScopedHandle GetD3D12HeapHandle() const final {
    return wrapped()->GetD3D12HeapHandle();
  }
#endif

#if BUILDFLAG(IS_APPLE)
  IOSurfaceRef GetIOSurface() const final { return wrapped()->GetIOSurface(); }
#endif

 private:
  bool BeginAccess() override {
    if (!NotifyBeginAccess(AccessMode::kWrite,
                           SharedImageAccessStream::kWebNNTensor)) {
      return false;
    }
    return wrapped()->BeginAccess();
  }

  void EndAccess() final {
    wrapped()->EndAccess();
    NotifyEndAccess(AccessMode::kWrite);
  }
};

class WrappedMemoryCompoundImageRepresentation
    : public WrappedCompoundImageRepresentation<MemoryImageRepresentation> {
 public:
  using WrappedCompoundImageRepresentation::WrappedCompoundImageRepresentation;

  SkPixmap BeginReadAccess() override {
    if (!NotifyBeginAccess(AccessMode::kRead,
                           SharedImageAccessStream::kMemory)) {
      return SkPixmap();
    }
    return wrapped()->BeginReadAccess();
  }
};

class WrappedVideoCompoundImageRepresentation
    : public WrappedCompoundImageRepresentation<VideoImageRepresentation> {
 public:
  using WrappedCompoundImageRepresentation::WrappedCompoundImageRepresentation;

  bool BeginWriteAccess() override {
    if (!NotifyBeginAccess(AccessMode::kWrite,
                           SharedImageAccessStream::kVaapi)) {
      return false;
    }
    return wrapped()->BeginWriteAccess();
  }

  void EndWriteAccess() override {
    wrapped()->EndWriteAccess();
    NotifyEndAccess(AccessMode::kWrite);
  }

  bool BeginReadAccess() override {
    if (!NotifyBeginAccess(AccessMode::kRead,
                           SharedImageAccessStream::kVaapi)) {
      return false;
    }
    return wrapped()->BeginReadAccess();
  }

  void EndReadAccess() override {
    wrapped()->EndReadAccess();
    NotifyEndAccess(AccessMode::kRead);
  }

#if BUILDFLAG(IS_WIN)
  D3D11TextureAndArrayIndex GetD3D11Texture() const override {
    return wrapped()->GetD3D11Texture();
  }
  void EndWriteAccessVideo(scoped_refptr<gfx::D3DSharedFence> fence) override {
    wrapped()->EndWriteAccessVideo(std::move(fence));
    NotifyEndAccess(AccessMode::kWrite);
  }
#endif
#if BUILDFLAG(IS_ANDROID)
  AHardwareBuffer* GetAHardwareBuffer() const override {
    return wrapped()->GetAHardwareBuffer();
  }
#endif
#if BUILDFLAG(IS_APPLE)
  gfx::ScopedIOSurface GetIOSurface() const override {
    return wrapped()->GetIOSurface();
  }
#endif
};

#if BUILDFLAG(ENABLE_VULKAN)
class WrappedVulkanCompoundImageRepresentation
    : public WrappedCompoundImageRepresentation<VulkanImageRepresentation> {
 public:
  WrappedVulkanCompoundImageRepresentation(
      SharedImageManager* manager,
      SharedImageBacking* backing,
      MemoryTypeTracker* tracker,
      gpu::VulkanDeviceQueue* vulkan_device_queue,
      gpu::VulkanImplementation& vulkan_impl,
      std::unique_ptr<VulkanImageRepresentation> wrapped,
      std::unique_ptr<SharedImageBacking> owned_backing)
      : WrappedCompoundImageRepresentation(std::move(wrapped),
                                           std::move(owned_backing),
                                           manager,
                                           backing,
                                           tracker,
                                           nullptr,
                                           vulkan_device_queue,
                                           vulkan_impl) {}

  bool BeginAccess(
      AccessMode access_mode,
      std::vector<base::RawPtrIfPtrT<VkSemaphore, DanglingUntriaged>>&
          begin_semaphores,
      std::vector<base::RawPtrIfPtrT<VkSemaphore, DanglingUntriaged>>&
          end_semaphores) override {
    if (!NotifyBeginAccess(access_mode, SharedImageAccessStream::kVulkan)) {
      return false;
    }
    return wrapped()->BeginAccess(access_mode, begin_semaphores,
                                  end_semaphores);
  }

  void EndAccess(bool is_read_only, VkSemaphore end_semaphore) override {
    wrapped()->EndAccess(is_read_only, end_semaphore);
    NotifyEndAccess(is_read_only ? AccessMode::kRead : AccessMode::kWrite);
  }

  gpu::VulkanImage& GetVulkanImage() override {
    return wrapped()->GetVulkanImage();
  }
};
#endif

// static
bool CompoundImageBacking::ComputeIsThreadSafe(
    SharedImageFactoryRef* factory_ref,
    SharedImageUsageSet usage) {
  bool is_thread_safe = false;
  if (factory_ref) {
    factory_ref->Execute([&](SharedImageFactory* factory) {
      is_thread_safe = factory->IsSharedBetweenThreads(usage);

      // Because dynamic backing allocation can allocate additional backings on
      // demand, the container must also be thread-safe if the environment is
      // multi-threaded (e.g., DrDC or WebView), as we can't predict all future
      // sharing needs from the initial usage.
      if (!is_thread_safe) {
        is_thread_safe =
            factory->shared_image_manager_->display_context_on_another_thread();
      }
    });
  }
  return is_thread_safe;
}

// static
std::unique_ptr<SharedImageBacking> CompoundImageBacking::Create(
    SharedImageFactory* shared_image_factory,
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    SurfaceHandle surface_handle) {
  auto& format = si_info.format;
  auto& size = si_info.size;
  auto& usage = si_info.usage;
  auto* factory = shared_image_factory->GetFactoryByUsage(
      usage, format, size,
      /*pixel_data=*/{}, gfx::EMPTY_BUFFER,
      /*stream=*/std::nullopt, /*params=*/nullptr);
  if (!factory) {
    shared_image_factory->LogGetFactoryFailed(usage, format, gfx::EMPTY_BUFFER,
                                              size, si_info.debug_label);
    return nullptr;
  }

  auto temp_backing = factory->CreateSharedImage(
      mailbox, si_info, surface_handle,
      shared_image_factory->IsSharedBetweenThreads(usage));

  std::unique_ptr<SharedImageBacking> backing = CreateSingleElement(
      std::move(temp_backing), shared_image_factory->copy_manager(),
      shared_image_factory->GetFactoryRef(), /*has_external_access=*/false);

  DVLOG_IF(1, !!backing) << "CreateSharedImage[" << backing->GetName()
                         << "] size=" << size.ToString()
                         << " usage=" << CreateLabelForSharedImageUsage(usage)
                         << " format=" << format.ToString();
  return backing;
}

// static
std::unique_ptr<SharedImageBacking> CompoundImageBacking::Create(
    SharedImageFactory* shared_image_factory,
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    SurfaceHandle surface_handle,
    gfx::BufferUsage buffer_usage) {
  auto& format = si_info.format;
  auto& size = si_info.size;
  auto& usage = si_info.usage;
  auto& debug_label = si_info.debug_label;
  auto native_buffer_supported =
      SharedImageFactory::IsNativeBufferSupported(format, buffer_usage);
  std::unique_ptr<SharedImageBacking> backing;

  if (native_buffer_supported) {
    auto* factory = shared_image_factory->GetFactoryByUsage(
        usage, format, size,
        /*pixel_data=*/{}, GetNativeBufferType(),
        /*stream=*/std::nullopt,
        /*params=*/nullptr);
    if (!factory) {
      shared_image_factory->LogGetFactoryFailed(
          usage, format, GetNativeBufferType(), size, debug_label);
      return nullptr;
    }

    auto temp_backing = factory->CreateSharedImage(
        mailbox, si_info, surface_handle,
        shared_image_factory->IsSharedBetweenThreads(usage), buffer_usage);

    backing = CreateSingleElement(std::move(temp_backing),
                                  shared_image_factory->copy_manager(),
                                  shared_image_factory->GetFactoryRef(),
                                  /*has_external_access=*/true);

    DVLOG_IF(1, !!backing) << "CreateSharedImageBackedByBuffer["
                           << backing->GetName() << "] size=" << size.ToString()
                           << " usage=" << CreateLabelForSharedImageUsage(usage)
                           << " format=" << format.ToString();
  } else {
    // If native buffers are not supported, try to create shared memory based
    // backings.
    if (SharedMemoryImageBackingFactory::IsBufferUsageSupported(buffer_usage) &&
        SharedMemoryImageBackingFactory::IsSizeValidForFormat(size, format)) {
      // Clear the external sampler prefs for shared memory case if it is set.
      // https://issues.chromium.org/339546249.
      SharedImageInfo si_info_copy = si_info;
      if (si_info_copy.format.PrefersExternalSampler()) {
        si_info_copy.format.ClearPrefersExternalSampler();
        if (si_info_copy.alpha_type == kPremul_SkAlphaType) {
          si_info_copy.alpha_type = kUnpremul_SkAlphaType;
        }
      }
      backing = CreateSharedMemory(shared_image_factory, mailbox, si_info_copy,
                                   gfx::GpuMemoryBufferHandle(), buffer_usage);
      if (!backing) {
        shared_image_factory->LogGetFactoryFailed(usage, si_info_copy.format,
                                                  gfx::SHARED_MEMORY_BUFFER,
                                                  size, debug_label);
        return nullptr;
      }
      DVLOG_IF(1, !!backing)
          << "CreateSharedImageBackedByBuffer[" << backing->GetName()
          << "] size=" << size.ToString()
          << " usage=" << CreateLabelForSharedImageUsage(usage)
          << " format=" << si_info_copy.format.ToString();
    }
  }
  return backing;
}

// static
std::unique_ptr<SharedImageBacking> CompoundImageBacking::Create(
    SharedImageFactory* shared_image_factory,
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    base::span<const uint8_t> pixel_data) {
  auto& format = si_info.format;
  auto& size = si_info.size;
  auto& usage = si_info.usage;
  if (!format.is_single_plane()) {
    // Pixel upload path only supports single-planar formats.
    LOG(ERROR) << "Invalid format " << format.ToString();
    return nullptr;
  }

  SharedImageBackingFactory* const factory =
      shared_image_factory->GetFactoryByUsage(
          usage, format, size, pixel_data, gfx::EMPTY_BUFFER,
          /*stream=*/std::nullopt, /*params=*/nullptr);
  if (!factory) {
    shared_image_factory->LogGetFactoryFailed(usage, format, gfx::EMPTY_BUFFER,
                                              size, si_info.debug_label);
    return nullptr;
  }

  auto temp_backing = factory->CreateSharedImage(
      mailbox, si_info, shared_image_factory->IsSharedBetweenThreads(usage),
      pixel_data);

  std::unique_ptr<SharedImageBacking> backing = CreateSingleElement(
      std::move(temp_backing), shared_image_factory->copy_manager(),
      shared_image_factory->GetFactoryRef(), /*has_external_access=*/false);

  DVLOG_IF(1, !!backing) << "CreateSharedImagePixels[" << backing->GetName()
                         << "] with pixels size=" << size.ToString()
                         << " usage=" << CreateLabelForSharedImageUsage(usage)
                         << " format=" << format.ToString();

  return backing;
}

// static
std::unique_ptr<SharedImageBacking> CompoundImageBacking::Create(
    SharedImageFactory* shared_image_factory,
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    gfx::GpuMemoryBufferHandle buffer_handle) {
  CHECK(!buffer_handle.is_null());

  auto& format = si_info.format;
  auto& size = si_info.size;
  auto& usage = si_info.usage;
  auto& debug_label = si_info.debug_label;
  gfx::GpuMemoryBufferType gmb_type = buffer_handle.type;

  std::unique_ptr<SharedImageBacking> backing;
  if (gmb_type == gfx::SHARED_MEMORY_BUFFER) {
    backing = CreateSharedMemory(shared_image_factory, mailbox, si_info,
                                 std::move(buffer_handle));
    if (!backing) {
      shared_image_factory->LogGetFactoryFailed(usage, format, gmb_type, size,
                                                debug_label);
      return nullptr;
    }
  } else {
    SharedImageBackingFactory* factory = nullptr;
#if BUILDFLAG(IS_ANDROID)
    if (shared_image_factory->ahb_factory_ &&
        shared_image_factory->ahb_factory_->IsSupportedForMappableBuffer(
            usage, format, gmb_type)) {
      factory = shared_image_factory->ahb_factory_;
    }
#endif  // BUILDFLAG(IS_ANDROID)
    if (!factory) {
      factory = shared_image_factory->GetFactoryByUsage(
          usage, format, size, /*pixel_data=*/{}, gmb_type,
          /*stream=*/std::nullopt, /*params=*/nullptr);
    }
    if (!factory) {
      shared_image_factory->LogGetFactoryFailed(usage, format, gmb_type, size,
                                                debug_label);
      return nullptr;
    }

    auto temp_backing = factory->CreateSharedImage(
        mailbox, si_info, shared_image_factory->IsSharedBetweenThreads(usage),
        std::move(buffer_handle));

    backing = CreateSingleElement(std::move(temp_backing),
                                  shared_image_factory->copy_manager(),
                                  shared_image_factory->GetFactoryRef(),
                                  /*has_external_access=*/true);
  }

  DVLOG_IF(1, !!backing) << "CreateSharedImageWithBuffer[" << backing->GetName()
                         << "] size=" << size.ToString()
                         << " usage=" << CreateLabelForSharedImageUsage(usage)
                         << " format=" << format.ToString() << " gmb_type="
                         << SharedImageFactory::GmbTypeToString(gmb_type);

  return backing;
}

// static
std::unique_ptr<SharedImageBacking> CompoundImageBacking::CreateSharedMemory(
    SharedImageFactory* shared_image_factory,
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    gfx::GpuMemoryBufferHandle handle,
    std::optional<gfx::BufferUsage> buffer_usage) {
  // SharedMemoryImageBacking does not support texture arrays.
  if (si_info.array_layers > 1 ||
      !IsValidSharedMemoryFormat(si_info.size, si_info.format)) {
    return nullptr;
  }

  // When GPU usages are present alongside shared memory, an accompanying GPU
  // backing factory is required.
  const bool has_gpu_usage = HasGpuSharedImageUsage(si_info.usage);
  base::WeakPtr<SharedImageBackingFactory> gpu_backing_factory;
  // When `gpu_usage` is shared between threads (e.g. DISPLAY_* under DrDC),
  // GetFactoryByUsage() shall return a factory that can create a thread-safe
  // backing.
  bool gpu_backing_is_thread_safe = false;

  if (has_gpu_usage) {
    const SharedImageUsageSet gpu_usage = GetGpuSharedImageUsage(si_info.usage);
    auto* factory = shared_image_factory->GetFactoryByUsage(
        gpu_usage, si_info.format, si_info.size,
        /*pixel_data=*/{}, gfx::EMPTY_BUFFER, /*stream=*/std::nullopt,
        /*params=*/nullptr);
    if (!factory) {
      return nullptr;
    }
    gpu_backing_factory = factory->GetWeakPtr();
    gpu_backing_is_thread_safe =
        shared_image_factory->IsSharedBetweenThreads(gpu_usage);
  }

  return CreateSharedMemoryInternal(
      mailbox, si_info, std::move(handle), std::move(buffer_usage),
      std::move(gpu_backing_factory), gpu_backing_is_thread_safe,
      shared_image_factory->copy_manager(),
      shared_image_factory->GetFactoryRef());
}

// static
std::unique_ptr<SharedImageBacking>
CompoundImageBacking::CreateSharedMemoryInternal(
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    gfx::GpuMemoryBufferHandle handle,
    std::optional<gfx::BufferUsage> buffer_usage,
    base::WeakPtr<SharedImageBackingFactory> gpu_backing_factory,
    bool gpu_backing_is_thread_safe,
    scoped_refptr<SharedImageCopyManager> copy_manager,
    scoped_refptr<SharedImageFactoryRef> shared_image_factory) {
  if (si_info.array_layers > 1 ||
      !IsValidSharedMemoryFormat(si_info.size, si_info.format)) {
    return nullptr;
  }

  // The shared memory backing has no lock of its own; in a compound shared
  // between threads, every CPU upload/readback that touches it runs under this
  // compound's lock (NotifyBeginAccess(), CopyToGpuMemoryBuffer()).
  SharedImageInfo shm_si_info(si_info.format, si_info.size, si_info.color_space,
                              si_info.surface_origin, si_info.alpha_type,
                              GetShmSharedImageUsage(si_info.usage),
                              si_info.debug_label);
  std::unique_ptr<SharedImageBacking> shm_backing =
      buffer_usage.has_value()
          ? SharedMemoryImageBackingFactory().CreateSharedImage(
                mailbox, shm_si_info, kNullSurfaceHandle,
                /*is_thread_safe=*/false, *buffer_usage)
          : SharedMemoryImageBackingFactory().CreateSharedImage(
                mailbox, shm_si_info, /*is_thread_safe=*/false,
                std::move(handle));
  if (!shm_backing) {
    return nullptr;
  }

  ElementHolder shm_element;
  shm_element.access_streams = kMemoryAndExternalStreamSet;
  if (kAllowShmOverlays && si_info.usage.Has(gpu::SHARED_IMAGE_USAGE_SCANOUT)) {
    shm_element.access_streams.Put(SharedImageAccessStream::kOverlay);
  }
  shm_element.backing = std::move(shm_backing);

  auto compound = base::WrapUnique(new CompoundImageBacking(
      mailbox, si_info, std::move(shm_element), std::move(copy_manager),
      std::move(shared_image_factory), std::move(buffer_usage)));
  if (gpu_backing_factory &&
      !compound->AddGpuElement(
          std::move(gpu_backing_factory), GetGpuSharedImageUsage(si_info.usage),
          gpu_backing_is_thread_safe, si_info.debug_label)) {
    return nullptr;
  }
  return compound;
}

// static
std::unique_ptr<CompoundImageBacking> CompoundImageBacking::CreateSingleElement(
    std::unique_ptr<SharedImageBacking> backing,
    scoped_refptr<SharedImageCopyManager> copy_manager,
    scoped_refptr<SharedImageFactoryRef> shared_image_factory,
    bool has_external_access) {
  if (!backing) {
    return nullptr;
  }

  const Mailbox mailbox = backing->mailbox();
  const SharedImageInfo si_info(
      backing->format(), backing->size(), backing->color_space(),
      backing->surface_origin(), backing->alpha_type(), backing->usage(),
      backing->debug_label(), backing->array_layers());
  std::optional<gfx::BufferUsage> buffer_usage = backing->buffer_usage();

  // Delegate access stream support checks to the inner backing via
  // SupportsAccess() / Produce*() rather than pre-filtering GPU streams here.
  // External access (`kExternal`) is only present when backed by a GMB or
  // mappable buffer.
  ElementHolder element;
  element.access_streams =
      has_external_access
          ? AccessStreamSet::All()
          : base::Difference(AccessStreamSet::All(), kExternalStreamSet);
  element.backing = std::move(backing);

  return base::WrapUnique(new CompoundImageBacking(
      mailbox, si_info, std::move(element), std::move(copy_manager),
      std::move(shared_image_factory), std::move(buffer_usage)));
}

// static
std::unique_ptr<SharedImageBacking>
CompoundImageBacking::CreateSharedMemoryForTesting(
    SharedImageBackingFactory* gpu_backing_factory,
    scoped_refptr<SharedImageCopyManager> copy_manager,
    const Mailbox& mailbox,
    gfx::GpuMemoryBufferHandle handle,
    const SharedImageInfo& si_info) {
  DCHECK(IsValidSharedMemoryFormat(si_info.size, si_info.format));
  return CreateSharedMemoryInternal(
      mailbox, si_info, std::move(handle), /*buffer_usage=*/std::nullopt,
      gpu_backing_factory ? gpu_backing_factory->GetWeakPtr() : nullptr,
      /*gpu_backing_is_thread_safe=*/false, std::move(copy_manager),
      /*shared_image_factory=*/nullptr);
}

// static
std::unique_ptr<SharedImageBacking>
CompoundImageBacking::CreateSharedMemoryForTesting(
    SharedImageBackingFactory* gpu_backing_factory,
    scoped_refptr<SharedImageCopyManager> copy_manager,
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    gfx::BufferUsage buffer_usage,
    scoped_refptr<SharedImageFactoryRef> shared_image_factory) {
  DCHECK(IsValidSharedMemoryFormat(si_info.size, si_info.format));
  return CreateSharedMemoryInternal(
      mailbox, si_info, gfx::GpuMemoryBufferHandle(), buffer_usage,
      gpu_backing_factory ? gpu_backing_factory->GetWeakPtr() : nullptr,
      /*gpu_backing_is_thread_safe=*/false, std::move(copy_manager),
      std::move(shared_image_factory));
}

CompoundImageBacking::CompoundImageBacking(
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    ElementHolder initial_element,
    scoped_refptr<SharedImageCopyManager> copy_manager,
    scoped_refptr<SharedImageFactoryRef> shared_image_factory,
    std::optional<gfx::BufferUsage> buffer_usage)
    : ClearTrackingSharedImageBacking(
          mailbox,
          si_info,
          initial_element.backing->GetEstimatedSize(),
          ComputeIsThreadSafe(shared_image_factory.get(), si_info.usage),
          std::move(buffer_usage)),
      shared_image_factory_(std::move(shared_image_factory)),
      copy_manager_(std::move(copy_manager)) {
  CHECK(initial_element.backing);
  CHECK_NE(initial_element.backing->GetType(),
           SharedImageBackingType::kCompound);
  DCHECK_EQ(si_info.size, initial_element.backing->size());

  initial_element.backing->SetNotRefCounted();
  RecordBackingTypeUMA(initial_element.backing->GetType());
  SetClearedRectInternal(initial_element.backing->ClearedRect());

  initial_element.content_id_ = latest_content_id_;
  elements_.push_back(std::move(initial_element));
  max_elements_allocated_ = elements_.size();
}

bool CompoundImageBacking::AddGpuElement(
    base::WeakPtr<SharedImageBackingFactory> gpu_backing_factory,
    SharedImageUsageSet gpu_usage,
    bool is_thread_safe,
    std::string debug_label) {
  AutoLock auto_lock(this);
  CHECK(gpu_backing_factory);

  // Create element for GPU-backed access (streams = all except kMemory and
  // kExternal, which belong exclusively to the shared-memory element).
  ElementHolder gpu_element;
  gpu_element.access_streams =
      base::Difference(AccessStreamSet::All(), kMemoryAndExternalStreamSet);

  if (is_thread_safe) {
    // Backing factories are bound to the creating thread, so a GPU backing
    // shared across threads must be allocated eagerly here rather than lazily
    // on first access.
    elements_.push_back(std::move(gpu_element));
    CreateBackingFromBackingFactory(
        gpu_backing_factory.get(), std::move(debug_label), gpu_usage, format(),
        /*is_thread_safe=*/true, elements_.back().backing);
    if (!elements_.back().backing) {
      elements_.pop_back();
      return false;
    }
    max_elements_allocated_ = elements_.size();
    return true;
  }

  SharedImageBackingType factory_type = gpu_backing_factory->GetBackingType();
  gpu_element.create_callback = base::BindOnce(
      &CompoundImageBacking::LazyCreateBacking, base::Unretained(this),
      factory_type, std::move(gpu_backing_factory), gpu_usage,
      std::move(debug_label));
  elements_.push_back(std::move(gpu_element));
  max_elements_allocated_ = elements_.size();
  return true;
}

CompoundImageBacking::~CompoundImageBacking() {
  UMA_HISTOGRAM_COUNTS_100("GPU.CompoundImageBacking.TotalElementsAllocated",
                           max_elements_allocated_);
  if (pending_copy_to_gmb_callback_) {
    std::move(pending_copy_to_gmb_callback_).Run(/*success=*/false);
  }
}

bool CompoundImageBacking::NotifyBeginAccess(SharedImageBacking* backing,
                                             RepresentationAccessMode mode,
                                             SharedImageAccessStream stream) {
  AutoLock auto_lock(this);

  // Identify if this backing is a permanent element of the container or a
  // transient one allocated for a specific representation.
  ElementHolder* access_element = GetElement(backing);

  // FAST PATH: If this is a permanent element and it already has the latest
  // content, we can skip synchronization for read access.
  if (access_element && HasLatestContent(*access_element)) {
    if (mode == RepresentationAccessMode::kWrite) {
      // For write access, this backing will become the new "source of truth".
      ++latest_content_id_;
      access_element->content_id_ = latest_content_id_;
    }
    return true;
  }

  // STALE OR TRANSIENT PATH: Either this permanent backing is out-of-date, or
  // it's a transient backing that needs to be initialized. We must find the
  // permanent element that currently holds the latest content and copy from it.
  ElementHolder* latest_content_element =
      GetElementWithLatestContent(/*exclude_element=*/access_element);
  if (!latest_content_element) {
    // No permanent element holds the most recent content, so the destination
    // backing cannot be synchronized. This can happen if a transient backing
    // was written to but its content could not be copied back to a permanent
    // element on end access. Do not advance versioning so access can recover if
    // an element re-establishes the latest content (e.g. via Update() for SHM
    // backings). Note that if there is no SHM backing (e.g. GPU-only backings)
    // or no Update() occurs, subsequent access calls (including writes) will
    // continue to fail, requiring client-level context/resource re-creation.
    LOG(ERROR) << "No element with latest content available for sync to "
               << backing->GetName();
    return false;
  }

  SharedImageBacking* src_backing = latest_content_element->GetBacking();
  const gfx::Rect src_cleared_rect = src_backing->ClearedRect();
  bool copy_succeeded = false;

  // Skip copying if the source backing has never been cleared, as there is no
  // initialized pixel data to synchronize.
  if (!src_cleared_rect.IsEmpty()) {
    // Copies transfer full planes without clamping to `src_cleared_rect`.
    // Skip copying a partially cleared source into a `kExternal` element
    // (which can be a native GMB/mappable backing or SharedMemoryImageBacking):
    // a client can read uninitialized pixels outside `src_cleared_rect`
    // directly from CPU-mapped memory, whereas client access to GPU-only
    // backings is gated by `ClearedRect()` in the representation.
    // TODO(crbug.com/434215964): Move this check into `SharedImageCopyManager`
    // once backings reliably expose external/CPU-mappability (or copies support
    // sub-rect/zero-padded transfers).
    if (access_element &&
        access_element->access_streams.Has(
            SharedImageAccessStream::kExternal) &&
        src_cleared_rect != gfx::Rect(src_backing->size())) {
      DLOG(ERROR) << "Attempt to copy partially cleared "
                  << src_backing->GetName() << " to " << backing->GetName();
      return false;
    }

    // Copy data from the latest permanent backing into the current backing
    // (which could be another permanent backing or a transient one).
    copy_succeeded = copy_manager_->CopyImage(
        /*src_backing=*/src_backing,
        /*dst_backing=*/backing);

    if (copy_succeeded) {
      // Sync the clear rect from the source backing to the destination backing
      // and the container itself.
      SetClearedRectInternal(src_cleared_rect);
      backing->SetClearedRect(src_cleared_rect);
    } else {
      LOG(ERROR) << "Failed to copy from " << src_backing->GetName() << " to "
                 << backing->GetName();
    }

    const bool is_src_dynamic =
        latest_content_element->is_dynamically_allocated;
    const bool is_dst_dynamic =
        !access_element || access_element->is_dynamically_allocated;
    const int32_t initial_usage =
        static_cast<int32_t>(static_cast<uint32_t>(this->usage()));
    // Encoded as SSDDAA:
    //   SS = src_type (SharedImageBackingType: 00..19)
    //   DD = dst_type (SharedImageBackingType: 00..19)
    //   AA = stream   (SharedImageAccessStream: 00..09)
    const int32_t copy_info =
        static_cast<int32_t>(src_backing->GetType()) * 10000 +
        static_cast<int32_t>(backing->GetType()) * 100 +
        static_cast<int32_t>(stream);

    UMA_HISTOGRAM_BOOLEAN("GPU.CompoundImageBacking.ContentSync.Success",
                          copy_succeeded);
    UMA_HISTOGRAM_ENUMERATION(
        "GPU.CompoundImageBacking.ContentSync.SourceBackingType",
        src_backing->GetType());
    UMA_HISTOGRAM_ENUMERATION(
        "GPU.CompoundImageBacking.ContentSync.DestBackingType",
        backing->GetType());
    UMA_HISTOGRAM_ENUMERATION("GPU.CompoundImageBacking.ContentSync.Reason",
                              mode == RepresentationAccessMode::kRead
                                  ? ContentSyncReason::kRead
                                  : ContentSyncReason::kWrite);
    UMA_HISTOGRAM_ENUMERATION(
        "GPU.CompoundImageBacking.ContentSync.TriggeringAccessStream", stream);
    if (is_src_dynamic || is_dst_dynamic) {
      UMA_HISTOGRAM_SPARSE(
          "GPU.CompoundImageBacking.ContentSync.Dynamic.CopyInfo", copy_info);
      UMA_HISTOGRAM_SPARSE(
          "GPU.CompoundImageBacking.ContentSync.Dynamic."
          "InitialSharedImageUsage",
          initial_usage);
    } else {
      UMA_HISTOGRAM_SPARSE(
          "GPU.CompoundImageBacking.ContentSync.Static.CopyInfo", copy_info);
      UMA_HISTOGRAM_SPARSE(
          "GPU.CompoundImageBacking.ContentSync.Static."
          "InitialSharedImageUsage",
          initial_usage);
    }

    if (!copy_succeeded) {
      // The destination backing was not updated so it must not be exposed to
      // the caller. Do not advance versioning so a future access can retry
      // the sync.
      return false;
    }
  }

  // UPDATE VERSIONING:
  // 1. For WRITE access: Increment the global version. If this is a permanent
  //    element, track that it now holds this latest version. Transient backings
  //    don't track their own version locally as they are destroyed after use,
  //    but their write will be synced back to permanent elements in EndAccess.
  // 2. For READ access: If the copy succeeded, mark this permanent element as
  //    being up-to-date with the latest version.
  if (mode == RepresentationAccessMode::kWrite) {
    ++latest_content_id_;
    if (access_element) {
      access_element->content_id_ = latest_content_id_;
    }
  } else if (copy_succeeded && access_element) {
    access_element->content_id_ = latest_content_id_;
  }
  return true;
}

void CompoundImageBacking::NotifyEndAccess(SharedImageBacking* backing,
                                           RepresentationAccessMode mode) {
  AutoLock auto_lock(this);
  CHECK(backing);

  bool is_transient_backing = !GetElement(backing);

  // If the last access was a write and an underlying backing was accessed,
  // propagate its cleared rect to the compound backing if it's different.
  if (mode == RepresentationAccessMode::kWrite) {
    auto cleared_rect = backing->ClearedRect();
    if (cleared_rect != ClearedRectInternal()) {
      // For transient backings, only update if it's more cleared to avoid
      // overwriting CSI with stale state. Check `ClearedRect().IsEmpty()`
      // explicitly as `Contains(gfx::Rect())` is false for non-zero origins.
      if (!is_transient_backing || ClearedRectInternal().IsEmpty() ||
          cleared_rect.Contains(ClearedRectInternal())) {
        SetClearedRectInternal(cleared_rect);
      }
    }

    // When is_thread_safe() is true, multiple threads can access the backings.
    // If a backing was written to, we proactively sync its content to all other
    // backings. This is especially critical for transient backings (which are
    // not thread-safe but used in a thread-safe container): we must copy their
    // latest content to the permanent backings before the transient backing is
    // destroyed. This ensures that subsequent accesses on other threads will
    // see the updated data. Note that we are copying back to all the backings
    // here, even to those that will never be read. This can be a performance
    // bottleneck when there are multiple backings.
    if (is_thread_safe() && is_transient_backing) {
      if (backing->ClearedRect().IsEmpty()) {
        // Nothing was initialized by the transient write. Restore the previous
        // content version if no permanent element holds `latest_content_id_`
        // so future accesses can still synchronize.
        if (!GetElementWithLatestContent(/*exclude_element=*/nullptr) &&
            latest_content_id_ > 1) {
          --latest_content_id_;
        }
        return;
      }

      for (auto& element : elements_) {
        // TODO(crbug.com/448962784): Avoid lazily creating a non-thread-safe
        // GPU backing here on a different thread for thread-safe compounds
        // (e.g. when `AddGpuElement()` defers creation despite
        // `is_thread_safe()` being true).
        auto* dst_backing = element.GetBacking();
        if (!dst_backing || dst_backing == backing ||
            HasLatestContent(element)) {
          continue;
        }
        // Proactive copies transfer full planes without clamping to
        // `ClearedRect()`. Skip copying a partially cleared transient write
        // into a `kExternal` element (which can be a native GMB/mappable
        // backing or SharedMemoryImageBacking): a client can read
        // uninitialized pixels outside `ClearedRect()` directly from
        // CPU-mapped memory, whereas client access to GPU-only backings is
        // gated by `ClearedRect()` in the representation.
        if (element.access_streams.Has(SharedImageAccessStream::kExternal) &&
            !backing->IsCleared()) {
          DLOG(ERROR) << "DCSI: Skipping proactive copy of partially cleared "
                      << backing->GetName() << " to " << dst_backing->GetName();
          continue;
        }
        if (copy_manager_->CopyImage(backing, dst_backing)) {
          element.content_id_ = latest_content_id_;
          // Propagate the cleared rect after the copy.
          dst_backing->SetClearedRect(ClearedRectInternal());
        } else {
          LOG(ERROR) << "DCSI: Proactive copy from " << backing->GetName()
                     << " to " << dst_backing->GetName() << " failed.";
        }
      }
    }
  }
}

void CompoundImageBacking::OnContextLost() {
  ClearTrackingSharedImageBacking::OnContextLost();
  AutoLock auto_lock(this);
  for (const auto& element : elements_) {
    if (element.backing) {
      element.backing->OnContextLost();
    }
  }
}

void CompoundImageBacking::SetPurgeable(bool purgeable) {
  AutoLock auto_lock(this);
  for (auto& element : elements_) {
    if (element.backing) {
      element.backing->SetPurgeable(purgeable);
    }
  }
}

bool CompoundImageBacking::IsPurgeable() const {
  AutoLock auto_lock(this);
  for (const auto& element : elements_) {
    // If any of the elements is purgeable, then return true. The caller may
    // rely on the return value to e.g. recreate data, so needs to be an OR, nor
    // an AND.
    if (element.backing && element.backing->IsPurgeable()) {
      return true;
    }
  }
  return false;
}

SharedImageBackingType CompoundImageBacking::GetType() const {
  return SharedImageBackingType::kCompound;
}

void CompoundImageBacking::Update(gfx::GpuFenceHandle in_fence) {
  // Update() synchronizes CPU-side or external writes (from Shared Memory or
  // GMB) with the GPU. Forward to the single element that owns the external
  // access stream.
  AutoLock auto_lock(this);
  ElementHolder* external_element = nullptr;
  for (auto& element : elements_) {
    if (element.access_streams.Has(SharedImageAccessStream::kExternal)) {
      CHECK(!external_element);
      external_element = &element;
    }
  }
  if (!external_element || !external_element->backing) {
    DLOG(ERROR)
        << "Attempted to Update() a SharedImage without external access";
    return;
  }

  external_element->backing->Update(std::move(in_fence));

  // Incrementing the content ID marks this backing as the new "source
  // of truth." Subsequent access to other backings will trigger an
  // efficient copy from this element to ensure consistency.
  external_element->content_id_ = ++latest_content_id_;
  // Mirror the external backing's cleared state (e.g. restored by
  // SharedMemoryImageBacking::Update() after an earlier discard).
  SetClearedRectInternal(external_element->backing->ClearedRect());
}

// Outcome of PrepareCopyToGpuMemoryBuffer():
// - `already_current` true: destination already has the latest content.
// - `dst_element` and `src_element` non-null: copy `src_element` into
//   `dst_element`.
// - Otherwise: validation failed; reject the copy.
// Pointers into `elements_` are only valid while `lock_` is held.
struct CompoundImageBacking::CopyToGmbPlan {
  bool already_current = false;
  ElementHolder* dst_element = nullptr;
  ElementHolder* src_element = nullptr;

  STACK_ALLOCATED();
};

CompoundImageBacking::CopyToGmbPlan
CompoundImageBacking::PrepareCopyToGpuMemoryBuffer(bool is_async) {
  if (elements_.empty() || !elements_[0].backing ||
      elements_[0].backing->GetType() !=
          SharedImageBackingType::kSharedMemory) {
    DLOG_IF(ERROR, is_async)
        << "CopyToGpuMemoryBufferAsync called without shared memory backing";
    return {};
  }
  ElementHolder& dst_element = elements_[0];
  // Copying to a client-mapped GpuMemoryBuffer reads back full planes, so both
  // the container and source backing must be fully cleared.
  if (!IsClearedInternal()) {
    DLOG(ERROR) << "Attempt to copy uninitialized CompoundImageBacking to "
                   "GpuMemoryBuffer";
    return {};
  }
  if (HasLatestContent(dst_element)) {
    return {.already_current = true};
  }
  if (is_async && pending_copy_to_gmb_callback_) {
    DLOG(ERROR) << "Existing CopyToGpuMemoryBuffer operation pending";
    return {};
  }

  ElementHolder* src_element =
      GetElementWithLatestContent(/*exclude_element=*/&dst_element);
  if (!src_element || !src_element->GetBacking()->IsCleared()) {
    LOG(ERROR) << "Failed to copy to shared memory";
    return {};
  }
  return {.dst_element = &dst_element, .src_element = src_element};
}

bool CompoundImageBacking::CopyToGpuMemoryBuffer() {
  AutoLock auto_lock(this);
  CopyToGmbPlan plan = PrepareCopyToGpuMemoryBuffer(/*is_async=*/false);
  if (plan.already_current) {
    return true;
  }
  if (!plan.src_element) {
    return false;
  }

  if (!copy_manager_->CopyImage(plan.src_element->GetBacking(),
                                plan.dst_element->backing.get())) {
    LOG(ERROR) << "Failed to copy to shared memory";
    return false;
  }

  plan.dst_element->content_id_ = latest_content_id_;
  plan.dst_element->backing->SetClearedRect(ClearedRectInternal());
  return true;
}

void CompoundImageBacking::CopyToGpuMemoryBufferAsync(
    base::OnceCallback<void(bool)> callback) {
  if (is_thread_safe()) {
    // SharedMemoryImageBacking has no lock of its own, so thread-safe
    // compounds must hold the container lock across the entire readback to
    // avoid racing with cross-thread NotifyBeginAccess()/Update().
    std::move(callback).Run(CopyToGpuMemoryBuffer());
    return;
  }

  SharedImageBacking* src_backing = nullptr;
  SharedImageBacking* dst_backing = nullptr;
  uint64_t src_content_id = 0;
  bool immediate_success = false;
  base::OnceCallback<void(bool)> immediate_callback;
  {
    AutoLock auto_lock(this);
    CopyToGmbPlan plan = PrepareCopyToGpuMemoryBuffer(/*is_async=*/true);
    if (plan.src_element) {
      src_backing = plan.src_element->GetBacking();
      dst_backing = plan.dst_element->backing.get();
      src_content_id = plan.src_element->content_id_;
      pending_copy_to_gmb_callback_ = std::move(callback);
    } else {
      immediate_success = plan.already_current;
      immediate_callback = std::move(callback);
    }
  }

  if (!src_backing) {
    std::move(immediate_callback).Run(immediate_success);
    return;
  }

  copy_manager_->CopyImageAsync(
      src_backing, dst_backing,
      base::BindOnce(&CompoundImageBacking::OnCopyToGpuMemoryBufferComplete,
                     base::Unretained(this), src_content_id));
}

void CompoundImageBacking::OnCopyToGpuMemoryBufferComplete(
    uint64_t src_content_id,
    bool success) {
  base::OnceCallback<void(bool)> callback;
  {
    AutoLock auto_lock(this);
    if (success) {
      // `shm_element.content_id_` is set by originating copy rather than
      // `latest_content_id_`, because the GPU element can be written while this
      // copy was in flight, and shared memory holds pixels from before that GPU
      // write.
      // Shared memory can hold a newer `content_id_` if `Update()` ran while
      // this copy was in flight, maintain most recent
      // `shm_element.content_id_`.
      auto& shm_element = elements_[0];
      if (src_content_id > shm_element.content_id_) {
        shm_element.content_id_ = src_content_id;
        if (HasLatestContent(shm_element)) {
          shm_element.backing->SetClearedRect(ClearedRectInternal());
        }
      }
    }
    callback = std::move(pending_copy_to_gmb_callback_);
  }
  if (callback) {
    std::move(callback).Run(success);
  }
}

void CompoundImageBacking::SetClearedRect(const gfx::Rect& cleared_rect) {
  AutoLock auto_lock(this);
  SetClearedRectInternal(cleared_rect);

  // Only mark backings that hold the latest content as cleared so stale
  // backings aren't marked cleared before their pixels are synced. When
  // resetting to empty (e.g. WEBGPU_MAILBOX_DISCARD before BeginAccess), reset
  // all backings so none retain an old cleared state.
  for (auto& element : elements_) {
    if (element.backing &&
        (HasLatestContent(element) || cleared_rect.IsEmpty())) {
      element.backing->SetClearedRect(cleared_rect);
    }
  }
}

void CompoundImageBacking::MarkForDestruction() {
  AutoLock auto_lock(this);
  for (const auto& element : elements_) {
    if (element.backing) {
      element.backing->MarkForDestruction();
    }
  }
}

gfx::GpuMemoryBufferHandle CompoundImageBacking::GetGpuMemoryBufferHandle() {
  // A GpuMemoryBufferHandle corresponds to the shared memory or native buffer
  // (like an IOSurface, AHardwareBuffer, or DXGI Handle) that backs the image.
  //
  // Per this backing's design:
  // 1. Any CPU-mappable backing including SharedMemoryImageBacking is always
  // created only at initialization time and never allocated dynamically during
  // runtime. Hence it is guaranteed to be at elements_[0].
  // 2. |elements_| always contains at least one element.
  AutoLock auto_lock(this);
  CHECK(!elements_.empty());
  auto& element = elements_[0];
  CHECK(element.backing);
  return element.backing->GetGpuMemoryBufferHandle();
}

scoped_refptr<gfx::NativePixmap> CompoundImageBacking::GetNativePixmap() {
  // The purpose of this function is to get NativePixmap for overlay testing,
  // so it needs be the same NativePixmap that we would later get from the
  // ProduceOverlay representation. Hence using Overlay stream backing here.
  AutoLock auto_lock(this);
  for (const auto& element : elements_) {
    if (element.access_streams.Has(SharedImageAccessStream::kOverlay) &&
        element.backing) {
      return element.backing->GetNativePixmap();
    }
  }
  return nullptr;
}

#if BUILDFLAG(IS_ANDROID)
std::optional<VulkanYCbCrInfo> CompoundImageBacking::GetVkCbCrInfo(
    SharedContextState* context_state) {
  AutoLock auto_lock(this);
  for (const auto& element : elements_) {
    if (element.backing) {
      auto info = element.backing->GetVkCbCrInfo(context_state);
      if (info) {
        return info;
      }
    }
  }
  return std::nullopt;
}
#endif

template <typename WrappedRep, typename ProduceFn, typename... ExtraArgs>
std::unique_ptr<typename WrappedRep::BaseRepresentation>
CompoundImageBacking::ProduceWrapped(SharedImageManager* manager,
                                     MemoryTypeTracker* tracker,
                                     SharedImageAccessStream stream,
                                     const AccessParams& params,
                                     ProduceFn&& produce_fn,
                                     ExtraArgs&&... extra_args) {
  std::unique_ptr<SharedImageBacking> transient_backing;
  SharedImageBacking* backing =
      GetOrAllocateBacking(stream, params, transient_backing);
  if (!backing) {
    return nullptr;
  }

  auto real_rep = std::forward<ProduceFn>(produce_fn)(backing);
  if (!real_rep) {
    return nullptr;
  }

  return std::make_unique<WrappedRep>(
      manager, this, tracker, std::forward<ExtraArgs>(extra_args)...,
      std::move(real_rep), std::move(transient_backing));
}

std::unique_ptr<DawnImageRepresentation> CompoundImageBacking::ProduceDawn(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker,
    const wgpu::Device& device,
    wgpu::BackendType backend_type,
    std::vector<wgpu::TextureFormat> view_formats,
    scoped_refptr<SharedContextState> context_state) {
  AccessParams access_params;
  access_params.wgpu_device = device;
  access_params.context_state = context_state;
  return ProduceWrapped<WrappedDawnCompoundImageRepresentation>(
      manager, tracker, SharedImageAccessStream::kDawn, access_params,
      [&](SharedImageBacking* backing) {
        return backing->ProduceDawn(manager, tracker, device, backend_type,
                                    std::move(view_formats),
                                    std::move(context_state));
      });
}

std::unique_ptr<DawnBufferRepresentation>
CompoundImageBacking::ProduceDawnBuffer(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker,
    const wgpu::Device& device,
    wgpu::BackendType backend_type,
    scoped_refptr<SharedContextState> context_state) {
  AccessParams access_params;
  access_params.wgpu_device = device;
  access_params.context_state = context_state;
  return ProduceWrapped<WrappedDawnBufferCompoundImageRepresentation>(
      manager, tracker, SharedImageAccessStream::kDawnBuffer, access_params,
      [&](SharedImageBacking* backing) {
        return backing->ProduceDawnBuffer(
            manager, tracker, device, backend_type, std::move(context_state));
      });
}

std::unique_ptr<GLTextureImageRepresentation>
CompoundImageBacking::ProduceGLTexture(SharedImageManager* manager,
                                       MemoryTypeTracker* tracker) {
  return ProduceWrapped<WrappedGLTextureCompoundImageRepresentation>(
      manager, tracker, SharedImageAccessStream::kGL, AccessParams(),
      [&](SharedImageBacking* backing) {
        return backing->ProduceGLTexture(manager, tracker);
      });
}

std::unique_ptr<GLTexturePassthroughImageRepresentation>
CompoundImageBacking::ProduceGLTexturePassthrough(SharedImageManager* manager,
                                                  MemoryTypeTracker* tracker) {
  return ProduceWrapped<WrappedGLTexturePassthroughCompoundImageRepresentation>(
      manager, tracker, SharedImageAccessStream::kGL, AccessParams(),
      [&](SharedImageBacking* backing) {
        return backing->ProduceGLTexturePassthrough(manager, tracker);
      });
}

std::unique_ptr<SkiaGaneshImageRepresentation>
CompoundImageBacking::ProduceSkiaGanesh(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker,
    scoped_refptr<SharedContextState> context_state) {
  AccessParams access_params;
  access_params.context_state = context_state;
  auto* gr_context = context_state ? context_state->gr_context() : nullptr;
  return ProduceWrapped<WrappedSkiaGaneshCompoundImageRepresentation>(
      manager, tracker, SharedImageAccessStream::kSkia, access_params,
      [&](SharedImageBacking* backing) {
        return backing->ProduceSkiaGanesh(manager, tracker,
                                          std::move(context_state));
      },
      gr_context);
}

std::unique_ptr<SkiaGraphiteImageRepresentation>
CompoundImageBacking::ProduceSkiaGraphite(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker,
    scoped_refptr<SharedContextState> context_state) {
  AccessParams access_params;
  access_params.context_state = context_state;
  return ProduceWrapped<WrappedSkiaGraphiteCompoundImageRepresentation>(
      manager, tracker, SharedImageAccessStream::kSkia, access_params,
      [&](SharedImageBacking* backing) {
        return backing->ProduceSkiaGraphite(manager, tracker,
                                            std::move(context_state));
      });
}

std::unique_ptr<OverlayImageRepresentation>
CompoundImageBacking::ProduceOverlay(SharedImageManager* manager,
                                     MemoryTypeTracker* tracker) {
  return ProduceWrapped<WrappedOverlayCompoundImageRepresentation>(
      manager, tracker, SharedImageAccessStream::kOverlay, AccessParams(),
      [&](SharedImageBacking* backing) {
        return backing->ProduceOverlay(manager, tracker);
      });
}

std::unique_ptr<WebNNTensorRepresentation>
CompoundImageBacking::ProduceWebNNTensor(SharedImageManager* manager,
                                         MemoryTypeTracker* tracker) {
  return ProduceWrapped<WrappedWebNNTensorCompoundImageRepresentation>(
      manager, tracker, SharedImageAccessStream::kWebNNTensor, AccessParams(),
      [&](SharedImageBacking* backing) {
        return backing->ProduceWebNNTensor(manager, tracker);
      });
}

std::unique_ptr<MemoryImageRepresentation> CompoundImageBacking::ProduceMemory(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker) {
  return ProduceWrapped<WrappedMemoryCompoundImageRepresentation>(
      manager, tracker, SharedImageAccessStream::kMemory, AccessParams(),
      [&](SharedImageBacking* backing) {
        return backing->ProduceMemory(manager, tracker);
      });
}

std::unique_ptr<VideoImageRepresentation> CompoundImageBacking::ProduceVideo(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker,
    VideoDevice device) {
  return ProduceWrapped<WrappedVideoCompoundImageRepresentation>(
      manager, tracker, SharedImageAccessStream::kVaapi, AccessParams(),
      [&](SharedImageBacking* backing) {
        return backing->ProduceVideo(manager, tracker, device);
      });
}

#if BUILDFLAG(ENABLE_VULKAN)
std::unique_ptr<VulkanImageRepresentation> CompoundImageBacking::ProduceVulkan(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker,
    gpu::VulkanDeviceQueue* vulkan_device_queue,
    gpu::VulkanImplementation& vulkan_impl,
    bool needs_detiling) {
  return ProduceWrapped<WrappedVulkanCompoundImageRepresentation>(
      manager, tracker, SharedImageAccessStream::kVulkan, AccessParams(),
      [&](SharedImageBacking* backing) {
        return backing->ProduceVulkan(manager, tracker, vulkan_device_queue,
                                      vulkan_impl, needs_detiling);
      },
      vulkan_device_queue, vulkan_impl);
}
#endif

base::trace_event::MemoryAllocatorDump* CompoundImageBacking::OnMemoryDump(
    const std::string& dump_name,
    base::trace_event::MemoryAllocatorDumpGuid client_guid,
    base::trace_event::ProcessMemoryDump* pmd,
    uint64_t client_tracing_id) {
  // Create dump but don't add scalar size. The size will be inferred from the
  // sizes of the sub-backings.
  AutoLock auto_lock(this);
  base::trace_event::MemoryAllocatorDump* dump =
      pmd->CreateAllocatorDump(dump_name);

  dump->AddString("type", "", GetName());
  dump->AddString("dimensions", "", size().ToString());
  dump->AddString("format", "", format().ToString());
  dump->AddString("usage", "", CreateLabelForSharedImageUsage(usage()));

  // Add ownership edge to `client_guid` which expresses shared ownership with
  // the client process for the top level dump.
  pmd->CreateSharedGlobalAllocatorDump(client_guid);
  pmd->AddOwnershipEdge(dump->guid(), client_guid,
                        static_cast<int>(TracingImportance::kNotOwner));

  // Add dumps nested under `dump_name` for child backings owned by compound
  // image. These get different shared GUIDs to add ownership edges with GPU
  // texture or shared memory.
  for (int i = 0; i < static_cast<int>(elements_.size()); ++i) {
    auto* backing = elements_[i].backing.get();
    if (!backing)
      continue;

    // When CompoundImageBacking wraps a single backing, use the client's global
    // Mailbox GUID instead of sub-backing GUID. This ensures correct effective
    // size attribution to the client process where client claims all of the
    // memory/effective_size(since client usually has higher
    // TracingImportance(2) than service side (0)).
    // This does not work well when CompoundImageBacking has multiple gpu
    // backings. In that case, each child element creates its own sub-backing
    // GUID and links to it rather than linking to global mailbox GUID. However,
    // the client only knows about the single Global Mailbox GUID. As a result,
    // the client claims the Global GUID, but the GPU service claims the memory
    // for the individual Sub-Backing GUIDs. This leads to over-reporting
    // (actual effective_size = Client Size + Sum of Sub-Backings instead of
    // expected effective_size = Sum of Sub-Backings). This is currently a known
    // architectural limitation that requires further design to unify memory
    // attribution (e.g., via dynamic IPC updates to the client about total
    // elements OR by shifting total ownership to the service with higher
    // importance).
    auto element_client_guid =
        elements_.size() == 1 ? client_guid
                              : GetSubBackingGUIDForTracing(mailbox(), i + 1);
    std::string element_dump_name =
        base::StringPrintf("%s/element_%d", dump_name.c_str(), i);
    backing->OnMemoryDump(element_dump_name, element_client_guid, pmd,
                          client_tracing_id);
  }
  return dump;
}

CompoundImageBacking::ElementHolder* CompoundImageBacking::GetElement(
    const SharedImageBacking* backing) {
  for (auto& element : elements_) {
    if (element.backing.get() == backing) {
      return &element;
    }
  }
  return nullptr;
}

CompoundImageBacking::ElementHolder*
CompoundImageBacking::GetElementWithLatestContent(
    const ElementHolder* exclude_element) {
  // Note that for now iterating over all elements should be fine since we would
  // likely not ever had too many backings existing concurrently. We can
  // optimize this code by using better algorithm or more suitable data
  // structure later if needed.
  for (auto& element : elements_) {
    if (&element != exclude_element && HasLatestContent(element) &&
        element.GetBacking()) {
      return &element;
    }
  }
  return nullptr;
}

SharedImageBacking* CompoundImageBacking::GetOrAllocateBacking(
    SharedImageAccessStream stream,
    const AccessParams& params,
    std::unique_ptr<SharedImageBacking>& out_transient_backing) {
  AutoLock auto_lock(this);
  ElementHolder* best_match = nullptr;
  ElementHolder* any_match = nullptr;
  std::optional<SharedImageBackingType> incompatible_backing_type;

  // Note that for now iterating over all elements should be fine since we would
  // likely not ever had too many backings existing concurrently. We can
  // optimize this code by using better algorithm or more suitable data
  // structure later if needed.
  for (auto& element : elements_) {
    if (element.access_streams.Has(stream) && element.GetBacking()) {
      if (element.GetBacking()->SupportsAccess(stream, params)) {
        if (HasLatestContent(element)) {
          best_match = &element;
          break;
        }
        if (!any_match) {
          any_match = &element;
        }
      } else if (!incompatible_backing_type) {
        incompatible_backing_type = element.GetBacking()->GetType();
      }
    }
  }

  ElementHolder* target_element = best_match ? best_match : any_match;
  if (target_element) {
    return target_element->GetBacking();
  }

  // If no existing backing supports the requested access, try to dynamically
  // allocate a compatible backing.
  if (shared_image_factory_) {
    // When the original format has PrefersExternalSampler() set(which can be
    // only set for multiplanar formats), then per plane texture access is not
    // allowed. It can be only sampled as single RGBA texture on the GPU.
    // When a secondary or transient backings is allocated dynamically, it
    // requires data to be copied from existing backing into this new backing.
    // Since data from existing backing can only be sampled as RGBA, the new
    // backing must also be of RGBA format in order to receive readback data as
    // RGBA. Therefore, map such formats to single-plane RGBA based on channel
    // format for dynamic backing allocation.
    viz::SharedImageFormat backing_format = GetEffectiveCopyFormat(format());
    SharedImageUsageSet usage = GetUsageFromAccessStream(stream, params);
    std::unique_ptr<SharedImageBacking> new_backing;
    shared_image_factory_->Execute([&](SharedImageFactory* factory) {
      // Execute() runs synchronously while `auto_lock` is held.
      AssertLockAcquired();
      SharedImageBackingFactory* gpu_backing_factory =
          factory->GetFactoryByUsage(usage, backing_format, size(),
                                     /*pixel_data=*/{}, gfx::EMPTY_BUFFER,
                                     stream, &params);
      if (gpu_backing_factory) {
        CreateBackingFromBackingFactory(gpu_backing_factory, debug_label(),
                                        usage, backing_format,
                                        /*is_thread_safe=*/false, new_backing);
      }
    });

    UMA_HISTOGRAM_BOOLEAN("GPU.CompoundImageBacking.DynamicAllocation.Success",
                          !!new_backing);

    if (new_backing) {
      if (format().PrefersExternalSampler()) {
        CHECK_EQ(new_backing->format(), backing_format);
      }
      // If the CSI container is thread-safe, we treat newly created backings
      // as transient if they are not thread-safe. They will be owned by the
      // representation and destroyed after use. This ensures that a
      // non-thread-safe backing allocated on one thread doesn't persist in
      // the thread-safe container, which could lead to race conditions if
      // accessed from another thread later.
      const bool is_transient =
          is_thread_safe() && !new_backing->is_thread_safe();
      UMA_HISTOGRAM_ENUMERATION(
          "GPU.CompoundImageBacking.DynamicAllocation.BackingType",
          new_backing->GetType());
      if (incompatible_backing_type) {
        UMA_HISTOGRAM_ENUMERATION(
            "GPU.CompoundImageBacking.DynamicAllocation."
            "IncompatibleExistingBackingType",
            *incompatible_backing_type);
      }
      const bool has_shm_backing = !elements_.empty() && elements_[0].backing &&
                                   elements_[0].backing->GetType() ==
                                       SharedImageBackingType::kSharedMemory;
      UMA_HISTOGRAM_BOOLEAN(
          "GPU.CompoundImageBacking.DynamicAllocation.HasSharedMemoryBacking",
          has_shm_backing);
      UMA_HISTOGRAM_BOOLEAN(
          "GPU.CompoundImageBacking.DynamicAllocation.IsTransientBacking",
          is_transient);
      UMA_HISTOGRAM_ENUMERATION(
          "GPU.CompoundImageBacking.DynamicAllocation.AccessStream", stream);
      UMA_HISTOGRAM_SPARSE(
          "GPU.CompoundImageBacking.DynamicAllocation."
          "InitialSharedImageUsage",
          static_cast<int32_t>(static_cast<uint32_t>(this->usage())));

      if (is_transient) {
        out_transient_backing = std::move(new_backing);
        return out_transient_backing.get();
      }

      // Else we treat the backing as non-transient and add it to the list of
      // alive elements. This is done when either the container is not
      // thread-safe or the new backing itself is thread-safe.
      ElementHolder element;
      element.access_streams.Put(stream);
      element.backing = std::move(new_backing);
      element.is_dynamically_allocated = true;
      elements_.push_back(std::move(element));
      if (elements_.size() > max_elements_allocated_) {
        max_elements_allocated_ = elements_.size();
      }
      return elements_.back().GetBacking();
    }
  }

  LOG(ERROR) << "Could not find or create a backing for stream " << stream;
  return nullptr;
}

void CompoundImageBacking::CreateBackingFromBackingFactory(
    SharedImageBackingFactory* backing_factory,
    std::string debug_label,
    SharedImageUsageSet usage,
    viz::SharedImageFormat backing_format,
    bool is_thread_safe,
    std::unique_ptr<SharedImageBacking>& backing) {
  // This method assumes the caller has already ensured the factory is alive
  // and synchronized (e.g. by holding the SharedImageFactoryRef lock).
  CHECK(backing_factory);

  // The new backing must describe the same image as this compound, including
  // its layer count.
  SharedImageInfo si_info(backing_format, size(), color_space(),
                          surface_origin(), alpha_type(), usage,
                          std::move(debug_label), array_layers());
  backing = backing_factory->CreateSharedImage(
      mailbox(), si_info, kNullSurfaceHandle, is_thread_safe);
  if (!backing) {
    DLOG(ERROR) << "Failed to allocate GPU backing";
    return;
  }

  // Since the owned GPU backing is never registered with SharedImageManager
  // it's not recorded in UMA histogram there.
  RecordBackingTypeUMA(backing->GetType());

  backing->SetNotRefCounted();

  // Update peak GPU memory tracking with the new estimated size.
  size_t estimated_size = 0;
  for (auto& element : elements_) {
    if (element.backing) {
      estimated_size += element.backing->GetEstimatedSize();
    }
  }

  UpdateEstimatedSize(estimated_size);
}

void CompoundImageBacking::LazyCreateBacking(
    SharedImageBackingType factory_type,
    base::WeakPtr<SharedImageBackingFactory> test_factory,
    SharedImageUsageSet usage,
    std::string debug_label,
    std::unique_ptr<SharedImageBacking>& backing) {
  // This method provides a thread-safe way to lazily create a backing.
  // It uses the factory type to re-identify the correct factory under a lock,
  // avoiding the use of thread-affine WeakPtrs in production.
  // Only invoked via ElementHolder::CreateBackingIfNecessary() while `lock_` is
  // held.
  AssertLockAcquired();
  if (shared_image_factory_) {
    shared_image_factory_->Execute([&](SharedImageFactory* factory) {
      // Execute() runs synchronously while `lock_` is held.
      AssertLockAcquired();
      // Find the factory by type while holding the lock to ensure its lifetime.
      auto* bf = factory->GetFactoryByType(factory_type);
      if (bf) {
        CreateBackingFromBackingFactory(bf, std::move(debug_label), usage,
                                        format(), /*is_thread_safe=*/false,
                                        backing);
      }
    });
  } else if (test_factory) {
    // Fallback for tests where SharedImageFactoryRef is not present.
    // These tests are currently single-threaded.
    CHECK_IS_TEST();
    CreateBackingFromBackingFactory(test_factory.get(), std::move(debug_label),
                                    usage, format(), /*is_thread_safe=*/false,
                                    backing);
  }
}

bool CompoundImageBacking::HasLatestContent(
    const ElementHolder& element) const {
  return element.content_id_ == latest_content_id_;
}

void CompoundImageBacking::OnAddSecondaryReference() {
  // When client adds a reference from another processes it expects this
  // SharedImage can outlive original factory ref and so potentially
  // SharedimageFactory. We should create all backings now as we might not have
  // access to corresponding SharedImageBackingFactories later.
  AutoLock auto_lock(this);
  for (auto& element : elements_) {
    element.CreateBackingIfNecessary();
  }
}

CompoundImageBacking::ElementHolder::ElementHolder() = default;
CompoundImageBacking::ElementHolder::~ElementHolder() = default;
CompoundImageBacking::ElementHolder::ElementHolder(ElementHolder&& other) =
    default;
CompoundImageBacking::ElementHolder&
CompoundImageBacking::ElementHolder::operator=(ElementHolder&& other) = default;

void CompoundImageBacking::ElementHolder::CreateBackingIfNecessary() {
  if (create_callback) {
    std::move(create_callback).Run(backing);
  }
}

SharedImageBacking* CompoundImageBacking::ElementHolder::GetBacking() {
  CreateBackingIfNecessary();
  return backing.get();
}

GPU_GLES2_EXPORT std::ostream& operator<<(
    std::ostream& os,
    gpu::SharedImageAccessStream access_stream) {
  switch (access_stream) {
    case gpu::SharedImageAccessStream::kSkia:
      os << "kSkia";
      break;
    case gpu::SharedImageAccessStream::kOverlay:
      os << "kOverlay";
      break;
    case gpu::SharedImageAccessStream::kGL:
      os << "kGL";
      break;
    case gpu::SharedImageAccessStream::kDawn:
      os << "kDawn";
      break;
    case gpu::SharedImageAccessStream::kDawnBuffer:
      os << "kDawnBuffer";
      break;
    case gpu::SharedImageAccessStream::kMemory:
      os << "kMemory";
      break;
    case gpu::SharedImageAccessStream::kVaapi:
      os << "kVaapi";
      break;
    case gpu::SharedImageAccessStream::kWebNNTensor:
      os << "kWebNNTensor";
      break;
    case gpu::SharedImageAccessStream::kVulkan:
      os << "kVulkan";
      break;
    case gpu::SharedImageAccessStream::kExternal:
      os << "kExternal";
      break;
  }
  return os;
}

}  // namespace gpu
