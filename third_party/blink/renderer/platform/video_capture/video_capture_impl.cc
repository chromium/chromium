// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Notes about usage of this object by VideoCaptureImplManager.
//
// VideoCaptureImplManager access this object by using a Unretained()
// binding and tasks on the IO thread. It is then important that
// VideoCaptureImpl never post task to itself. All operations must be
// synchronous.

#include "third_party/blink/renderer/platform/video_capture/video_capture_impl.h"

#include <GLES2/gl2extchromium.h>
#include <stddef.h>

#include <algorithm>
#include <memory>
#include <utility>

#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_span.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/checked_math.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/token.h"
#include "build/build_config.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "gpu/command_buffer/client/shared_image_interface.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "media/base/limits.h"
#include "media/base/video_frame.h"
#include "media/capture/mojom/video_capture_buffer.mojom-blink.h"
#include "media/capture/mojom/video_capture_types.mojom-blink.h"
#include "media/capture/video_capture_types.h"
#include "media/video/gpu_video_accelerator_factories.h"
#include "third_party/blink/public/common/thread_safe_browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/thread_safe_ref_counted.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

#if BUILDFLAG(IS_MAC)
#include "ui/gfx/mac/io_surface.h"
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN)
#include "gpu/command_buffer/common/shared_image_capabilities.h"
#endif  // BUILDFLAG(IS_WIN)

namespace blink {

constexpr int kMaxFirstFrameLogs = 5;

using VideoFrameBufferHandleType = media::mojom::blink::VideoBufferHandle::Tag;

// A collection of all types of handles that we use to reference a camera buffer
// backed with GpuMemoryBufferHandle.
struct GpuMemoryBufferResources {
  explicit GpuMemoryBufferResources(gfx::GpuMemoryBufferHandle handle)
      : gpu_memory_buffer_handle(std::move(handle)) {}
  // Stores the GpuMemoryBufferHandle when a new buffer is first registered.
  // |gpu_memory_buffer_handle| is converted to |shared_image| below when
  // the camera frame is ready for the first time.
  gfx::GpuMemoryBufferHandle gpu_memory_buffer_handle;
  scoped_refptr<gpu::ClientSharedImage> shared_image;
  // The release sync token for |shared_images|.
  gpu::SyncToken release_sync_token;
};

struct VideoCaptureImpl::BufferContext
    : public ThreadSafeRefCounted<BufferContext> {
 public:
  BufferContext(media::mojom::blink::VideoBufferHandlePtr buffer_handle,
                scoped_refptr<base::SequencedTaskRunner> media_task_runner)
      : buffer_type_(buffer_handle->which()),
        media_task_runner_(media_task_runner) {
    switch (buffer_type_) {
      case VideoFrameBufferHandleType::kUnsafeShmemRegion:
        InitializeFromUnsafeShmemRegion(
            std::move(buffer_handle->get_unsafe_shmem_region()));
        break;
      case VideoFrameBufferHandleType::kReadOnlyShmemRegion:
        InitializeFromReadOnlyShmemRegion(
            std::move(buffer_handle->get_read_only_shmem_region()));
        break;
      case VideoFrameBufferHandleType::kSharedImageHandle:
        InitializeFromSharedImage(
            std::move(buffer_handle->get_shared_image_handle()));
        break;
      case VideoFrameBufferHandleType::kGpuMemoryBufferHandle:
#if !BUILDFLAG(IS_APPLE) && !BUILDFLAG(IS_WIN)
        // On macOS, an IOSurfaces passed as a GpuMemoryBufferHandle can be
        // used by both hardware and software paths.
        // https://crbug.com/1125879
        // On Windows, GMBs might be passed by the capture process even if
        // the acceleration disabled during the capture.
        CHECK(media_task_runner_);
#endif
        InitializeFromGpuMemoryBufferHandle(
            std::move(buffer_handle->get_gpu_memory_buffer_handle()));
        break;
    }
  }
  BufferContext(const BufferContext&) = delete;
  BufferContext& operator=(const BufferContext&) = delete;

  VideoFrameBufferHandleType buffer_type() const { return buffer_type_; }
  base::span<const uint8_t> data() const { return data_; }
  const base::ReadOnlySharedMemoryRegion* read_only_shmem_region() const {
    return &read_only_shmem_region_;
  }
  const scoped_refptr<gpu::ClientSharedImage>& shared_image() const {
    return shared_image_;
  }
  const gpu::SyncToken& shared_image_sync_token() const {
    return shared_image_sync_token_;
  }

  bool is_rewritten_in_place() const { return is_rewritten_in_place_; }
  media::GpuVideoAcceleratorFactories* gpu_factories() const {
    return gpu_factories_;
  }
  void SetGpuFactories(media::GpuVideoAcceleratorFactories* gpu_factories) {
    gpu_factories_ = gpu_factories;
  }
  GpuMemoryBufferResources* gmb_resources() const {
    return gmb_resources_.get();
  }

  gfx::GpuMemoryBufferHandle CloneGpuMemoryBufferHandle() {
    return gmb_resources_->gpu_memory_buffer_handle.Clone();
  }

  static void SharedImageReleased(scoped_refptr<BufferContext> buffer_context,
                                  const gpu::SyncToken& release_sync_token) {
    if (!buffer_context->media_task_runner_->RunsTasksInCurrentSequence()) {
      buffer_context->media_task_runner_->PostTask(
          FROM_HERE, base::BindOnce(&BufferContext::SharedImageReleased,
                                    buffer_context, release_sync_token));
      return;
    }
    buffer_context->gmb_resources_->release_sync_token = release_sync_token;
  }

  static void DestroyTextureOnMediaThread(
      media::GpuVideoAcceleratorFactories* gpu_factories,
      scoped_refptr<gpu::ClientSharedImage> shared_image,
      gpu::SyncToken release_sync_token) {
    // Note that instead of directly destroying shared image with
    // SharedImageInterface::DestroySharedImage(), we now use
    // UpdateDestructionSyncToken(). This is a requirement for all VideoFrame
    // clients using MappableSI.
    // This change is also part of a broader effort to automate shared image
    // management. Eventually, ::DestroySharedImage() will be deprecated,
    // but that work is still in progress.
    if (shared_image) {
      shared_image->UpdateDestructionSyncToken(std::move(release_sync_token));
    }
  }

  // Public because it may be called after initialization when GPU process
  // dies on Windows to wrap premapped GMBs. Note that this is only called when
  // GPU process dies,i.e., software fallback path. BufferContext premapping
  // is not used for GPU accelerated path and is done internally by Mappable
  // shared image.
  void InitializeFromUnsafeShmemRegion(base::UnsafeSharedMemoryRegion region) {
    // Reset |shared_image_| just to ensure that there is no existing Mappable
    // shared image with a premapped region alive.
    shared_image_.reset();
    DCHECK(region.IsValid());
    backup_mapping_ = region.Map();
    DCHECK(backup_mapping_.IsValid());
    data_ = backup_mapping_.GetMemoryAsSpan<uint8_t>();
  }

  // Maps the region delivered inside the shared image's buffer handle;
  void InitializeFromPremappedRegion(
      base::UnsafeSharedMemoryRegion premapped_region) {
    InitializeFromUnsafeShmemRegion(std::move(premapped_region));
  }

  // Only restores the unowned |shared_image_|, which is the IO thread's. The
  // owning import is media-thread confined and is retaken there instead.
  void ReimportSharedImage() {
    DCHECK(!shared_image_);
    auto shared_image_handle = shared_image_handle_.Clone();
    shared_image_ = gpu::ClientSharedImage::ImportUnowned(
        std::move(shared_image_handle->shared_image));
  }

  void ResetPreMapping() {
    // If it's already mapped previously, then reset the mapping.
    if (backup_mapping_.IsValid() || data_.data()) {
      backup_mapping_ = base::WritableSharedMemoryMapping();
      data_ = {};
    }
  }

  // The sync token the previous consumer of this slot released it with. Used
  // to order the next frame's update against that release; see
  // VideoCaptureImpl::BindSharedImageOnMediaTaskRunner().
  const gpu::SyncToken& shared_image_release_sync_token() const {
    return shared_image_release_sync_token_;
  }

  // Returns the reference used to back VideoFrames, importing it on first use.
  //
  // This is an *owning* import, unlike |shared_image_|: the capture process
  // destroys a slot's shared image as soon as the buffer pool evicts it, which
  // it may do before this process is told to retire the buffer. An owning
  // import takes a service-side reference, so the backing outlives the
  // capturer's copy and this process's pending GPU work on it. Confined to
  // |media_task_runner_|, which is where a SharedImageInterface may be used.
  scoped_refptr<gpu::ClientSharedImage> GetOrImportOwnedSharedImage(
      gpu::SharedImageInterface* sii) {
    CHECK(media_task_runner_->RunsTasksInCurrentSequence());
    if (!owned_shared_image_) {
      auto shared_image_handle = shared_image_handle_.Clone();
      owned_shared_image_ =
          sii->ImportSharedImage(std::move(shared_image_handle->shared_image));
    }
    return owned_shared_image_;
  }

  // Drops the owning import so the next GetOrImportOwnedSharedImage() re-takes
  // one. Called when the GPU context changed: the old import belongs to a
  // SharedImageInterface that is gone, so there is no destruction sync token
  // worth preserving.
  void ResetOwnedSharedImage() {
    CHECK(media_task_runner_->RunsTasksInCurrentSequence());
    owned_shared_image_.reset();
  }

  static void SharedImageSlotReleased(
      scoped_refptr<BufferContext> buffer_context,
      const gpu::SyncToken& release_sync_token) {
    if (!buffer_context->media_task_runner_) {
      return;
    }
    if (!buffer_context->media_task_runner_->RunsTasksInCurrentSequence()) {
      buffer_context->media_task_runner_->PostTask(
          FROM_HERE, base::BindOnce(&BufferContext::SharedImageSlotReleased,
                                    buffer_context, release_sync_token));
      return;
    }
    buffer_context->shared_image_release_sync_token_ = release_sync_token;
  }

 private:
  void InitializeFromReadOnlyShmemRegion(
      base::ReadOnlySharedMemoryRegion region) {
    DCHECK(region.IsValid());
    read_only_mapping_ = region.Map();
    DCHECK(read_only_mapping_.IsValid());
    data_ = read_only_mapping_.GetMemoryAsSpan<uint8_t>();
    read_only_shmem_region_ = std::move(region);
  }

  void InitializeFromSharedImage(
      media::mojom::blink::SharedImageBufferHandleSetPtr shared_image_handle) {
    is_rewritten_in_place_ = shared_image_handle->is_rewritten_in_place;
    // Retain the handle set so the shared image can be re-imported after the
    // software fallback reset it (see ReimportSharedImage()). The clone is
    // kept before the shared image field is moved out below.
    shared_image_handle_ = shared_image_handle.Clone();
    shared_image_ = gpu::ClientSharedImage::ImportUnowned(
        std::move(shared_image_handle->shared_image));
    shared_image_sync_token_ = shared_image_handle->sync_token;
  }

  void InitializeFromGpuMemoryBufferHandle(
      gfx::GpuMemoryBufferHandle gpu_memory_buffer_handle) {
    gmb_resources_ = std::make_unique<GpuMemoryBufferResources>(
        std::move(gpu_memory_buffer_handle));
  }

  friend class ThreadSafeRefCounted<BufferContext>;
  virtual ~BufferContext() {
    // Release the owning import, ordered after this process finished reading
    // the slot, so the service keeps the backing alive until then.
    if (owned_shared_image_) {
      media_task_runner_->PostTask(
          FROM_HERE,
          base::BindOnce(&BufferContext::DestroyTextureOnMediaThread,
                         gpu_factories_, std::move(owned_shared_image_),
                         shared_image_release_sync_token_));
    }
    if (!gmb_resources_)
      return;
    if (!gmb_resources_->shared_image) {
      return;
    }
    media_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&BufferContext::DestroyTextureOnMediaThread,
                       gpu_factories_, std::move(gmb_resources_->shared_image),
                       gmb_resources_->release_sync_token));
  }

  VideoFrameBufferHandleType buffer_type_;

  // Only valid for |buffer_type_ == SHARED_BUFFER_HANDLE|.
  base::WritableSharedMemoryMapping writable_mapping_;

  // Only valid for |buffer_type_ == READ_ONLY_SHMEM_REGION|.
  base::ReadOnlySharedMemoryRegion read_only_shmem_region_;
  base::ReadOnlySharedMemoryMapping read_only_mapping_;

  // Only valid for |buffer_type == GPU_MEMORY_BUFFER_HANDLE|
  // if on windows, gpu_factories are unavailable, and
  // GMB comes premapped from the capturer.
  base::WritableSharedMemoryMapping backup_mapping_;

  // Only valid for |buffer_type_ == SHARED_IMAGE_HANDLE|: retained so the
  // shared image can be re-imported after the software fallback reset it when
  // the GPU connection is re-established. The premapped region (Windows) rides
  // inside the retained shared image's buffer handle.
  media::mojom::blink::SharedImageBufferHandleSetPtr shared_image_handle_;

  // Only valid for |buffer_type_ == SHARED_IMAGE_HANDLE|. Set when the
  // producer reuses this buffer's shared image across frames and overwrites
  // its pixels, so the backing has to be flagged as updated before each read.
  bool is_rewritten_in_place_ = false;

  // This points into one of the above mappings, which hold the mapping open for
  // the lifetime of this object.
  base::raw_span<const uint8_t> data_;

  // Only valid for |buffer_type_ == SHARED_IMAGE_HANDLE|. Unowned, and only
  // touched on the IO thread: it serves the slot's metadata and, when there is
  // no GPU connection, the premapped region. VideoFrames are backed by
  // |owned_shared_image_| instead.
  scoped_refptr<gpu::ClientSharedImage> shared_image_;
  gpu::SyncToken shared_image_sync_token_;
  // Only valid for |buffer_type_ == SHARED_IMAGE_HANDLE|, and only touched on
  // |media_task_runner_|. See GetOrImportOwnedSharedImage().
  scoped_refptr<gpu::ClientSharedImage> owned_shared_image_;
  // Release token of the slot's previous consumer. Only written on
  // |media_task_runner_|. The destructor reads it from whichever sequence
  // drops the last reference, which is safe because a pending
  // SharedImageSlotReleased() holds a reference of its own, so the destructor
  // cannot run while a write is still outstanding.
  gpu::SyncToken shared_image_release_sync_token_;

  // The following is for |buffer_type == GPU_MEMORY_BUFFER_HANDLE|.

  // Uses to create SharedImage from |gpu_memory_buffer_|.
  raw_ptr<media::GpuVideoAcceleratorFactories> gpu_factories_ = nullptr;
  // The task runner that |gpu_factories_| runs on.
  const scoped_refptr<base::SequencedTaskRunner> media_task_runner_;

  std::unique_ptr<GpuMemoryBufferResources> gmb_resources_;
};

