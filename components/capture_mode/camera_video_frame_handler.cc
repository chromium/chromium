// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/capture_mode/camera_video_frame_handler.h"

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/shared_memory_mapping.h"
#include "base/memory/unsafe_shared_memory_region.h"
#include "base/memory/weak_ptr.h"
#include "base/system/sys_info.h"
#include "components/capture_mode/capture_mode_util.h"
#include "components/viz/common/gpu/context_lost_observer.h"
#include "components/viz/common/gpu/context_provider.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "gpu/command_buffer/client/shared_image_interface.h"
#include "gpu/command_buffer/common/shared_image_capabilities.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/config/gpu_feature_info.h"
#include "gpu/config/gpu_finch_features.h"
#include "media/base/format_utils.h"
#include "media/base/media_switches.h"
#include "media/base/video_frame.h"
#include "media/base/video_types.h"
#include "media/capture/video_capture_types.h"
#include "mojo/public/cpp/system/buffer.h"
#include "ui/base/ui_base_features.h"
#include "ui/compositor/compositor.h"
#include "ui/gfx/buffer_types.h"
#include "ui/gfx/geometry/size.h"

#if BUILDFLAG(IS_WIN)
#include "gpu/command_buffer/common/shared_image_capabilities.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "media/capture/video/apple/video_capture_device_factory_apple.h"  // nogncheck
#endif

namespace capture_mode {

namespace {

// The `kGpuMemoryBuffer` type is requested only when running on an actual
// device. This allows force-requesting them when testing in which case
// SharedMemory GMBs are used.
bool g_force_use_gpu_memory_buffer_for_test = false;

viz::SharedImageFormat GetSharedImageFormat() {
  return g_force_use_gpu_memory_buffer_for_test
             ? viz::SinglePlaneFormat::kBGRA_8888
             : viz::MultiPlaneFormat::kNV12;
}

#if BUILDFLAG(IS_CHROMEOS)
// Adjusts the requested video capture `params` depending on whether we're
// running on an actual device or the linux-chromeos build.
void AdjustParamsForCurrentConfig(media::VideoCaptureParams* params) {
  DCHECK(params);

  // The default params are good enough when running on linux-chromeos.
  if (!base::SysInfo::IsRunningOnChromeOS() &&
      !g_force_use_gpu_memory_buffer_for_test) {
    DCHECK_EQ(params->buffer_type,
              media::VideoCaptureBufferType::kSharedMemory);
    return;
  }

  // On an actual device, the camera HAL only supports NV12 pixel formats in a
  // GPU memory buffer.
  params->requested_format.pixel_format = media::PIXEL_FORMAT_NV12;
  params->buffer_type = media::VideoCaptureBufferType::kGpuMemoryBuffer;
}

bool IsFatalError(media::VideoCaptureError error) {
  switch (error) {
    case media::VideoCaptureError::kCrosHalV3FailedToStartDeviceThread:
    case media::VideoCaptureError::kCrosHalV3DeviceDelegateMojoConnectionError:
    case media::VideoCaptureError::
        kCrosHalV3DeviceDelegateFailedToOpenCameraDevice:
    case media::VideoCaptureError::
        kCrosHalV3DeviceDelegateFailedToInitializeCameraDevice:
    case media::VideoCaptureError::
        kCrosHalV3DeviceDelegateFailedToConfigureStreams:
    case media::VideoCaptureError::kCrosHalV3BufferManagerFatalDeviceError:
      return true;
    default:
      return false;
  }
}
#endif

#if BUILDFLAG(IS_WIN)
bool IsD3DSharedImageSupported(ui::ContextFactory* context_factory) {
  DCHECK(context_factory);
  if (auto provider =
          context_factory->SharedMainThreadRasterContextProvider()) {
    auto* shared_image_interface = provider->SharedImageInterface();
    return shared_image_interface &&
           shared_image_interface->GetCapabilities().shared_image_d3d;
  }
  return false;
}

void AdjustWinParamsForCurrentConfig(media::VideoCaptureParams* params,
                                     ui::ContextFactory* context_factory) {
  if (media::IsMediaFoundationD3D11VideoCaptureEnabled() &&
      params->requested_format.pixel_format == media::PIXEL_FORMAT_NV12) {
    if (IsGpuRasterizationSupported(context_factory)) {
      params->buffer_type = media::VideoCaptureBufferType::kGpuMemoryBuffer;
    } else {
      params->requested_format.pixel_format = media::PIXEL_FORMAT_I420;
    }
  }
}
#endif

#if BUILDFLAG(IS_MAC)
void AdjustMacParamsForCurrentConfig(media::VideoCaptureParams* params,
                                     const std::string& device_id) {
  if (media::ShouldEnableGpuMemoryBuffer(device_id)) {
    params->buffer_type = media::VideoCaptureBufferType::kGpuMemoryBuffer;
  }
}
#endif

// -----------------------------------------------------------------------------
// SharedMemoryBufferHandleHolder:

// Defines an implementation for a `BufferHandleHolder` that can extract a video
// frame that is backed by a `kSharedMemory` buffer type.
class SharedMemoryBufferHandleHolder : public BufferHandleHolder {
 public:
  explicit SharedMemoryBufferHandleHolder(
      const base::UnsafeSharedMemoryRegion& region)
      : mapping_(base::MakeRefCounted<
                 base::RefCountedData<base::WritableSharedMemoryMapping>>(
            region.Map())) {
    CHECK(region.IsValid());
  }
  explicit SharedMemoryBufferHandleHolder(
      media::mojom::VideoBufferHandlePtr buffer_handle)
      : SharedMemoryBufferHandleHolder(
            buffer_handle->get_unsafe_shmem_region()) {
#if BUILDFLAG(IS_CHROMEOS)
    DCHECK(!base::SysInfo::IsRunningOnChromeOS());
#endif
  }
  SharedMemoryBufferHandleHolder(const SharedMemoryBufferHandleHolder&) =
      delete;
  SharedMemoryBufferHandleHolder& operator=(
      const SharedMemoryBufferHandleHolder&) = delete;
  ~SharedMemoryBufferHandleHolder() override = default;

