// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/windows/d3d_texture_wrapper.h"

#include <list>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/task/bind_post_task.h"
#include "base/task/common/task_annotator.h"
#include "base/task/single_thread_task_runner.h"
#include "gpu/command_buffer/common/constants.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/dxgi_shared_handle_manager.h"
#include "gpu/command_buffer/service/shared_image/d3d_image_backing.h"
#include "gpu/command_buffer/service/shared_image/shared_image_format_service_utils.h"
#include "gpu/command_buffer/service/shared_image/shared_image_manager.h"
#include "gpu/ipc/service/gpu_channel_shared_image_interface.h"
#include "gpu/ipc/service/shared_image_stub.h"
#include "media/base/media_switches.h"
#include "media/base/win/mf_helpers.h"
#include "media/gpu/windows/d3d_picture_buffer.h"
#include "media/gpu/windows/format_utils.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"

namespace media {

D3DTextureWrapper::D3DTextureWrapper() = default;

D3DTextureWrapper::~D3DTextureWrapper() = default;

DefaultD3DTextureWrapper::DefaultD3DTextureWrapper(
    const gfx::Size& size,
    const gfx::ColorSpace& output_color_space,
    viz::SharedImageFormat output_si_format,
    gpu::D3DAccessObject video_access_object,
    gpu::GpuDriverBugWorkarounds workarounds)
    : size_(size),
      output_color_space_(output_color_space),
      output_si_format_(output_si_format),
      video_access_object_(std::move(video_access_object)),
      workarounds_(std::move(workarounds)) {}

DefaultD3DTextureWrapper::~DefaultD3DTextureWrapper() = default;

D3DStatus DefaultD3DTextureWrapper::BeginSharedImageAccess() {
  if (shared_image_access_) {
    return D3DStatus::Codes::kOk;
  }

  if (shared_image_rep_) {
    TRACE_EVENT0("gpu", "D3D11TextureWrapper::BeginScopedWriteAccess");
    shared_image_access_ = shared_image_rep_->BeginScopedWriteAccess();
    if (!shared_image_access_) {
      return {D3DStatus::Codes::
                  kVideoDecodeImageRepresentationBeginScopedWriteAccessFailed,
              "Failed to begin shared image access"};
    }
  }

  return D3DStatus::Codes::kOk;
}

D3DStatus DefaultD3DTextureWrapper::ProcessTexture(
    scoped_refptr<gpu::ClientSharedImage>& shared_image_dest,
    scoped_refptr<gfx::D3DSharedFence> decode_fence) {
  // If we've received an error, then return it to our caller.  This is probably
  // from some previous operation.
  // TODO(liberato): Return the error.
  if (decode_fence) {
    CHECK(shared_image_access_);
    shared_image_access_->SetEndAccessFence(std::move(decode_fence));
  }

  if (shared_image_access_) {
    TRACE_EVENT0("gpu", "D3D11TextureWrapper::EndScopedWriteAccess");
    shared_image_access_.reset();
  }

  shared_image_dest = shared_image_;
  return D3DStatus::Codes::kOk;
}

const gfx::Size& DefaultD3DTextureWrapper::GetSize() const {
  return size_;
}

D3DStatus DefaultD3DTextureWrapper::Init(
    scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner,
    GetCommandBufferHelperCB get_helper_cb,
    D3DTexture texture,
    size_t array_slice,
    scoped_refptr<media::D3DPictureBuffer> picture_buffer,
    D3DTextureWrapper::PictureBufferGPUResourceInitDoneCB
        picture_buffer_gpu_resource_init_done_cb) {
  if (SharedImageFormatToDXGIFormat(output_si_format_) == DXGI_FORMAT_UNKNOWN) {
    return D3DStatus::Codes::kUnsupportedTextureFormatForBind;
  }

  picture_buffer_gpu_resource_init_done_cb_ =
      std::move(picture_buffer_gpu_resource_init_done_cb);

  // Start construction of the GpuResources.
  // For D3D11 Textures, we send the texture itself, since we assume that we're
  // using the angle device for decoding (note: for Ganesh; Graphite uses the
  // Graphite device). Sharing seems not to work very well. Otherwise, we would
  // create the texture with KEYED_MUTEX and NTHANDLE, then send along a handle
  // that we get from |texture| as an IDXGIResource1.
  auto on_error_cb = base::BindPostTaskToCurrentDefault(base::BindOnce(
      &DefaultD3DTextureWrapper::OnError, weak_factory_.GetWeakPtr()));

  auto gpu_resource_init_cb = base::BindPostTaskToCurrentDefault(
      base::BindOnce(&DefaultD3DTextureWrapper::OnGPUResourceInitDone,
                     weak_factory_.GetWeakPtr()));
  gpu_resources_ = base::SequenceBound<GpuResources>(
      std::move(gpu_task_runner), std::move(on_error_cb),
      std::move(get_helper_cb), size_, output_color_space_, output_si_format_,
      video_access_object_, std::move(texture), array_slice,
      std::move(picture_buffer), std::move(gpu_resource_init_cb), workarounds_);
  return D3DStatus::Codes::kOk;
}

void DefaultD3DTextureWrapper::OnError(D3DStatus status) {
  if (!received_error_) {
    received_error_ = status;
  }
}

void DefaultD3DTextureWrapper::OnGPUResourceInitDone(
    scoped_refptr<media::D3DPictureBuffer> picture_buffer,
    std::unique_ptr<gpu::VideoImageRepresentation> shared_image_rep,
    scoped_refptr<gpu::ClientSharedImage> client_shared_image) {
  DCHECK(shared_image_rep);
  shared_image_rep_ = std::move(shared_image_rep);
  if (client_shared_image) {
    shared_image_ = std::move(client_shared_image);
  }
  std::move(picture_buffer_gpu_resource_init_done_cb_)
      .Run(std::move(picture_buffer));
}

DefaultD3DTextureWrapper::GpuResources::GpuResources(
    OnErrorCB on_error_cb,
    GetCommandBufferHelperCB get_helper_cb,
    const gfx::Size& size,
    const gfx::ColorSpace& color_space,
    viz::SharedImageFormat output_si_format,
    gpu::D3DAccessObject access_object,
    D3DTexture texture,
    size_t array_slice,
    scoped_refptr<media::D3DPictureBuffer> picture_buffer,
    GPUResourceInitCB gpu_resource_init_cb,
    const gpu::GpuDriverBugWorkarounds& workarounds) {
  CHECK(std::visit([](const auto& resource) { return !!resource; }, texture));
  CHECK(std::visit([](const auto& obj) { return !!obj; }, access_object));
  CHECK_EQ(std::holds_alternative<ComD3D11Texture2D>(texture),
           std::holds_alternative<ComD3D11Device>(access_object));

  helper_ = get_helper_cb.Run();
  if (!helper_) {
    std::move(on_error_cb)
        .Run(std::move(D3DStatus::Codes::kGetCommandBufferHelperFailed));
    return;
  }

  auto* shared_image_manager = helper_->GetSharedImageManager();

  // Usage flags to allow the display compositor to draw from it, video to
  // decode from it, and webgl/canvas to read from it.
  gpu::SharedImageUsageSet usage = gpu::SHARED_IMAGE_USAGE_VIDEO_DECODE |
                                   gpu::SHARED_IMAGE_USAGE_GLES2_READ |
                                   gpu::SHARED_IMAGE_USAGE_RASTER_READ |
                                   gpu::SHARED_IMAGE_USAGE_DISPLAY_READ;

  scoped_refptr<gpu::DXGISharedHandleState> dxgi_shared_handle_state;
  // For D3D11, the image is only thread-safe when the device is
  // multithread-protected. For D3D12, it's thread-safe whenever the dedicated
  // media thread is on; D3D12 command queues can be used from any thread.
  bool is_thread_safe =
      IsDedicatedMediaServiceThreadEnabled(gl::ANGLEImplementation::kD3D11);

  if (auto* d3d11_texture = std::get_if<ComD3D11Texture2D>(&texture)) {
    // The swapchain presenter currently only supports NV12 and P010 overlay,
    // with BGRA only as fallback when DWM continuously fails to overlay
    // submitted video. As a result, we should not allow overlay for
    // non-NV12/P010 formats which may cause chroma downsampling when blitting
    // into the back buffer. See https://crbugs.com/331679628 for more details.
    // Note: Scanout isn't set for D3D12 because of a lack of support in
    // swapchain presenter.
    // TODO(crbug.com/542565485): Add this flag for D3D12.
    if (output_si_format == viz::MultiPlaneFormat::kP010 ||
        output_si_format == viz::MultiPlaneFormat::kNV12) {
      usage |= gpu::SHARED_IMAGE_USAGE_SCANOUT;
    }

    D3D11_TEXTURE2D_DESC desc = {};
    (*d3d11_texture)->GetDesc(&desc);
    // Create shared handle for shareable output texture.
    if (desc.MiscFlags & D3D11_RESOURCE_MISC_SHARED_NTHANDLE) {
      ComDXGIResource1 dxgi_resource;
      HRESULT hr = d3d11_texture->As(&dxgi_resource);
      CHECK_EQ(hr, S_OK);

      if (!(workarounds.disable_sharing_nv12_from_d3d11_to_d3d12 &&
            output_si_format == viz::MultiPlaneFormat::kNV12)) {
        // WebGPU will potentially read directly from this texture.
        usage |= gpu::SHARED_IMAGE_USAGE_WEBGPU_READ;
      }

      HANDLE shared_handle = nullptr;
      hr = dxgi_resource->CreateSharedHandle(
          nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
          nullptr, &shared_handle);
      if (FAILED(hr)) {
        DLOG(ERROR) << "CreateSharedHandle failed with error " << std::hex
                    << hr;
        std::move(on_error_cb)
            .Run(std::move(D3DStatus::Codes::kCreateSharedHandleFailed));
        return;
      }

      dxgi_shared_handle_state =
          shared_image_manager->dxgi_shared_handle_manager()
              ->CreateAnonymousSharedHandleState(
                  base::win::ScopedHandle(shared_handle), *d3d11_texture);
    }

    const auto& video_device = std::get<ComD3D11Device>(access_object);
    Microsoft::WRL::ComPtr<ID3D11Multithread> multi_threaded;
    HRESULT hr = video_device.As(&multi_threaded);
    CHECK_EQ(hr, S_OK);

    // When |video_device| has multi-thread protection turned on, SkiaGraphite
    // is ensured to be enabled. However we don't need to enable locking on the
    // shared image if media service runs on main thread.
    is_thread_safe =
        is_thread_safe && multi_threaded->GetMultithreadProtected();
  } else {
    const auto& d3d12_resource = std::get<ComD3D12Resource>(texture);
    D3D12_RESOURCE_DESC d3d12_resource_desc = d3d12_resource->GetDesc();
    if (d3d12_resource_desc.Flags &
        D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS) {
      usage |= gpu::SHARED_IMAGE_USAGE_WEBGPU_READ;
    }
  }

  gpu::SharedImageInfo si_info{output_si_format, size, color_space, usage,
                               "VideoTexture"};
  scoped_refptr<gpu::GpuChannelSharedImageInterface>
      gpu_channel_shared_image_interface =
          helper_->GetSharedImageStub()->shared_image_interface();
  scoped_refptr<gpu::ClientSharedImage> shared_image;
  if (auto* d3d11_texture = std::get_if<ComD3D11Texture2D>(&texture)) {
    shared_image =
        gpu_channel_shared_image_interface->CreateSharedImageForD3D11Video(
            si_info, std::move(*d3d11_texture),
            std::move(dxgi_shared_handle_state), array_slice, is_thread_safe);
  } else {
    shared_image =
        gpu_channel_shared_image_interface->CreateSharedImageForD3D12Video(
            si_info, std::move(std::get<ComD3D12Resource>(texture)),
            array_slice, is_thread_safe);
  }
  if (!shared_image) {
    std::move(on_error_cb)
        .Run(std::move(D3DStatus::Codes::kCreateSharedImageFailed));
    return;
  }

  auto* memory_type_tracker = helper_->GetMemoryTypeTracker();
  std::unique_ptr<gpu::VideoImageRepresentation> shared_image_rep =
      shared_image_manager->ProduceVideo(std::move(access_object),
                                         shared_image->mailbox(),
                                         memory_type_tracker);
  if (!shared_image_rep) {
    std::move(on_error_cb)
        .Run(D3DStatus::Codes::kProduceVideoDecodeImageRepresentationFailed);
    shared_image_ = nullptr;
    return;
  }

  std::move(gpu_resource_init_cb)
      .Run(std::move(picture_buffer), std::move(shared_image_rep),
           std::move(shared_image));
}

DefaultD3DTextureWrapper::GpuResources::~GpuResources() = default;

}  // namespace media