// Holds data needed to convert `ready_buffer` to a media::VideoFrame.
struct VideoCaptureImpl::VideoFrameInitData {
  media::mojom::blink::ReadyBufferPtr ready_buffer;
  scoped_refptr<BufferContext> buffer_context;
  bool is_webgpu_compatible = false;
  scoped_refptr<media::VideoFrame> frame;
};

bool VideoCaptureImpl::ProcessBuffer(
    media::mojom::blink::ReadyBufferPtr ready_buffer) {
  const auto iter = client_buffers_.find(ready_buffer->buffer_id);
  CHECK(iter != client_buffers_.end());
  scoped_refptr<BufferContext> buffer_context = iter->second;

  auto reference_time = *ready_buffer->info->metadata.reference_time;
  VideoFrameInitData video_frame_init_data = {
      .ready_buffer = std::move(ready_buffer),
      .buffer_context = buffer_context};

  switch (buffer_context->buffer_type()) {
    case VideoFrameBufferHandleType::kUnsafeShmemRegion:
      // The frame is backed by a writable (unsafe) shared memory handle, but as
      // it is not sent cross-process the region does not need to be attached to
      // the frame. See also the case for kReadOnlyShmemRegion.
      if (video_frame_init_data.ready_buffer->info->strides) {
        CHECK(IsYuvPlanar(
                  video_frame_init_data.ready_buffer->info->pixel_format) &&
              (media::VideoFrame::NumPlanes(
                   video_frame_init_data.ready_buffer->info->pixel_format) ==
               3) &&
              IsOpaque(video_frame_init_data.ready_buffer->info->pixel_format))
            << "Currently, only YUV formats support custom strides.";
        const auto pixel_format =
            video_frame_init_data.ready_buffer->info->pixel_format;
        const auto coded_width =
            video_frame_init_data.ready_buffer->info->coded_size.width();
        const auto& strides =
            video_frame_init_data.ready_buffer->info->strides->stride_by_plane;
        CHECK_GE(static_cast<size_t>(strides[0]),
                 media::VideoFrame::RowBytes(media::VideoFrame::Plane::kY,
                                             pixel_format, coded_width));
        CHECK_GE(static_cast<size_t>(strides[1]),
                 media::VideoFrame::RowBytes(media::VideoFrame::Plane::kU,
                                             pixel_format, coded_width));
        CHECK_GE(static_cast<size_t>(strides[2]),
                 media::VideoFrame::RowBytes(media::VideoFrame::Plane::kV,
                                             pixel_format, coded_width));
        const size_t y_size =
            base::CheckMul(
                media::VideoFrame::Rows(
                    media::VideoFrame::Plane::kY,
                    video_frame_init_data.ready_buffer->info->pixel_format,
                    video_frame_init_data.ready_buffer->info->coded_size
                        .height()),
                video_frame_init_data.ready_buffer->info->strides
                    ->stride_by_plane[0])
                .ValueOrDie<size_t>();
        const size_t u_size =
            base::CheckMul(
                media::VideoFrame::Rows(
                    media::VideoFrame::Plane::kU,
                    video_frame_init_data.ready_buffer->info->pixel_format,
                    video_frame_init_data.ready_buffer->info->coded_size
                        .height()),
                video_frame_init_data.ready_buffer->info->strides
                    ->stride_by_plane[1])
                .ValueOrDie<size_t>();
        base::span<const uint8_t> data = buffer_context->data();
        auto [y_data, uv_data] = data.split_at(y_size);
        auto [u_data, v_data] = uv_data.split_at(u_size);
        const size_t v_size =
            base::CheckMul(
                media::VideoFrame::Rows(
                    media::VideoFrame::Plane::kV,
                    video_frame_init_data.ready_buffer->info->pixel_format,
                    video_frame_init_data.ready_buffer->info->coded_size
                        .height()),
                video_frame_init_data.ready_buffer->info->strides
                    ->stride_by_plane[2])
                .ValueOrDie<size_t>();
        CHECK_GE(v_data.size(), v_size);
        video_frame_init_data.frame = media::VideoFrame::WrapExternalYuvData(
            video_frame_init_data.ready_buffer->info->pixel_format,
            gfx::Size(video_frame_init_data.ready_buffer->info->coded_size),
            gfx::Rect(video_frame_init_data.ready_buffer->info->visible_rect),
            video_frame_init_data.ready_buffer->info->visible_rect.size(),
            video_frame_init_data.ready_buffer->info->strides
                ->stride_by_plane[0],
            video_frame_init_data.ready_buffer->info->strides
                ->stride_by_plane[1],
            video_frame_init_data.ready_buffer->info->strides
                ->stride_by_plane[2],
            y_data, u_data, v_data,
            video_frame_init_data.ready_buffer->info->timestamp);
      } else {
        video_frame_init_data.frame = media::VideoFrame::WrapExternalData(
            video_frame_init_data.ready_buffer->info->pixel_format,
            gfx::Size(video_frame_init_data.ready_buffer->info->coded_size),
            gfx::Rect(video_frame_init_data.ready_buffer->info->visible_rect),
            video_frame_init_data.ready_buffer->info->visible_rect.size(),
            buffer_context->data(),
            video_frame_init_data.ready_buffer->info->timestamp);
      }
      break;
    case VideoFrameBufferHandleType::kReadOnlyShmemRegion: {
      // As with the kSharedBufferHandle type, it is sufficient to just wrap
      // the data without attaching the shared region to the frame.
      scoped_refptr<media::VideoFrame> frame =
          media::VideoFrame::WrapExternalData(
              video_frame_init_data.ready_buffer->info->pixel_format,
              gfx::Size(video_frame_init_data.ready_buffer->info->coded_size),
              gfx::Rect(video_frame_init_data.ready_buffer->info->visible_rect),
              video_frame_init_data.ready_buffer->info->visible_rect.size(),
              buffer_context->data(),
              video_frame_init_data.ready_buffer->info->timestamp);
      frame->BackWithSharedMemory(buffer_context->read_only_shmem_region());
      video_frame_init_data.frame = frame;
      break;
    }
    case VideoFrameBufferHandleType::kSharedImageHandle: {
#if BUILDFLAG(IS_WIN)
      if (!gpu_factories_ || !media_task_runner_ ||
          mappable_buffers_not_supported_) {
        if (video_frame_init_data.ready_buffer->info->is_premapped &&
            !buffer_context->data().data()) {
          if (buffer_context->shared_image()->GetGpuMemoryBufferType() ==
              gfx::EMPTY_BUFFER) {
            DLOG(ERROR) << "Premapped frame on a shared image with no buffer "
                           "handle; cannot wrap it.";
            return false;
          }
          auto gmb_handle =
              buffer_context->shared_image()->CloneGpuMemoryBufferHandle();
          buffer_context->InitializeFromPremappedRegion(
              std::move(gmb_handle).dxgi_handle().TakeRegion());
          DCHECK(buffer_context->data().data());
        }
        RequirePremappedFrames();
        if (!video_frame_init_data.ready_buffer->info->is_premapped ||
            !buffer_context->data().data()) {
          return false;
        }

        scoped_refptr<media::VideoFrame> frame =
            media::VideoFrame::WrapExternalData(
                video_frame_init_data.ready_buffer->info->pixel_format,
                gfx::Size(video_frame_init_data.ready_buffer->info->coded_size),
                gfx::Rect(
                    video_frame_init_data.ready_buffer->info->visible_rect),
                video_frame_init_data.ready_buffer->info->visible_rect.size(),
                buffer_context->data(),
                video_frame_init_data.ready_buffer->info->timestamp);
        if (!frame) {
          return false;
        }
        video_frame_init_data.frame = frame;
        break;
      }
      // The software fallback above resets the shared image; re-import it now
      // that the GPU connection is back.
      if (!buffer_context->shared_image()) {
        buffer_context->ReimportSharedImage();
      }
#endif
      CHECK(buffer_context->shared_image());
      if (buffer_context->shared_image()->size() !=
          gfx::Size(video_frame_init_data.ready_buffer->info->coded_size)) {
        DLOG(ERROR) << "SharedImage size does not match coded_size";
        return false;
      }
      // Only the D3D11 shared image capture path sets `is_rewritten_in_place`
      // to true for now.
      if (!buffer_context->is_rewritten_in_place()) {
        video_frame_init_data.frame = media::VideoFrame::WrapSharedImage(
            video_frame_init_data.ready_buffer->info->pixel_format,
            buffer_context->shared_image(),
            buffer_context->shared_image_sync_token(),
            media::VideoFrame::ReleaseMailboxCB(),
            gfx::Rect(video_frame_init_data.ready_buffer->info->visible_rect),
            video_frame_init_data.ready_buffer->info->natural_size,
            video_frame_init_data.ready_buffer->info->timestamp);
        break;
      }
      // Reset premapping in |buffer_context| to prevent concurrent mappings
      // that can occur when the GPU connection is lost and re-established.
      buffer_context->ResetPreMapping();
      CHECK(gpu_factories_);
      CHECK(media_task_runner_);
      media_task_runner_->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](media::GpuVideoAcceleratorFactories* gpu_factories,
                 VideoFrameInitData video_frame_init_data,
                 base::OnceCallback<void(VideoFrameInitData)>
                     on_frame_ready_callback,
                 base::OnceCallback<void()> on_gpu_context_lost) {
                if (!VideoCaptureImpl::BindSharedImageOnMediaTaskRunner(
                        gpu_factories, video_frame_init_data)) {
                  // Bind failed.
                  std::move(on_gpu_context_lost).Run();
                  video_frame_init_data.frame = nullptr;
                }
                std::move(on_frame_ready_callback)
                    .Run(std::move(video_frame_init_data));
              },
              gpu_factories_, std::move(video_frame_init_data),
              base::BindPostTaskToCurrentDefault(
                  base::BindOnce(&VideoCaptureImpl::OnVideoFrameReady,
                                 weak_factory_.GetWeakPtr(), reference_time)),
              base::BindPostTask(
                  main_task_runner_,
                  base::BindOnce(&VideoCaptureImpl::OnGpuContextLost,
                                 weak_factory_.GetWeakPtr()))));
      return true;
    }
    case VideoFrameBufferHandleType::kGpuMemoryBufferHandle: {
#if BUILDFLAG(IS_APPLE)
      // On macOS, an IOSurfaces passed as a GpuMemoryBufferHandle can be
      // used by both hardware and software paths.
      // https://crbug.com/1125879
      if (!gpu_factories_ || !media_task_runner_) {
        video_frame_init_data.frame =
            media::VideoFrame::WrapUnacceleratedIOSurface(
                buffer_context->CloneGpuMemoryBufferHandle(),
                gfx::Rect(
                    video_frame_init_data.ready_buffer->info->visible_rect),
                video_frame_init_data.ready_buffer->info->visible_rect.size(),
                video_frame_init_data.ready_buffer->info->timestamp);
        break;
      }
#endif
#if BUILDFLAG(IS_WIN)
      // On Windows it might happen that the Renderer process loses GPU
      // connection, while the capturer process will continue to produce
      // GPU backed frames.
      if (!gpu_factories_ || !media_task_runner_ ||
          mappable_buffers_not_supported_) {
        // The associated shared memory region is mapped only once.
        if (video_frame_init_data.ready_buffer->info->is_premapped &&
            !buffer_context->data().data()) {
          auto gmb_handle = buffer_context->CloneGpuMemoryBufferHandle();
          buffer_context->InitializeFromUnsafeShmemRegion(
              std::move(gmb_handle).dxgi_handle().TakeRegion());
          DCHECK(buffer_context->data().data());
        }
        RequirePremappedFrames();
        if (!video_frame_init_data.ready_buffer->info->is_premapped ||
            !buffer_context->data().data()) {
          // If the frame isn't premapped, can't do anything here.
          return false;
        }

        scoped_refptr<media::VideoFrame> frame =
            media::VideoFrame::WrapExternalData(
                video_frame_init_data.ready_buffer->info->pixel_format,
                gfx::Size(video_frame_init_data.ready_buffer->info->coded_size),
                gfx::Rect(
                    video_frame_init_data.ready_buffer->info->visible_rect),
                video_frame_init_data.ready_buffer->info->visible_rect.size(),
                buffer_context->data(),
                video_frame_init_data.ready_buffer->info->timestamp);
        if (!frame) {
          return false;
        }
        video_frame_init_data.frame = frame;
        break;
      }
#endif

      // Premapping of |gmb_handle.region| occurs in |buffer_context| when there
      // is no GPU connection and inside MappableBufferDXGI when there is a
      // GPU connection.
      // Reset premapping in |buffer_context| to prevent concurrent mappings
      // that can occur when the GPU connection is lost and re-established.
      buffer_context->ResetPreMapping();

      CHECK(gpu_factories_);
      CHECK(media_task_runner_);

      auto gmb_handle = buffer_context->CloneGpuMemoryBufferHandle();
      CHECK(!gmb_handle.is_null());

#if BUILDFLAG(IS_CHROMEOS)
      video_frame_init_data.is_webgpu_compatible =
          gmb_handle.type == gfx::NATIVE_PIXMAP;
#elif BUILDFLAG(IS_MAC)
      video_frame_init_data.is_webgpu_compatible =
          gfx::IOSurfacePixelFormatIsWebGPUCompatible(
              IOSurfaceGetPixelFormat(gmb_handle.io_surface().get()));
#elif BUILDFLAG(IS_WIN)
      video_frame_init_data.is_webgpu_compatible =
          gmb_handle.type == gfx::GpuMemoryBufferType::DXGI_SHARED_HANDLE;
#endif

      // Convert the GpuMemoryBufferHandle to a VideoFrame by posting a task on
      // media thread. This is because SharedImageInterface is only accessible
      // on media thread.
      media_task_runner_->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](media::GpuVideoAcceleratorFactories* gpu_factories,
                 gfx::GpuMemoryBufferHandle gmb_handle,
                 VideoFrameInitData video_frame_init_data,
                 base::OnceCallback<void(VideoFrameInitData)>
                     on_frame_ready_callback,
                 base::OnceCallback<void()> on_gpu_context_lost,
                 base::OnceCallback<void()> on_gmb_not_supported) {
                if (!VideoCaptureImpl::BindVideoFrameOnMediaTaskRunner(
                        gpu_factories, std::move(gmb_handle),
                        video_frame_init_data,
                        std::move(on_gmb_not_supported))) {
                  // Bind failed.
                  std::move(on_gpu_context_lost).Run();
                  video_frame_init_data.frame = nullptr;
                }
                std::move(on_frame_ready_callback)
                    .Run(std::move(video_frame_init_data));
              },
              gpu_factories_, std::move(gmb_handle),
              std::move(video_frame_init_data),
              base::BindPostTaskToCurrentDefault(
                  base::BindOnce(&VideoCaptureImpl::OnVideoFrameReady,
                                 weak_factory_.GetWeakPtr(), reference_time)),
              base::BindPostTask(
                  main_task_runner_,
                  base::BindOnce(&VideoCaptureImpl::OnGpuContextLost,
                                 weak_factory_.GetWeakPtr())),
              base::BindPostTaskToCurrentDefault(base::BindOnce(
                  &VideoCaptureImpl::OnMappableBuffersNotSupported,
                  weak_factory_.GetWeakPtr()))));
      return true;
    }
  }

  CHECK(video_frame_init_data.frame);
  video_frame_init_data.frame->set_metadata(
      video_frame_init_data.ready_buffer->info->metadata);
  OnVideoFrameReady(reference_time, std::move(video_frame_init_data));
  return true;
}