  // BufferHandleHolder:
  scoped_refptr<media::VideoFrame> OnFrameReadyInBuffer(
      video_capture::mojom::ReadyFrameInBufferPtr buffer) override {
    const auto& mapping = mapping_->data;
    if (!mapping.IsValid()) {
      return {};
    }

    // The frame info comes from the video capture service, so drop frames that
    // are invalid or don't fit in the buffer.
    auto& frame_info = buffer->frame_info;
    if (!media::VideoFrame::IsValidConfig(
            frame_info->pixel_format, media::VideoFrame::STORAGE_UNOWNED_MEMORY,
            frame_info->coded_size, frame_info->visible_rect,
            frame_info->visible_rect.size()) ||
        mapping.size() <
            media::VideoFrame::AllocationSize(frame_info->pixel_format,
                                              frame_info->coded_size)) {
      return {};
    }

    auto frame = media::VideoFrame::WrapExternalData(
        frame_info->pixel_format, frame_info->coded_size,
        frame_info->visible_rect, frame_info->visible_rect.size(), mapping,
        frame_info->timestamp);
    if (!frame) {
      return {};
    }

    frame->AddDestructionObserver(base::DoNothingWithBoundArgs(mapping_));
    frame->metadata().MergeMetadataFrom(frame_info->metadata);

    return frame;
  }