// Wraps a capture slot's shared image in a VideoFrame. Capture slots may be
// reused across frames, so the service has to be told that the backing changed
// before each frame is read.
bool VideoCaptureImpl::BindSharedImageOnMediaTaskRunner(
    media::GpuVideoAcceleratorFactories* gpu_factories,
    VideoFrameInitData& video_frame_init_data) {
  DCHECK(gpu_factories);
  auto* sii = gpu_factories->SharedImageInterface();
  if (!sii) {
    DVLOG(1) << "GPU context lost";
    return false;
  }

  BufferContext* const buffer_context =
      video_frame_init_data.buffer_context.get();

  // A different GpuVideoAcceleratorFactories means the GPU context was lost
  // and re-established. Buffer contexts outlive that (|client_buffers_| is
  // only cleared on stop), so the cached import still refers to the dead
  // SharedImageInterface and has to be retaken. Mirrors the same check at the
  // top of BindVideoFrameOnMediaTaskRunner().
  if (gpu_factories != buffer_context->gpu_factories()) {
    buffer_context->SetGpuFactories(gpu_factories);
    buffer_context->ResetOwnedSharedImage();
  }

  scoped_refptr<gpu::ClientSharedImage> shared_image =
      buffer_context->GetOrImportOwnedSharedImage(sii);
  CHECK(shared_image);

  // An image that carries a buffer handle (on Windows, the DXGI handle with the
  // premapped region) is wrapped as a mappable shared image, as on the
  // GpuMemoryBuffer path. Software consumers then map it - from the premapped
  // region when there is one - instead of reading every frame back through the
  // raster interface, which is what an opaque shared image frame leads to.
  bool is_mappable = false;
#if BUILDFLAG(IS_WIN)
  is_mappable = shared_image->GetGpuMemoryBufferType() != gfx::EMPTY_BUFFER;
  if (is_mappable) {
    shared_image->SetUsePreMappedMemory(
        video_frame_init_data.ready_buffer->info->is_premapped);
  }
#endif

  gpu::SyncToken sync_token = shared_image->BackingWasExternallyUpdated(
      buffer_context->shared_image_release_sync_token());
  sii->VerifySyncToken(sync_token);

  auto release_cb = base::BindOnce(&BufferContext::SharedImageSlotReleased,
                                   video_frame_init_data.buffer_context);
  const gfx::Rect visible_rect(
      video_frame_init_data.ready_buffer->info->visible_rect);
  scoped_refptr<media::VideoFrame> frame =
      is_mappable
          ? media::VideoFrame::WrapMappableSharedImage(
                shared_image, sync_token, std::move(release_cb), visible_rect,
                video_frame_init_data.ready_buffer->info->natural_size,
                video_frame_init_data.ready_buffer->info->timestamp)
          : media::VideoFrame::WrapSharedImage(
                video_frame_init_data.ready_buffer->info->pixel_format,
                shared_image, sync_token, std::move(release_cb), visible_rect,
                video_frame_init_data.ready_buffer->info->natural_size,
                video_frame_init_data.ready_buffer->info->timestamp);
  if (!frame) {
    LOG(ERROR) << "Can't wrap SharedImage as VideoFrame";
    return false;
  }

  frame->set_metadata(video_frame_init_data.ready_buffer->info->metadata);
  frame->metadata().read_lock_fences_enabled = true;
  video_frame_init_data.frame = std::move(frame);
  return true;
}

// Creates SharedImage mailboxes for |gpu_memory_buffer_handle_| and wraps the
// mailboxes with the buffer handles in a DMA-buf VideoFrame.  The consumer of
// the VideoFrame can access the data either through mailboxes (e.g. display)
// or through the DMA-buf FDs (e.g. video encoder).
bool VideoCaptureImpl::BindVideoFrameOnMediaTaskRunner(
    media::GpuVideoAcceleratorFactories* gpu_factories,
    gfx::GpuMemoryBufferHandle gmb_handle,
    VideoFrameInitData& video_frame_init_data,
    base::OnceCallback<void()> on_gmb_not_supported) {
  DCHECK(gpu_factories);
  DCHECK_EQ(video_frame_init_data.ready_buffer->info->pixel_format,
            media::PIXEL_FORMAT_NV12);

  bool should_recreate_shared_image = false;
  if (gpu_factories != video_frame_init_data.buffer_context->gpu_factories()) {
    video_frame_init_data.buffer_context->SetGpuFactories(gpu_factories);
    should_recreate_shared_image = true;
  }
#if BUILDFLAG(IS_WIN)
  // If the renderer is running in d3d9 mode due to e.g. driver bugs
  // workarounds, DXGI D3D11 textures won't be supported.
  // Can't check this from the ::Initialize() since media context provider can
  // be accessed only on the Media thread.
  gpu::SharedImageInterface* shared_image_interface =
      gpu_factories->SharedImageInterface();
  if (!shared_image_interface ||
      !shared_image_interface->GetCapabilities().shared_image_d3d) {
    std::move(on_gmb_not_supported).Run();
    return false;
  }
#endif

  // Create GPU texture and bind GpuMemoryBufferHandle to the texture.
  auto* sii = video_frame_init_data.buffer_context->gpu_factories()
                  ->SharedImageInterface();
  if (!sii) {
    DVLOG(1) << "GPU context lost";
    return false;
  }
  // Don't check VideoFrameOutputFormat until we ensure the context has not
  // been lost (if it is lost, then the format will be UNKNOWN).
  const auto output_format =
      video_frame_init_data.buffer_context->gpu_factories()
          ->VideoFrameOutputFormat(
              video_frame_init_data.ready_buffer->info->pixel_format);
  DCHECK(output_format ==
         media::GpuVideoAcceleratorFactories::OutputFormat::NV12);

  auto size = gfx::Size(video_frame_init_data.ready_buffer->info->coded_size);
  auto color_space = video_frame_init_data.ready_buffer->info->color_space;
  if (!color_space.IsValid()) {
    color_space = gfx::ColorSpace::CreateREC601();
  }

  auto& shared_image =
      video_frame_init_data.buffer_context->gmb_resources()->shared_image;
  // If there is size or color space mismatch, recreate shared image with new
  // metadata.
  if (shared_image && (size != shared_image->size() ||
                       color_space != shared_image->color_space())) {
    should_recreate_shared_image = true;
  }

  gpu::SyncToken sync_token;
  if (!shared_image || should_recreate_shared_image) {
    auto multiplanar_si_format = viz::MultiPlaneFormat::kNV12;
#if BUILDFLAG(IS_OZONE)
    multiplanar_si_format.SetPrefersExternalSampler();
#endif
    // The SharedImages here are used to back VideoFrames. They may be read by
    // the raster interface for format conversion (e.g., for 2-copy import into
    // WebGL) as well as by the GLES2 interface for one-copy import into WebGL.
    gpu::SharedImageUsageSet usage = gpu::SHARED_IMAGE_USAGE_GLES2_READ |
                                     gpu::SHARED_IMAGE_USAGE_RASTER_READ |
                                     gpu::SHARED_IMAGE_USAGE_DISPLAY_READ |
                                     gpu::SHARED_IMAGE_USAGE_SCANOUT;
#if BUILDFLAG(IS_APPLE)
    usage |= gpu::SHARED_IMAGE_USAGE_VIDEO_ENCODE_ACCELERATOR;
#endif
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
    // These SharedImages may be used for zero-copy of VideoFrames into WebGPU.
    if (video_frame_init_data.is_webgpu_compatible) {
      usage |= gpu::SHARED_IMAGE_USAGE_WEBGPU_READ;
    }
#endif

    shared_image = sii->CreateSharedImage(
        {multiplanar_si_format, size, color_space,
         gpu::SharedImageUsageSet(usage), "VideoCaptureFrameBuffer"},
        gpu::kNullSurfaceHandle, gfx::BufferUsage::SCANOUT_VEA_CPU_READ,
        std::move(gmb_handle));
    CHECK(shared_image);
    sync_token = shared_image->creation_sync_token();
  } else {
    sync_token = video_frame_init_data.buffer_context->gmb_resources()
                     ->shared_image->BackingWasExternallyUpdated(
                         video_frame_init_data.buffer_context->gmb_resources()
                             ->release_sync_token);
  }
  sii->VerifySyncToken(sync_token);

#if BUILDFLAG(IS_WIN)
  video_frame_init_data.buffer_context->gmb_resources()
      ->shared_image->SetUsePreMappedMemory(
          video_frame_init_data.ready_buffer->info->is_premapped);
#endif

  CHECK(shared_image);

  auto frame = media::VideoFrame::WrapMappableSharedImage(
      shared_image, sync_token,
      base::BindOnce(&BufferContext::SharedImageReleased,
                     video_frame_init_data.buffer_context),
      gfx::Rect(video_frame_init_data.ready_buffer->info->visible_rect),
      video_frame_init_data.ready_buffer->info->visible_rect.size(),
      video_frame_init_data.ready_buffer->info->timestamp);

  if (!frame) {
    LOG(ERROR) << "Can't wrap SharedImage as VideoFrame";
    return false;
  }

  frame->set_metadata(video_frame_init_data.ready_buffer->info->metadata);
  frame->metadata().read_lock_fences_enabled = true;
  video_frame_init_data.frame = frame;
  return true;
}