 private:
  // The held shared memory mapping associated with this object.
  scoped_refptr<base::RefCountedData<base::WritableSharedMemoryMapping>>
      mapping_;
};

// Returns whether `shared_image` can back a video frame described by
// `frame_info`.
bool CanWrapInVideoFrame(const gpu::ClientSharedImage& shared_image,
                         const media::mojom::VideoFrameInfoPtr& frame_info) {
  if (frame_info->pixel_format != media::VideoPixelFormat::PIXEL_FORMAT_NV12 &&
      frame_info->pixel_format != media::VideoPixelFormat::PIXEL_FORMAT_ARGB) {
    LOG(ERROR) << "Unsupported pixel format";
    return false;
  }

  if (frame_info->coded_size != shared_image.size()) {
    LOG(ERROR) << "Different sizes, frame_info="
               << frame_info->coded_size.ToString()
               << " shared_image=" << shared_image.size().ToString();
    return false;
  }

  return true;
}

// Wraps `shared_image` in a video frame described by `frame_info`, whose
// consumers wait on `sync_token` before reading it. Returns the frame if
// wrapping was successful, or an empty refptr otherwise.
scoped_refptr<media::VideoFrame> WrapInVideoFrame(
    scoped_refptr<gpu::ClientSharedImage> shared_image,
    const gpu::SyncToken& sync_token,
    media::VideoFrame::ReleaseMailboxCB release_callback,
    const media::mojom::VideoFrameInfoPtr& frame_info) {
  auto frame = media::VideoFrame::WrapSharedImage(
      frame_info->pixel_format, std::move(shared_image), sync_token,
      std::move(release_callback), frame_info->visible_rect,
      frame_info->visible_rect.size(), frame_info->timestamp);
  if (!frame) {
    LOG(ERROR) << "Failed to create a video frame.";
    return frame;
  }

  frame->metadata().read_lock_fences_enabled = true;
  frame->metadata().MergeMetadataFrom(frame_info->metadata);

  return frame;
}

// -----------------------------------------------------------------------------
// GpuMemoryBufferHandleHolder:

// Defines an implementation for a `BufferHandleHolder` that can extract a video
// frame that is backed by a `kGpuMemoryBuffer` buffer type.
class GpuMemoryBufferHandleHolder : public BufferHandleHolder,
                                    public viz::ContextLostObserver {
 public:
  GpuMemoryBufferHandleHolder(media::mojom::VideoBufferHandlePtr buffer_handle,
                              ui::ContextFactory* context_factory)
      : gpu_memory_buffer_handle_(
            std::move(buffer_handle->get_gpu_memory_buffer_handle())),
        context_factory_(context_factory),
        context_provider_(
            context_factory_->SharedMainThreadRasterContextProvider()) {
    DCHECK(buffer_handle->is_gpu_memory_buffer_handle());
    if (context_provider_) {
      context_provider_->AddObserver(this);
    }
  }

  GpuMemoryBufferHandleHolder(const GpuMemoryBufferHandleHolder&) = delete;
  GpuMemoryBufferHandleHolder& operator=(const GpuMemoryBufferHandleHolder&) =
      delete;

  ~GpuMemoryBufferHandleHolder() override {
    if (!context_provider_) {
      return;
    }

    context_provider_->RemoveObserver(this);

    gpu::SharedImageInterface* shared_image_interface =
        context_provider_->SharedImageInterface();
    DCHECK(shared_image_interface);

    if (!shared_image_) {
      return;
    }
    shared_image_->UpdateDestructionSyncToken(release_sync_token_);
  }

  // BufferHandleHolder:
  scoped_refptr<media::VideoFrame> OnFrameReadyInBuffer(
      video_capture::mojom::ReadyFrameInBufferPtr buffer) override {
    if (!context_provider_) {
      LOG(ERROR) << "GPU context lost.";
      return {};
    }

    const auto& frame_info = buffer->frame_info;
    if (!MaybeCreateSharedImage(frame_info)) {
      LOG(ERROR) << "Failed to initialize GpuMemoryBufferHandleHolder.";
      return {};
    }

    return WrapSharedImageInVideoFrame(frame_info);
  }

  // viz::ContextLostObserver:
  void OnContextLost() override {
    DCHECK(context_provider_);
    context_provider_->RemoveObserver(this);

    // Clear the shared image so that we can recreate the shared image.
    should_create_shared_image_ = true;
    shared_image_.reset();
    release_sync_token_ = gpu::SyncToken();

    context_provider_ =
        context_factory_->SharedMainThreadRasterContextProvider();
    if (context_provider_) {
      context_provider_->AddObserver(this);
    }
  }

  const gfx::GpuMemoryBufferHandle& GetGpuMemoryBufferHandle() const {
    return gpu_memory_buffer_handle_;
  }

 private:
  // Initializes this holder by creating `shared_image_`. This shared image is
  // backed by a GpuMemoryBuffer whose handle is a clone of our
  // `gpu_memory_buffer_handle_`. This operation should only be done the first
  // ever time, or whenever the gpu context is lost. Returns true if shared
  // image is already created or creation is successful. False otherwise.
  bool MaybeCreateSharedImage(
      const media::mojom::VideoFrameInfoPtr& frame_info) {
    DCHECK(context_provider_);

    if (!should_create_shared_image_) {
      return true;
    }

    gpu::SharedImageInterface* shared_image_interface =
        context_provider_->SharedImageInterface();
    DCHECK(shared_image_interface);

    auto format = GetSharedImageFormat();
#if BUILDFLAG(IS_OZONE)
    // If format is not multiplanar it must be used for testing.
    CHECK(format.is_multi_plane() || g_force_use_gpu_memory_buffer_for_test);
    if (format.is_multi_plane()) {
      format.SetPrefersExternalSampler();
    }
#endif

    // A flag that describes which APIs the shared images created for the video
    // frames will be used with. They will be read via the raster interface,
    // sent to the display compositor, and may be used as overlays.
    gpu::SharedImageUsageSet shared_image_usage =
        gpu::SHARED_IMAGE_USAGE_RASTER_READ |
        gpu::SHARED_IMAGE_USAGE_DISPLAY_READ;

    if (shared_image_interface->GetCapabilities()
            .supports_scanout_shared_images) {
      shared_image_usage |= gpu::SHARED_IMAGE_USAGE_SCANOUT;
    }

    // We clone our handle `gpu_memory_buffer_handle_` and use the cloned handle
    // to create the shared image. This way, the lifetime of our
    // `gpu_memory_buffer_handle_` remains tied to the lifetime of this object
    // (i.e. until `OnBufferRetired()` is called).
    gfx::ColorSpace color_space = frame_info->color_space;
    if (!color_space.IsValid()) {
      color_space = format.is_multi_plane() ? gfx::ColorSpace::CreateREC709()
                                            : gfx::ColorSpace::CreateSRGB();
    }
    shared_image_ = shared_image_interface->CreateSharedImage(
        {format, frame_info->coded_size, color_space, shared_image_usage,
         "CameraVideoFrame"},
        gpu_memory_buffer_handle_.Clone());
    CHECK(shared_image_);

    // Since this is the first time we create the `shared_image_`, we need to
    // guarantee that the shared image is created before it is used.
    shared_image_sync_token_ = shared_image_->creation_sync_token();
    shared_image_interface->VerifySyncToken(shared_image_sync_token_);

    should_create_shared_image_ = false;
    return true;
  }

  // Wraps the `shared_image_` in a video frame and returns it
  // if wrapping was successful, or an empty refptr otherwise.
  scoped_refptr<media::VideoFrame> WrapSharedImageInVideoFrame(
      const media::mojom::VideoFrameInfoPtr& frame_info) {
    DCHECK(!should_create_shared_image_);
    CHECK(shared_image_);

    if (!CanWrapInVideoFrame(*shared_image_, frame_info)) {
      return {};
    }

#if !BUILDFLAG(IS_WIN)
    // The camera GpuMemoryBuffer is backed by a DMA-buff, and doesn't use a
    // pre-mapped shared memory region.
    DCHECK(!frame_info->is_premapped);
#endif

    auto frame = WrapInVideoFrame(
        shared_image_, shared_image_sync_token_,
        base::BindOnce(&GpuMemoryBufferHandleHolder::OnMailboxReleased,
                       weak_ptr_factory_.GetWeakPtr()),
        frame_info);
    shared_image_sync_token_.Clear();

    if (!frame) {
      return frame;
    }

    auto format = shared_image_->format();
    // If format is not multiplanar it must be used for testing.
    CHECK(format.is_multi_plane() || g_force_use_gpu_memory_buffer_for_test);

    return frame;
  }

  // Called when the video frame is destroyed.
  void OnMailboxReleased(const gpu::SyncToken& release_sync_token) {
    release_sync_token_ = release_sync_token;
  }

  // The held GPU buffer handle associated with this object.
  gfx::GpuMemoryBufferHandle gpu_memory_buffer_handle_;

  const raw_ptr<ui::ContextFactory> context_factory_;

  scoped_refptr<viz::RasterContextProvider> context_provider_;

  // Contains the shared image of the video frame created from the GPU memory
  // buffer.
  scoped_refptr<gpu::ClientSharedImage> shared_image_;

  // The sync token used when creating a SharedImage. This will be a
  // verified sync token the first time we wrap a video frame around a shared
  // image.
  gpu::SyncToken shared_image_sync_token_;

  // The release sync token of the above `shared_image_`.
  gpu::SyncToken release_sync_token_;

  bool should_create_shared_image_ = true;

  base::WeakPtrFactory<GpuMemoryBufferHandleHolder> weak_ptr_factory_{this};
};

#if BUILDFLAG(IS_MAC)
// -----------------------------------------------------------------------------
// MacGpuMemoryBufferHandleHolder:

// Defines an implementation for a `BufferHandleHolder` that can extract a video
// frame that is backed by an IOSurface on mac. It allows the possibility to map
// the memory and produce a software video frame.
class MacGpuMemoryBufferHandleHolder : public BufferHandleHolder {
 public:
  explicit MacGpuMemoryBufferHandleHolder(
      media::mojom::VideoBufferHandlePtr buffer_handle,
      ui::ContextFactory* context_factory)
      : context_factory_(context_factory),
        gmb_holder_(std::move(buffer_handle), context_factory) {}
  MacGpuMemoryBufferHandleHolder(const MacGpuMemoryBufferHandleHolder&) =
      delete;
  MacGpuMemoryBufferHandleHolder& operator=(
      const MacGpuMemoryBufferHandleHolder&) = delete;
  ~MacGpuMemoryBufferHandleHolder() override = default;