// Information about a video capture client of ours.
struct VideoCaptureImpl::ClientInfo {
  ClientInfo() = default;
  ClientInfo(const ClientInfo& other) = default;
  ~ClientInfo() = default;

  media::VideoCaptureParams params;
  VideoCaptureStateUpdateCB state_update_cb;
  VideoCaptureDeliverFrameCB deliver_frame_cb;
  VideoCaptureVersionCB capture_version_cb;
  VideoCaptureNotifyFrameDroppedCB frame_dropped_cb;
};

VideoCaptureImpl::VideoCaptureImpl(
    media::VideoCaptureSessionId session_id,
    scoped_refptr<base::SequencedTaskRunner> main_task_runner,
    const BrowserInterfaceBrokerProxy& browser_interface_broker)
    : device_id_(session_id),
      session_id_(session_id),
      video_capture_host_for_testing_(nullptr),
      state_(blink::VIDEO_CAPTURE_STATE_STOPPED),
      main_task_runner_(std::move(main_task_runner)) {
  CHECK(!session_id.is_empty());
  DCHECK(main_task_runner_->RunsTasksInCurrentSequence());
  DETACH_FROM_THREAD(io_thread_checker_);

  browser_interface_broker.GetInterface(
      pending_video_capture_host_.InitWithNewPipeAndPassReceiver());

  gpu_factories_ = Platform::Current()->GetGpuFactories();
  if (gpu_factories_) {
    media_task_runner_ = gpu_factories_->GetTaskRunner();
  }
  weak_this_ = weak_factory_.GetWeakPtr();
}

void VideoCaptureImpl::OnGpuContextLost(
    base::WeakPtr<VideoCaptureImpl> video_capture_impl) {
  // Called on the main task runner.
  auto* gpu_factories = Platform::Current()->GetGpuFactories();
  Platform::Current()->GetIOTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(&VideoCaptureImpl::SetGpuFactoriesHandleOnIOTaskRunner,
                     video_capture_impl, gpu_factories));
}