  // BufferHandleHolder:
  scoped_refptr<media::VideoFrame> OnFrameReadyInBuffer(
      video_capture::mojom::ReadyFrameInBufferPtr buffer) override {
    // TODO: This isn't required to be checked every frame and only changes
    // after context loss.
    if (IsGpuRasterizationSupported(context_factory_)) {
      return gmb_holder_.OnFrameReadyInBuffer(std::move(buffer));
    }
    auto frame = media::VideoFrame::WrapUnacceleratedIOSurface(
        gmb_holder_.GetGpuMemoryBufferHandle().Clone(),
        buffer->frame_info->visible_rect,
        buffer->frame_info->visible_rect.size(), buffer->frame_info->timestamp);

    if (!frame) {
      VLOG(0) << "Failed to create a video frame.";
    }
    return frame;
  }

 private:
  const raw_ptr<ui::ContextFactory> context_factory_;

  // A GMB handle holder used to extract and return the video frame when Gpu
  // rasterization is supported.
  GpuMemoryBufferHandleHolder gmb_holder_;
};
#endif

#if BUILDFLAG(IS_WIN)
// -----------------------------------------------------------------------------
// WinGpuMemoryBufferHandleHolder:

// Defines an implementation for a `BufferHandleHolder` that can extract a video
// frame that is backed by a `kGpuMemoryBuffer` buffer type on Win. It allows
// the possibility to map the memory and produce a software video frame.
class WinGpuMemoryBufferHandleHolder : public BufferHandleHolder {
 public:
  explicit WinGpuMemoryBufferHandleHolder(
      base::RepeatingClosure require_mapped_frame_callback,
      media::mojom::VideoBufferHandlePtr buffer_handle,
      ui::ContextFactory* context_factory)
      : context_factory_(context_factory),
        gmb_holder_(std::move(buffer_handle), context_factory),
        sh_mem_holder_(
            gmb_holder_.GetGpuMemoryBufferHandle().dxgi_handle().region()),
        require_mapped_frame_callback_(
            std::move(require_mapped_frame_callback)) {
    CHECK_EQ(gmb_holder_.GetGpuMemoryBufferHandle().type,
             gfx::DXGI_SHARED_HANDLE);
    CHECK(require_mapped_frame_callback_);
  }
  WinGpuMemoryBufferHandleHolder(const WinGpuMemoryBufferHandleHolder&) =
      delete;
  WinGpuMemoryBufferHandleHolder& operator=(
      const WinGpuMemoryBufferHandleHolder&) = delete;
  ~WinGpuMemoryBufferHandleHolder() override = default;

  // BufferHandleHolder:
  scoped_refptr<media::VideoFrame> OnFrameReadyInBuffer(
      video_capture::mojom::ReadyFrameInBufferPtr buffer) override {
    // TODO: This isn't required to be checked every frame and only changes
    // after context loss.
    if (IsGpuRasterizationSupported(context_factory_) &&
        IsD3DSharedImageSupported(context_factory_)) {
      return gmb_holder_.OnFrameReadyInBuffer(std::move(buffer));
    }
    if (buffer->frame_info->is_premapped) {
      return sh_mem_holder_.OnFrameReadyInBuffer(std::move(buffer));
    }
    require_mapped_frame_callback_.Run();
    return {};
  }

 private:
  const raw_ptr<ui::ContextFactory> context_factory_;

  // A GMB handle holder used to extract and return the video frame when both
  // Gpu rasterization and D3dSharedImage are supported.
  GpuMemoryBufferHandleHolder gmb_holder_;

  // A shared memory handle holder used to extract and return the video frame
  // when frame is pre-mapped.
  SharedMemoryBufferHandleHolder sh_mem_holder_;