void VideoCaptureImpl::SetGpuFactoriesHandleOnIOTaskRunner(
    media::GpuVideoAcceleratorFactories* gpu_factories) {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  if (gpu_factories != gpu_factories_) {
    LOG(ERROR) << "GPU factories handle changed; assuming GPU context lost";
    gpu_factories_ = gpu_factories;
  }
}

VideoCaptureImpl::~VideoCaptureImpl() {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  if ((state_ == VIDEO_CAPTURE_STATE_STARTING ||
       state_ == VIDEO_CAPTURE_STATE_STARTED) &&
      GetVideoCaptureHost())
    GetVideoCaptureHost()->Stop(device_id_);
}

void VideoCaptureImpl::SuspendCapture(bool suspend) {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  if (suspend)
    GetVideoCaptureHost()->Pause(device_id_);
  else
    GetVideoCaptureHost()->Resume(device_id_, session_id_, params_);
}

void VideoCaptureImpl::StartCapture(
    int client_id,
    const media::VideoCaptureParams& params,
    VideoCaptureCallbacks video_capture_callbacks) {
  DVLOG(1) << __func__ << " |device_id_| = " << device_id_;
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  OnLog("VideoCaptureImpl got request to start capture.");

  ClientInfo client_info;
  client_info.params = params;
  client_info.state_update_cb =
      std::move(video_capture_callbacks.state_update_cb);
  client_info.deliver_frame_cb =
      std::move(video_capture_callbacks.deliver_frame_cb);
  client_info.capture_version_cb =
      std::move(video_capture_callbacks.capture_version_cb);
  client_info.frame_dropped_cb =
      std::move(video_capture_callbacks.frame_dropped_cb);

  switch (state_) {
    case VIDEO_CAPTURE_STATE_STARTING:
    case VIDEO_CAPTURE_STATE_STARTED:
      clients_[client_id] = client_info;
      OnLog("VideoCaptureImpl capture is already started or starting.");
      // TODO(sheu): Allowing resolution change will require that all
      // outstanding clients of a capture session support resolution change.
      DCHECK_EQ(params_.resolution_change_policy,
                params.resolution_change_policy);
      return;
    case VIDEO_CAPTURE_STATE_STOPPING:
      clients_pending_on_restart_[client_id] = client_info;
      DVLOG(1) << __func__ << " Got new resolution while stopping: "
               << params.requested_format.frame_size.ToString();
      return;
    case VIDEO_CAPTURE_STATE_STOPPED:
    case VIDEO_CAPTURE_STATE_ENDED:
      clients_[client_id] = client_info;
      params_ = params;
      params_.requested_format.frame_rate =
          std::min(params_.requested_format.frame_rate,
                   static_cast<float>(media::limits::kMaxFramesPerSecond));

      DVLOG(1) << "StartCapture: starting with first resolution "
               << params_.requested_format.frame_size.ToString();
      OnLog("VideoCaptureImpl starting capture.");
      StartCaptureInternal();
      return;
    case VIDEO_CAPTURE_STATE_ERROR:
      OnLog("VideoCaptureImpl is in error state.");
      client_info.state_update_cb.Run(blink::VIDEO_CAPTURE_STATE_ERROR);
      return;
    case VIDEO_CAPTURE_STATE_ERROR_SYSTEM_PERMISSIONS_DENIED:
      OnLog("VideoCaptureImpl is in system permissions error state.");
      client_info.state_update_cb.Run(
          blink::VIDEO_CAPTURE_STATE_ERROR_SYSTEM_PERMISSIONS_DENIED);
      return;
    case VIDEO_CAPTURE_STATE_ERROR_CAMERA_BUSY:
      OnLog("VideoCaptureImpl is in camera busy error state.");
      client_info.state_update_cb.Run(
          blink::VIDEO_CAPTURE_STATE_ERROR_CAMERA_BUSY);
      return;
    case VIDEO_CAPTURE_STATE_ERROR_START_TIMEOUT:
      OnLog("VideoCaptureImpl is in timeout error state.");
      client_info.state_update_cb.Run(
          blink::VIDEO_CAPTURE_STATE_ERROR_START_TIMEOUT);
      return;
    case VIDEO_CAPTURE_STATE_PAUSED:
    case VIDEO_CAPTURE_STATE_RESUMED:
      // The internal |state_| is never set to PAUSED/RESUMED since
      // VideoCaptureImpl is not modified by those.
      NOTREACHED();
  }
}

void VideoCaptureImpl::StopCapture(int client_id) {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  // A client ID can be in only one client list.
  // If this ID is in any client list, we can just remove it from
  // that client list and don't have to run the other following RemoveClient().
  if (!RemoveClient(client_id, &clients_pending_on_restart_)) {
    RemoveClient(client_id, &clients_);
  }

  if (!clients_.empty())
    return;
  DVLOG(1) << "StopCapture: No more client, stopping ...";
  StopDevice();
  client_buffers_.clear();
  weak_factory_.InvalidateWeakPtrs();
}

void VideoCaptureImpl::RequestRefreshFrame() {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  GetVideoCaptureHost()->RequestRefreshFrame(device_id_);
}