  // A callback that is used to request pre-mapped frames.
  const base::RepeatingClosure require_mapped_frame_callback_;
};
#endif

// -----------------------------------------------------------------------------
// SharedImageHandleHolder:

// Defines an implementation for a `BufferHandleHolder` that can extract a video
// frame that is backed by a `kSharedImage` buffer type. The shared image is
// exported by the video capture service and imported into this process's GPU
// channel, so the produced frame is rendered without copying any pixels.
class SharedImageHandleHolder : public BufferHandleHolder,
                                public viz::ContextLostObserver {
 public:
  SharedImageHandleHolder(media::mojom::VideoBufferHandlePtr buffer_handle,
                          ui::ContextFactory* context_factory)
      : shared_image_handle_(
            std::move(buffer_handle->get_shared_image_handle())),
        context_factory_(context_factory) {
    DCHECK(shared_image_handle_);
    // `context_factory` is null only in unit tests, in which case frames are
    // dropped.
    context_provider_ =
        context_factory
            ? context_factory->SharedMainThreadRasterContextProvider()
            : nullptr;
    if (context_provider_) {
      context_provider_->AddObserver(this);
    }
  }

  SharedImageHandleHolder(const SharedImageHandleHolder&) = delete;
  SharedImageHandleHolder& operator=(const SharedImageHandleHolder&) = delete;

  ~SharedImageHandleHolder() override {
    if (!context_provider_) {
      return;
    }

    context_provider_->RemoveObserver(this);

    if (!shared_image_) {
      return;
    }
    shared_image_->UpdateDestructionSyncToken(release_sync_token_);
  }

  // BufferHandleHolder:
  scoped_refptr<media::VideoFrame> OnFrameReadyInBuffer(
      video_capture::mojom::ReadyFrameInBufferPtr buffer) override {
    if (!context_provider_) {
      LOG(ERROR) << "No GPU context provider.";
      return {};
    }

    if (!MaybeImportSharedImage()) {
      LOG(ERROR) << "Failed to import the shared image.";
      return {};
    }

    const auto& frame_info = buffer->frame_info;
    if (!CanWrapInVideoFrame(*shared_image_, frame_info)) {
      return {};
    }

    // The shared image is described by the video capture service. Frames are
    // read through the raster interface, so drop them if the shared image
    // can't be read that way or doesn't match the frame's pixel format.
    if (!shared_image_->usage().HasAny(
            gpu::SHARED_IMAGE_USAGE_RASTER_READ |
            gpu::SHARED_IMAGE_USAGE_RASTER_COPY_SOURCE) ||
        media::VideoPixelFormatToSharedImageFormat(frame_info->pixel_format) !=
            shared_image_->format()) {
      LOG(ERROR) << "The shared image can't back the frame.";
      return {};
    }

    gpu::SharedImageInterface* shared_image_interface =
        context_provider_->SharedImageInterface();
    DCHECK(shared_image_interface);

    // The capture service may rewrite the shared image in place between
    // frames. In that case, flag the backing as externally updated before each
    // read and wait on the release sync token of the previous frame. Otherwise
    // wait on the producer's sync token, which this process can verify only if
    // it comes from its own GPU channel.
    gpu::SyncToken acquire_sync_token;
    if (shared_image_handle_->is_rewritten_in_place) {
      acquire_sync_token =
          shared_image_->BackingWasExternallyUpdated(release_sync_token_);
      shared_image_interface->VerifySyncToken(acquire_sync_token);
    } else {
      acquire_sync_token = shared_image_handle_->sync_token;
      if (acquire_sync_token.HasData() &&
          !acquire_sync_token.verified_flush()) {
        if (!shared_image_interface->CanVerifySyncToken(acquire_sync_token)) {
          LOG(ERROR) << "Unverified foreign SyncToken in shared image handle.";
          return {};
        }
        shared_image_interface->VerifySyncToken(acquire_sync_token);
      }
    }

    return WrapInVideoFrame(
        shared_image_, acquire_sync_token,
        base::BindOnce(&SharedImageHandleHolder::OnSharedImageReleased,
                       weak_ptr_factory_.GetWeakPtr(), shared_image_),
        frame_info);
  }

  // viz::ContextLostObserver:
  void OnContextLost() override {
    DCHECK(context_provider_);
    context_provider_->RemoveObserver(this);

    // The import belongs to the lost context's SharedImageInterface, so drop
    // it and re-import from the retained handle set on the next frame. The
    // release sync token belongs to the lost context too, and so do those of
    // the frames still wrapping the dropped import, which must not reach this
    // holder anymore.
    weak_ptr_factory_.InvalidateWeakPtrs();
    shared_image_.reset();
    release_sync_token_ = gpu::SyncToken();
    should_import_shared_image_ = true;

    context_provider_ =
        context_factory_->SharedMainThreadRasterContextProvider();
    if (context_provider_) {
      context_provider_->AddObserver(this);
    }
  }

#if BUILDFLAG(IS_WIN)
  // Returns whether frames can be extracted from the shared image. Painting
  // them requires GPU rasterization, and importing the D3D11 textures the
  // Windows video capture path delivers requires D3D shared image support.
  bool CanUseSharedImage() const {
    if (!context_provider_ || !features::IsUiGpuRasterizationEnabled() ||
        context_provider_->GetGpuFeatureInfo()
                .status_values[gpu::GPU_FEATURE_TYPE_GPU_TILE_RASTERIZATION] !=
            gpu::kGpuFeatureStatusEnabled) {
      return false;
    }
    gpu::SharedImageInterface* shared_image_interface =
        context_provider_->SharedImageInterface();
    return shared_image_interface &&
           shared_image_interface->GetCapabilities().shared_image_d3d;
  }

  const media::mojom::SharedImageBufferHandleSetPtr& GetSharedImageHandle()
      const {
    return shared_image_handle_;
  }
#endif

 private:
  // Imports the shared image exported by the video capture service into this
  // process's GPU channel, unless it is already imported. Returns true if
  // the import succeeded.
  bool MaybeImportSharedImage() {
    DCHECK(context_provider_);

    if (!should_import_shared_image_) {
      return true;
    }

    gpu::SharedImageInterface* shared_image_interface =
        context_provider_->SharedImageInterface();
    if (!shared_image_interface) {
      return false;
    }

    auto exported_shared_image = shared_image_handle_->shared_image.Clone();
    shared_image_ = shared_image_interface->ImportSharedImage(
        std::move(exported_shared_image));
    if (!shared_image_) {
      return false;
    }

    should_import_shared_image_ = false;
    return true;
  }

  // Called when a video frame wrapping `shared_image` is destroyed. While
  // `holder` still uses `shared_image`, it keeps `release_sync_token` to order
  // the next update of the backing after the frame's reads. Otherwise `holder`
  // was destroyed or the GPU context was lost before the frame, so the token
  // orders the destruction of `shared_image` instead.
  static void OnSharedImageReleased(
      base::WeakPtr<SharedImageHandleHolder> holder,
      scoped_refptr<gpu::ClientSharedImage> shared_image,
      const gpu::SyncToken& release_sync_token) {
    if (holder && holder->shared_image_ == shared_image) {
      holder->release_sync_token_ = release_sync_token;
      return;
    }
    shared_image->UpdateDestructionSyncToken(release_sync_token);
  }

  // Retained so the shared image can be re-imported after a GPU context loss.
  const media::mojom::SharedImageBufferHandleSetPtr shared_image_handle_;

  const raw_ptr<ui::ContextFactory> context_factory_;

  scoped_refptr<viz::RasterContextProvider> context_provider_;

  // The imported shared image backing the delivered frames.
  scoped_refptr<gpu::ClientSharedImage> shared_image_;

  // The release sync token of the above `shared_image_`'s last consumer.
  gpu::SyncToken release_sync_token_;

  bool should_import_shared_image_ = true;

  base::WeakPtrFactory<SharedImageHandleHolder> weak_ptr_factory_{this};
};

#if BUILDFLAG(IS_WIN)
// -----------------------------------------------------------------------------
// WinSharedImageHandleHolder:

// Defines an implementation for a `BufferHandleHolder` that can extract a video
// frame that is backed by a `kSharedImage` buffer type on Win. Like
// `WinGpuMemoryBufferHandleHolder`, it allows the possibility to map the memory
// and produce a software video frame.
class WinSharedImageHandleHolder : public BufferHandleHolder {
 public:
  WinSharedImageHandleHolder(
      base::RepeatingClosure require_mapped_frame_callback,
      media::mojom::VideoBufferHandlePtr buffer_handle,
      ui::ContextFactory* context_factory)
      : si_holder_(std::move(buffer_handle), context_factory),
        require_mapped_frame_callback_(
            std::move(require_mapped_frame_callback)) {
    CHECK(require_mapped_frame_callback_);
  }
  WinSharedImageHandleHolder(const WinSharedImageHandleHolder&) = delete;
  WinSharedImageHandleHolder& operator=(const WinSharedImageHandleHolder&) =
      delete;
  ~WinSharedImageHandleHolder() override = default;

  // BufferHandleHolder:
  scoped_refptr<media::VideoFrame> OnFrameReadyInBuffer(
      video_capture::mojom::ReadyFrameInBufferPtr buffer) override {
    if (si_holder_.CanUseSharedImage()) {
      return si_holder_.OnFrameReadyInBuffer(std::move(buffer));
    }
    if (buffer->frame_info->is_premapped) {
      return OnPremappedFrameReadyInBuffer(std::move(buffer));
    }
    require_mapped_frame_callback_.Run();
    return {};
  }

 private:
  // Produces a software video frame from the region the producer pre-maps the
  // frames into, which it delivers in the shared image's DXGI handle.
  scoped_refptr<media::VideoFrame> OnPremappedFrameReadyInBuffer(
      video_capture::mojom::ReadyFrameInBufferPtr buffer) {
    if (!sh_mem_holder_ && !premapped_region_missing_) {
      base::UnsafeSharedMemoryRegion region = GetPremappedRegion();
      if (region.IsValid()) {
        sh_mem_holder_ =
            std::make_unique<SharedMemoryBufferHandleHolder>(region);
      } else {
        LOG(ERROR) << "Pre-mapped frames without a pre-mapped region.";
        premapped_region_missing_ = true;
      }
    }
    if (!sh_mem_holder_) {
      return {};
    }
    return sh_mem_holder_->OnFrameReadyInBuffer(std::move(buffer));
  }

  // Returns the pre-mapped region delivered in the shared image's DXGI handle,
  // or an invalid region if there is none.
  base::UnsafeSharedMemoryRegion GetPremappedRegion() const {
    auto shared_image = gpu::ClientSharedImage::ImportUnowned(
        si_holder_.GetSharedImageHandle()->shared_image.Clone());
    if (shared_image->is_software() ||
        shared_image->GetGpuMemoryBufferType() != gfx::DXGI_SHARED_HANDLE) {
      return {};
    }
    return shared_image->CloneGpuMemoryBufferHandle()
        .dxgi_handle()
        .TakeRegion();
  }

  // A shared image handle holder used to extract and return the video frame
  // when the shared image can be used.
  SharedImageHandleHolder si_holder_;

  // A shared memory handle holder used to extract and return the video frame
  // when frame is pre-mapped. Created along with the first such frame.
  std::unique_ptr<SharedMemoryBufferHandleHolder> sh_mem_holder_;

  // Set when the shared image turns out to have no pre-mapped region. That
  // can't change, so pre-mapped frames are then dropped without looking again.
  bool premapped_region_missing_ = false;