void VideoCaptureImpl::GetDeviceSupportedFormats(
    VideoCaptureDeviceFormatsCallback callback) {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  GetVideoCaptureHost()->GetDeviceSupportedFormats(
      device_id_, session_id_,
      base::BindOnce(&VideoCaptureImpl::OnDeviceSupportedFormats,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

void VideoCaptureImpl::GetDeviceFormatsInUse(
    VideoCaptureDeviceFormatsCallback callback) {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  GetVideoCaptureHost()->GetDeviceFormatsInUse(
      device_id_, session_id_,
      base::BindOnce(&VideoCaptureImpl::OnDeviceFormatsInUse,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

void VideoCaptureImpl::OnLog(const String& message) {
  GetVideoCaptureHost()->OnLog(device_id_, message);
}

void VideoCaptureImpl::OnStateChanged(
    media::mojom::blink::VideoCaptureResultPtr result) {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);

  // Stop the startup deadline timer as something has happened.
  startup_timeout_.Stop();

  if (result->which() ==
      media::mojom::blink::VideoCaptureResult::Tag::kErrorCode) {
    DVLOG(1) << __func__ << " Failed with an error.";
    if (result->get_error_code() ==
        media::VideoCaptureError::kWinMediaFoundationSystemPermissionDenied) {
      state_ = VIDEO_CAPTURE_STATE_ERROR_SYSTEM_PERMISSIONS_DENIED;
      OnLog(
          "VideoCaptureImpl changing state to "
          "VIDEO_CAPTURE_STATE_ERROR_SYSTEM_PERMISSIONS_DENIED");
    } else if (result->get_error_code() ==
               media::VideoCaptureError::kWinMediaFoundationCameraBusy) {
      state_ = VIDEO_CAPTURE_STATE_ERROR_CAMERA_BUSY;
      OnLog(
          "VideoCaptureImpl changing state to "
          "VIDEO_CAPTURE_STATE_ERROR_CAMERA_BUSY");
    } else if (result->get_error_code() ==
               media::VideoCaptureError::kVideoCaptureImplTimedOutOnStart) {
      state_ = VIDEO_CAPTURE_STATE_ERROR_START_TIMEOUT;
      OnLog(
          "VideoCaptureImpl changing state to "
          "VIDEO_CAPTURE_STATE_ERROR_START_TIMEOUT");
    } else {
      state_ = VIDEO_CAPTURE_STATE_ERROR;
      OnLog("VideoCaptureImpl changing state to VIDEO_CAPTURE_STATE_ERROR");
    }
    for (const auto& client : clients_)
      client.second.state_update_cb.Run(state_);
    clients_.clear();
    RecordStartOutcomeUMA(result->get_error_code());
    return;
  }

  media::mojom::VideoCaptureState state = result->get_state();
  DVLOG(1) << __func__ << " state: " << state;
  switch (state) {
    case media::mojom::VideoCaptureState::STARTED:
      OnLog("VideoCaptureImpl changing state to VIDEO_CAPTURE_STATE_STARTED");
      state_ = VIDEO_CAPTURE_STATE_STARTED;
      for (const auto& client : clients_)
        client.second.state_update_cb.Run(blink::VIDEO_CAPTURE_STATE_STARTED);
      // In case there is any frame dropped before STARTED, always request for
      // a frame refresh to start the video call with.
      // Capture device will make a decision if it should refresh a frame.
      RequestRefreshFrame();
      RecordStartOutcomeUMA(media::VideoCaptureError::kNone);
      break;
    case media::mojom::VideoCaptureState::STOPPED:
      OnLog("VideoCaptureImpl changing state to VIDEO_CAPTURE_STATE_STOPPED");
      state_ = VIDEO_CAPTURE_STATE_STOPPED;
      client_buffers_.clear();
      weak_factory_.InvalidateWeakPtrs();
      if (!clients_.empty() || !clients_pending_on_restart_.empty()) {
        OnLog("VideoCaptureImpl restarting capture");
        RestartCapture();
      }
      break;
    case media::mojom::VideoCaptureState::PAUSED:
      for (const auto& client : clients_)
        client.second.state_update_cb.Run(blink::VIDEO_CAPTURE_STATE_PAUSED);
      break;
    case media::mojom::VideoCaptureState::RESUMED:
      for (const auto& client : clients_)
        client.second.state_update_cb.Run(blink::VIDEO_CAPTURE_STATE_RESUMED);
      break;
    case media::mojom::VideoCaptureState::ENDED:
      OnLog("VideoCaptureImpl changing state to VIDEO_CAPTURE_STATE_ENDED");
      // We'll only notify the client that the stream has stopped.
      for (const auto& client : clients_)
        client.second.state_update_cb.Run(blink::VIDEO_CAPTURE_STATE_STOPPED);
      clients_.clear();
      state_ = VIDEO_CAPTURE_STATE_ENDED;
      break;
  }
}

void VideoCaptureImpl::OnNewBuffer(
    int32_t buffer_id,
    media::mojom::blink::VideoBufferHandlePtr buffer_handle) {
  DVLOG(1) << __func__ << " buffer_id: " << buffer_id;
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);

  const bool inserted =
      client_buffers_
          .emplace(buffer_id, base::MakeRefCounted<BufferContext>(
                                  std::move(buffer_handle), media_task_runner_))
          .second;
  DCHECK(inserted);
}

void VideoCaptureImpl::OnBufferReady(
    media::mojom::blink::ReadyBufferPtr buffer) {
  DVLOG(1) << __func__ << " buffer_id: " << buffer->buffer_id;
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);

  if (state_ != VIDEO_CAPTURE_STATE_STARTED) {
    OnFrameDropped(
        media::VideoCaptureFrameDropReason::kVideoCaptureImplNotInStartedState);
    GetVideoCaptureHost()->ReleaseBuffer(device_id_, buffer->buffer_id,
                                         DefaultFeedback());
    return;
  }

  base::TimeTicks reference_time = *buffer->info->metadata.reference_time;

  if (first_frame_ref_time_.is_null()) {
    first_frame_ref_time_ = reference_time;
    if (num_first_frame_logs_ < kMaxFirstFrameLogs) {
      OnLog("First frame received for this VideoCaptureImpl instance");
      num_first_frame_logs_++;
    } else if (num_first_frame_logs_ == kMaxFirstFrameLogs) {
      OnLog(
          "First frame received for this VideoCaptureImpl instance. This will "
          "not be logged anymore for this VideoCaptureImpl instance.");
      num_first_frame_logs_++;
    }
  }

  // If the timestamp is not prepared, we use reference time to make a rough
  // estimate. e.g. ThreadSafeCaptureOracle::DidCaptureFrame().
  if (buffer->info->timestamp.is_zero())
    buffer->info->timestamp = reference_time - first_frame_ref_time_;

  // If the capture_begin_time was not set use the reference time. This ensures
  // there is a captureTime available for local sources for
  // requestVideoFrameCallback.
  if (!buffer->info->metadata.capture_begin_time)
    buffer->info->metadata.capture_begin_time = reference_time;

  const int buffer_id = buffer->buffer_id;
  // Process the `buffer` to convert it into a media::VideoFrame directly or via
  // creating GpuMemoryBuffers.
  if (!ProcessBuffer(std::move(buffer))) {
    // Error during initialization of the VideoFrame or SharedImage.
    OnFrameDropped(media::VideoCaptureFrameDropReason::
                       kVideoCaptureImplFailedToWrapDataAsMediaVideoFrame);
    GetVideoCaptureHost()->ReleaseBuffer(device_id_, buffer_id,
                                         DefaultFeedback());
    return;
  }
}

void VideoCaptureImpl::OnVideoFrameReady(
    base::TimeTicks reference_time,
    VideoFrameInitData video_frame_init_data) {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);

  scoped_refptr<media::VideoFrame> video_frame = video_frame_init_data.frame;

  // If we don't have a media::VideoFrame here then we've failed to convert the
  // gfx::GpuMemoryBufferHandle, dropping frame.
  if (!video_frame) {
    OnFrameDropped(media::VideoCaptureFrameDropReason::
                       kVideoCaptureImplFailedToWrapDataAsMediaVideoFrame);
    GetVideoCaptureHost()->ReleaseBuffer(
        device_id_, video_frame_init_data.ready_buffer->buffer_id,
        DefaultFeedback());
    return;
  }

  // Ensure the buffer is released when no longer needed by wiring up
  // DidFinishConsumingFrame() as a destruction observer.
  video_frame->AddDestructionObserver(
      base::BindOnce(&VideoCaptureImpl::DidFinishConsumingFrame,
                     base::BindPostTaskToCurrentDefault(base::BindOnce(
                         &VideoCaptureImpl::OnAllClientsFinishedConsumingFrame,
                         weak_factory_.GetWeakPtr(),
                         video_frame_init_data.ready_buffer->buffer_id,
                         std::move(video_frame_init_data.buffer_context)))));
  if (video_frame_init_data.ready_buffer->info->color_space.IsValid()) {
    video_frame->set_color_space(
        video_frame_init_data.ready_buffer->info->color_space);
  }
  video_frame->metadata().MergeMetadataFrom(
      video_frame_init_data.ready_buffer->info->metadata);

  // Only Viz's FrameSinkVideoCapturerImpl populates `capture_end_time` (see
  // VideoFrameMetadata::capture_end_time), so its presence isolates
  // FrameSink-based capture from camera and OS desktop capturers.
  const media::VideoFrameMetadata& metadata = video_frame->metadata();
  if (metadata.capture_end_time.has_value()) {
    const base::TimeTicks now = base::TimeTicks::Now();
    if (base::TimeTicks::IsHighResolution()) {
      const base::TimeDelta delivery_latency = now - *metadata.capture_end_time;
      if (delivery_latency >= base::TimeDelta()) {
        base::UmaHistogramCustomMicrosecondsTimes(
            "Media.VideoCapture.FrameSink.DeliveryLatency", delivery_latency,
            base::Microseconds(50), base::Seconds(1), 50);
      }
    }
    if (metadata.capture_begin_time.has_value()) {
      const base::TimeDelta total_latency = now - *metadata.capture_begin_time;
      if (total_latency >= base::TimeDelta()) {
        base::UmaHistogramCustomTimes(
            "Media.VideoCapture.FrameSink.TotalCaptureLatency", total_latency,
            base::Milliseconds(1), base::Seconds(1), 50);
      }
    }
  }

  // TODO(qiangchen): Dive into the full code path to let frame metadata hold
  // reference time rather than using an extra parameter.
  for (const auto& client : clients_) {
    client.second.deliver_frame_cb.Run(video_frame, reference_time);
  }
}

void VideoCaptureImpl::OnBufferDestroyed(int32_t buffer_id) {
  DVLOG(1) << __func__ << " buffer_id: " << buffer_id;
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);

  const auto& cb_iter = client_buffers_.find(buffer_id);
  if (cb_iter != client_buffers_.end()) {
    // If the BufferContext is non-null, GpuMemoryBufferHandle- and
    // SharedImage-backed frames can have more than one reference (held by
    // SharedImageReleased and SharedImageSlotReleased respectively).
    // Otherwise, only one reference should be held.
    DCHECK(!cb_iter->second.get() ||
           cb_iter->second->buffer_type() ==
               VideoFrameBufferHandleType::kGpuMemoryBufferHandle ||
           cb_iter->second->buffer_type() ==
               VideoFrameBufferHandleType::kSharedImageHandle ||
           cb_iter->second->HasOneRef())
        << "Instructed to delete buffer we are still using.";
    client_buffers_.erase(cb_iter);
  }
}

void VideoCaptureImpl::OnFrameDropped(
    media::VideoCaptureFrameDropReason reason) {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  for (const auto& client : clients_) {
    client.second.frame_dropped_cb.Run(reason);
  }
}

void VideoCaptureImpl::OnNewCaptureVersion(
    const media::CaptureVersion& capture_version) {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);

  for (const auto& client : clients_) {
    client.second.capture_version_cb.Run(capture_version);
  }
}