  // A callback that is used to request pre-mapped frames.
  const base::RepeatingClosure require_mapped_frame_callback_;
};
#endif

// -----------------------------------------------------------------------------
// NullBufferHandleHolder:

// Defines an implementation for a `BufferHandleHolder` for unrecognized buffer
// handle types. It drops the frames delivered through its buffer instead of
// crashing, since the browser process must tolerate any handle type produced
// by the video capture service.
class NullBufferHandleHolder : public BufferHandleHolder {
 public:
  NullBufferHandleHolder() = default;
  NullBufferHandleHolder(const NullBufferHandleHolder&) = delete;
  NullBufferHandleHolder& operator=(const NullBufferHandleHolder&) = delete;
  ~NullBufferHandleHolder() override = default;

  // BufferHandleHolder:
  scoped_refptr<media::VideoFrame> OnFrameReadyInBuffer(
      video_capture::mojom::ReadyFrameInBufferPtr buffer) override {
    return {};
  }
};

// Notifies the passed `VideoFrameAccessHandler` that the handler is done using
// the buffer.
void OnFrameGone(
    mojo::SharedRemote<video_capture::mojom::VideoFrameAccessHandler>
        video_frame_access_handler_remote,
    const int buffer_id) {
  video_frame_access_handler_remote->OnFinishedConsumingBuffer(buffer_id);
}

}  // namespace

// -----------------------------------------------------------------------------
// BufferHandleHolder:

BufferHandleHolder::~BufferHandleHolder() = default;

// static
std::unique_ptr<BufferHandleHolder> BufferHandleHolder::Create(
    media::mojom::VideoBufferHandlePtr buffer_handle,
    ui::ContextFactory* context_factory,
    base::RepeatingClosure require_mapped_frame_callback) {
  if (buffer_handle->is_unsafe_shmem_region()) {
    return std::make_unique<SharedMemoryBufferHandleHolder>(
        std::move(buffer_handle));
  }

  if (buffer_handle->is_shared_image_handle()) {
#if BUILDFLAG(IS_WIN)
    return std::make_unique<WinSharedImageHandleHolder>(
        std::move(require_mapped_frame_callback), std::move(buffer_handle),
        context_factory);
#else
    return std::make_unique<SharedImageHandleHolder>(std::move(buffer_handle),
                                                     context_factory);
#endif
  }

  if (buffer_handle->is_gpu_memory_buffer_handle()) {
#if BUILDFLAG(IS_MAC)
    return std::make_unique<MacGpuMemoryBufferHandleHolder>(
        std::move(buffer_handle), context_factory);
#elif BUILDFLAG(IS_WIN)
    return std::make_unique<WinGpuMemoryBufferHandleHolder>(
        std::move(require_mapped_frame_callback), std::move(buffer_handle),
        context_factory);
#else
    return std::make_unique<GpuMemoryBufferHandleHolder>(
        std::move(buffer_handle), context_factory);
#endif
  }

  // Unrecognized handle types (e.g. read-only shared memory) are tolerated by
  // dropping their frames, since the browser process must never CHECK on a
  // handle type produced by the video capture service.
  LOG(ERROR) << "Unexpected VideoBufferHandle type; dropping frames.";
  return std::make_unique<NullBufferHandleHolder>();
}

// -----------------------------------------------------------------------------
// CameraVideoFrameHandler:

CameraVideoFrameHandler::CameraVideoFrameHandler(
    ui::ContextFactory* context_factory,
    mojo::Remote<video_capture::mojom::VideoSource> camera_video_source,
    const media::VideoCaptureFormat& capture_format,
    const std::string& device_id)
    : context_factory_(context_factory),
      camera_video_source_remote_(std::move(camera_video_source)) {
  CHECK(camera_video_source_remote_);

  camera_video_source_remote_.set_disconnect_handler(
      base::BindOnce(&CameraVideoFrameHandler::OnFatalErrorOrDisconnection,
                     base::Unretained(this)));

  media::VideoCaptureParams capture_params;
  capture_params.requested_format = capture_format;
#if BUILDFLAG(IS_CHROMEOS)
  AdjustParamsForCurrentConfig(&capture_params);
#elif BUILDFLAG(IS_WIN)
  AdjustWinParamsForCurrentConfig(&capture_params, context_factory_);
#elif BUILDFLAG(IS_MAC)
  AdjustMacParamsForCurrentConfig(&capture_params, device_id);
#endif

  camera_video_source_remote_->CreatePushSubscription(
      video_frame_handler_receiver_.BindNewPipeAndPassRemote(), capture_params,
      // The Camera app, or some other camera capture operation may already be
      // running with certain settings. We don't want to reopen the camera
      // device with our settings, since our requirements are usually low in
      // terms of frame rate and size. So we'll use whatever settings available
      // if any.
      /*force_reopen_with_new_settings=*/false,
      camera_video_stream_subsciption_remote_.BindNewPipeAndPassReceiver(),
      base::BindOnce(&CameraVideoFrameHandler::OnSubscriptionCreationResult,
                     weak_ptr_factory_.GetWeakPtr()));
}

CameraVideoFrameHandler::~CameraVideoFrameHandler() = default;

void CameraVideoFrameHandler::StartHandlingFrames(Delegate* delegate) {
  CHECK(delegate);
  CHECK(camera_video_stream_subsciption_remote_);
  delegate_ = delegate;
  active_ = true;
  camera_video_stream_subsciption_remote_->Activate();
}

void CameraVideoFrameHandler::Close(base::OnceClosure close_complete_callback) {
  active_ = false;
  // `delegate_` might be freed any time after this point, so nullify it to
  // reflect that.
  delegate_ = nullptr;

  // Since the destruction of `this` is postponed till `close_complete_callback`
  // is invoked, there is a chance where `this` might outlive
  // `context_factory_`. This is why we need to reset it.
  buffer_map_.clear();
  context_factory_ = nullptr;

  camera_video_stream_subsciption_remote_->Close(
      std::move(close_complete_callback));
}

void CameraVideoFrameHandler::OnCaptureConfigurationChanged() {}

void CameraVideoFrameHandler::OnNewBuffer(
    int buffer_id,
    media::mojom::VideoBufferHandlePtr buffer_handle) {
  if (!active_) {
    return;
  }

  const auto pair = buffer_map_.emplace(
      buffer_id,
      BufferHandleHolder::Create(
          std::move(buffer_handle), context_factory_.get(),
          base::BindRepeating(&CameraVideoFrameHandler::RequireMappedFrame,
                              base::Unretained(this))));
  DCHECK(pair.second);
}

void CameraVideoFrameHandler::OnFrameAccessHandlerReady(
    mojo::PendingRemote<video_capture::mojom::VideoFrameAccessHandler>
        pending_frame_access_handler) {
  video_frame_access_handler_remote_.Bind(
      std::move(pending_frame_access_handler),
      base::SequencedTaskRunner::GetCurrentDefault());
}

void CameraVideoFrameHandler::OnFrameReadyInBuffer(
    video_capture::mojom::ReadyFrameInBufferPtr buffer) {
  CHECK(video_frame_access_handler_remote_);

  const int buffer_id = buffer->buffer_id;

  if (!active_) {
    video_frame_access_handler_remote_->OnFinishedConsumingBuffer(buffer_id);
    return;
  }
  // `delegate_` should still exist if the handler is active.
  CHECK(delegate_);

  const auto& iter = buffer_map_.find(buffer_id);
  CHECK(iter != buffer_map_.end());

  const auto& buffer_handle_holder = iter->second;
  scoped_refptr<media::VideoFrame> frame =
      buffer_handle_holder->OnFrameReadyInBuffer(std::move(buffer));
  if (!frame) {
    video_frame_access_handler_remote_->OnFinishedConsumingBuffer(buffer_id);
    return;
  }

  frame->AddDestructionObserver(base::BindOnce(
      &OnFrameGone, video_frame_access_handler_remote_, buffer_id));

  delegate_->OnCameraVideoFrame(std::move(frame));
}

void CameraVideoFrameHandler::OnBufferRetired(int buffer_id) {
  DCHECK(buffer_map_.contains(buffer_id) || !active_);
  buffer_map_.erase(buffer_id);
}

void CameraVideoFrameHandler::OnError(media::VideoCaptureError error) {
  LOG(ERROR) << "Recieved error: " << static_cast<int>(error);
  if (delegate_) {
    delegate_->OnError(error);
  }
#if BUILDFLAG(IS_CHROMEOS)
  if (IsFatalError(error)) {
    OnFatalErrorOrDisconnection();
  }
#endif
}

void CameraVideoFrameHandler::OnFrameDropped(
    media::VideoCaptureFrameDropReason reason) {
  DLOG(ERROR) << "A camera video frame was dropped due to: "
              << static_cast<int>(reason);
}

void CameraVideoFrameHandler::OnNewCaptureVersion(
    const media::CaptureVersion& capture_version) {}

void CameraVideoFrameHandler::OnFrameWithEmptyRegionCapture() {}

void CameraVideoFrameHandler::OnLog(const std::string& message) {
  DVLOG(1) << message;
}

void CameraVideoFrameHandler::OnStarted() {}

void CameraVideoFrameHandler::OnStartedUsingGpuDecode() {}

void CameraVideoFrameHandler::OnStopped() {}

// static
void CameraVideoFrameHandler::SetForceUseGpuMemoryBufferForTest(bool value) {
  g_force_use_gpu_memory_buffer_for_test = value;
}

void CameraVideoFrameHandler::OnSubscriptionCreationResult(
    video_capture::mojom::CreatePushSubscriptionResultCodePtr result_code,
    const media::VideoCaptureParams& actual_params) {
  if (result_code->is_error_code()) {
    LOG(ERROR) << "Error in creating push subscription: "
               << static_cast<int>(result_code->get_error_code());
    OnError(result_code->get_error_code());
  } else {
    actual_params_.emplace(actual_params);
  }
}

void CameraVideoFrameHandler::OnVideoFrameGone(int buffer_id) {
  CHECK(video_frame_access_handler_remote_);
  video_frame_access_handler_remote_->OnFinishedConsumingBuffer(buffer_id);
}

void CameraVideoFrameHandler::OnFatalErrorOrDisconnection() {
  active_ = false;
  buffer_map_.clear();
  weak_ptr_factory_.InvalidateWeakPtrs();
  video_frame_handler_receiver_.reset();
  camera_video_source_remote_.reset();

  // There is a chance where resetting `camera_video_stream_subsciption_remote_`
  // causes the deletion of `this`. That is the reason why we need to use a weak
  // pointer, as to avoid unexpected behaviour.
  // For more info check `Close()` function.
  auto weak_ptr = weak_ptr_factory_.GetWeakPtr();
  camera_video_stream_subsciption_remote_.reset();
  if (!weak_ptr) {
    return;
  }

  if (delegate_) {
    delegate_->OnFatalErrorOrDisconnection();
    // Caution as the delegate may choose to delete `this` after the above call.
  }
}

void CameraVideoFrameHandler::RequireMappedFrame() {
#if BUILDFLAG(IS_WIN)
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (camera_video_stream_subsciption_remote_.is_bound()) {
    media::VideoCaptureFeedback feedback;
    feedback.require_mapped_frame = true;
    camera_video_stream_subsciption_remote_->ProcessFeedback(feedback);
  }
#endif
}

}  // namespace capture_mode