constexpr base::TimeDelta VideoCaptureImpl::kCaptureStartTimeout;

void VideoCaptureImpl::OnAllClientsFinishedConsumingFrame(
    int buffer_id,
    scoped_refptr<BufferContext> buffer_context) {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);

// Subtle race note: It's important that the |buffer_context| argument be
// std::move()'ed to this method and never copied. This is so that the caller,
// DidFinishConsumingFrame(), does not implicitly retain a reference while it
// is running the trampoline callback on another thread. This is necessary to
// ensure the reference count on the BufferContext will be correct at the time
// OnBufferDestroyed() is called. http://crbug.com/797851
#if DCHECK_IS_ON()
  // The BufferContext should have exactly two references to it at this point,
  // one is this method's second argument and the other is from
  // |client_buffers_|.
  DCHECK(!buffer_context->HasOneRef());
  BufferContext* const buffer_raw_ptr = buffer_context.get();
  buffer_context = nullptr;
  // Otherwise there should be only one reference, from |client_buffers_|. This
  // DCHECK is invalid for GpuMemoryBufferHandle- and SharedImage-backed frames,
  // because their release callbacks (SharedImageReleased and
  // SharedImageSlotReleased) may hold on to a reference to |buffer_context|
  // until they run.
  if (buffer_raw_ptr->buffer_type() !=
          VideoFrameBufferHandleType::kGpuMemoryBufferHandle &&
      buffer_raw_ptr->buffer_type() !=
          VideoFrameBufferHandleType::kSharedImageHandle) {
    DCHECK(buffer_raw_ptr->HasOneRef());
  }
#else
  buffer_context = nullptr;
#endif

  if (require_premapped_frames_) {
    feedback_.require_mapped_frame = true;
  }
  GetVideoCaptureHost()->ReleaseBuffer(device_id_, buffer_id, feedback_);
  feedback_ = media::VideoCaptureFeedback();
}

void VideoCaptureImpl::StopDevice() {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  if (state_ != VIDEO_CAPTURE_STATE_STARTING &&
      state_ != VIDEO_CAPTURE_STATE_STARTED)
    return;
  state_ = VIDEO_CAPTURE_STATE_STOPPING;
  OnLog("VideoCaptureImpl changing state to VIDEO_CAPTURE_STATE_STOPPING");
  GetVideoCaptureHost()->Stop(device_id_);
  params_.requested_format.frame_size.SetSize(0, 0);
}

void VideoCaptureImpl::RestartCapture() {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  DCHECK_EQ(state_, VIDEO_CAPTURE_STATE_STOPPED);

  int width = 0;
  int height = 0;
  clients_.insert(clients_pending_on_restart_.begin(),
                  clients_pending_on_restart_.end());
  clients_pending_on_restart_.clear();
  for (const auto& client : clients_) {
    width = std::max(width,
                     client.second.params.requested_format.frame_size.width());
    height = std::max(
        height, client.second.params.requested_format.frame_size.height());
  }
  params_.requested_format.frame_size.SetSize(width, height);
  DVLOG(1) << __func__ << " " << params_.requested_format.frame_size.ToString();
  StartCaptureInternal();
}

void VideoCaptureImpl::StartCaptureInternal() {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  state_ = VIDEO_CAPTURE_STATE_STARTING;
  OnLog("VideoCaptureImpl changing state to VIDEO_CAPTURE_STATE_STARTING");

  startup_timeout_.Start(FROM_HERE, kCaptureStartTimeout,
                         base::BindOnce(&VideoCaptureImpl::OnStartTimedout,
                                        base::Unretained(this)));
  start_outcome_reported_ = false;
  base::UmaHistogramBoolean("Media.VideoCapture.Start", true);

  GetVideoCaptureHost()->Start(device_id_, session_id_, params_,
                               observer_receiver_.BindNewPipeAndPassRemote());
}

void VideoCaptureImpl::OnStartTimedout() {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  OnLog("VideoCaptureImpl timed out during starting");

  OnStateChanged(media::mojom::blink::VideoCaptureResult::NewErrorCode(
      media::VideoCaptureError::kVideoCaptureImplTimedOutOnStart));
}

void VideoCaptureImpl::OnDeviceSupportedFormats(
    VideoCaptureDeviceFormatsCallback callback,
    const Vector<media::VideoCaptureFormat>& supported_formats) {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  std::move(callback).Run(supported_formats);
}

void VideoCaptureImpl::OnDeviceFormatsInUse(
    VideoCaptureDeviceFormatsCallback callback,
    const Vector<media::VideoCaptureFormat>& formats_in_use) {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  std::move(callback).Run(formats_in_use);
}

bool VideoCaptureImpl::RemoveClient(int client_id, ClientInfoMap* clients) {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);

  const ClientInfoMap::iterator it = clients->find(client_id);
  if (it == clients->end())
    return false;

  it->second.state_update_cb.Run(blink::VIDEO_CAPTURE_STATE_STOPPED);
  clients->erase(it);
  return true;
}

media::mojom::blink::VideoCaptureHost* VideoCaptureImpl::GetVideoCaptureHost() {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  if (video_capture_host_for_testing_)
    return video_capture_host_for_testing_;

  if (!video_capture_host_.is_bound())
    video_capture_host_.Bind(std::move(pending_video_capture_host_));
  return video_capture_host_.get();
}

void VideoCaptureImpl::RecordStartOutcomeUMA(
    media::VideoCaptureError error_code) {
  // Record the success or failure of starting only the first time we transition
  // into such a state, not eg when resuming after pausing.
  if (!start_outcome_reported_) {
    VideoCaptureStartOutcome outcome;
    switch (error_code) {
      case media::VideoCaptureError::kNone:
        outcome = VideoCaptureStartOutcome::kStarted;
        break;
      case media::VideoCaptureError::kVideoCaptureImplTimedOutOnStart:
        outcome = VideoCaptureStartOutcome::kTimedout;
        break;
      default:
        outcome = VideoCaptureStartOutcome::kFailed;
        break;
    }
    base::UmaHistogramEnumeration("Media.VideoCapture.StartOutcome", outcome);
    base::UmaHistogramEnumeration("Media.VideoCapture.StartErrorCode",
                                  error_code);
    if (params_.request_type ==
        media::CaptureSourceRequestType::kGetUserMedia) {
      base::UmaHistogramEnumeration(
          "Media.VideoCapture.StartErrorCode.GetUserMedia", error_code);
    } else if (params_.request_type ==
               media::CaptureSourceRequestType::kGetDisplayMedia) {
      base::UmaHistogramEnumeration(
          "Media.VideoCapture.StartErrorCode.GetDisplayMedia", error_code);
    }
    start_outcome_reported_ = true;
  }
}

// static
void VideoCaptureImpl::DidFinishConsumingFrame(
    BufferFinishedCallback callback_to_io_thread) {
  // Note: This function may be called on any thread by the VideoFrame
  // destructor.  |metadata| is still valid for read-access at this point.
  std::move(callback_to_io_thread).Run();
}

void VideoCaptureImpl::ProcessFeedback(
    const media::VideoCaptureFeedback& feedback) {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  feedback_ = feedback;
}

void VideoCaptureImpl::OnMappableBuffersNotSupported() {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  RequirePremappedFrames();
  mappable_buffers_not_supported_ = true;
}

void VideoCaptureImpl::RequirePremappedFrames() {
  DCHECK_CALLED_ON_VALID_THREAD(io_thread_checker_);
  require_premapped_frames_ = true;
}

media::VideoCaptureFeedback VideoCaptureImpl::DefaultFeedback() {
  media::VideoCaptureFeedback feedback;
  feedback.require_mapped_frame = require_premapped_frames_;
  return feedback;
}

base::WeakPtr<VideoCaptureImpl> VideoCaptureImpl::GetWeakPtr() {
  return weak_this_;
}

}  // namespace blink
