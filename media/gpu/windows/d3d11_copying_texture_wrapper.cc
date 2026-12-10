// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/windows/d3d11_copying_texture_wrapper.h"

#include <d3d11.h>

#include <variant>

#include "base/check.h"
#include "gpu/config/gpu_driver_bug_workarounds.h"
#include "media/base/video_types.h"
#include "media/gpu/windows/d3d_picture_buffer.h"
#include "media/gpu/windows/format_utils.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/color_space_win.h"

namespace media {
namespace {

DXGI_FORMAT GetDxgiFormat(ID3D11Texture2D* texture) {
  if (!texture) {
    return DXGI_FORMAT_UNKNOWN;
  }
  D3D11_TEXTURE2D_DESC desc = {};
  texture->GetDesc(&desc);
  return desc.Format;
}

// NVIDIA's video processor zeros YUV->YUV copies for some BT.2020 DXGI
// color spaces (PQ / G2084, and G22 with left chroma siting) but still
// reports success. HDR 422/444 copies only change the pixel format
// (Y416 -> P010, etc.) -- color space stays the same on both sides.
// Feed the processor BT.2020 G22 top-left for those copies so we get
// pixels.
bool ShouldUseG22TopLeftForYuvCopy(
    DXGI_COLOR_SPACE_TYPE input_color_space,
    DXGI_COLOR_SPACE_TYPE output_color_space,
    DXGI_FORMAT input_format,
    DXGI_FORMAT output_format,
    const gpu::GpuDriverBugWorkarounds& workarounds) {
  if (!workarounds.use_g22_topleft_color_space_for_yuv_vp ||
      !IsYuvDxgiFormat(input_format) || !IsYuvDxgiFormat(output_format) ||
      input_color_space != output_color_space) {
    return false;
  }

  switch (input_color_space) {
    case DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_LEFT_P2020:
    case DXGI_COLOR_SPACE_YCBCR_STUDIO_G2084_TOPLEFT_P2020:
    case DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P2020:
    case DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P2020:
      return true;
    default:
      return false;
  }
}

}  // namespace

// TODO(tmathmeyer) What D3D11 Resources do we need to do the copying?
CopyingTexture2DWrapper::CopyingTexture2DWrapper(
    const gfx::Size& size,
    const gfx::ColorSpace& input_color_space,
    const gfx::ColorSpace& output_color_space,
    std::unique_ptr<D3DTextureWrapper> output_wrapper,
    scoped_refptr<VideoProcessorProxy> processor,
    ComD3D11Texture2D output_texture,
    gpu::GpuDriverBugWorkarounds workarounds)
    : size_(size),
      input_color_space_(input_color_space),
      output_color_space_(output_color_space),
      workarounds_(std::move(workarounds)),
      video_processor_(std::move(processor)),
      output_texture_wrapper_(std::move(output_wrapper)),
      output_texture_(std::move(output_texture)) {}

CopyingTexture2DWrapper::~CopyingTexture2DWrapper() = default;

// Copy path doesn't need to sync until calling VideoProcessorBlt.
D3DStatus CopyingTexture2DWrapper::BeginSharedImageAccess() {
  return D3DStatus::Codes::kOk;
}

D3DStatus CopyingTexture2DWrapper::ProcessTexture(
    scoped_refptr<gpu::ClientSharedImage>& shared_image_dest,
    scoped_refptr<gfx::D3DSharedFence> decode_fence) {
  if (decode_fence) {
    ComD3D11Device device;
    texture_->GetDevice(&device);
    if (!decode_fence->WaitD3D11(std::move(device))) {
      return {D3DStatus::Codes::kWaitForFenceFailed,
              "Failed to wait for the decode fence before copying"};
    }
  }

  // Acquire keyed mutex for VideoProcessorBlt ops.
  D3DStatus status = output_texture_wrapper_->BeginSharedImageAccess();
  if (!status.is_ok()) {
    return status;
  }

  D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC output_view_desc = {
      D3D11_VPOV_DIMENSION_TEXTURE2D};
  output_view_desc.Texture2D.MipSlice = 0;
  ComD3D11VideoProcessorOutputView output_view;
  HRESULT hr = video_processor_->CreateVideoProcessorOutputView(
      output_texture_.Get(), &output_view_desc, &output_view);
  if (!SUCCEEDED(hr)) {
    return {D3DStatus::Codes::kCreateVideoProcessorOutputViewFailed, hr};
  }

  D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC input_view_desc = {0};
  input_view_desc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
  input_view_desc.Texture2D.ArraySlice = array_slice_;
  input_view_desc.Texture2D.MipSlice = 0;
  ComD3D11VideoProcessorInputView input_view;
  hr = video_processor_->CreateVideoProcessorInputView(
      texture_.Get(), &input_view_desc, &input_view);
  if (!SUCCEEDED(hr)) {
    return {D3DStatus::Codes::kCreateVideoProcessorInputViewFailed};
  }

  D3D11_VIDEO_PROCESSOR_STREAM streams = {0};
  streams.Enable = TRUE;
  streams.pInputSurface = input_view.Get();

  hr = video_processor_->VideoProcessorBlt(output_view.Get(),
                                           0,  // output_frameno
                                           1,  // stream_count
                                           &streams);
  if (!SUCCEEDED(hr)) {
    return {D3DStatus::Codes::kVideoProcessorBltFailed, hr};
  }

  return output_texture_wrapper_->ProcessTexture(shared_image_dest,
                                                 /*decode_fence=*/nullptr);
}

const gfx::Size& CopyingTexture2DWrapper::GetSize() const {
  return size_;
}

D3DStatus CopyingTexture2DWrapper::Init(
    scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner,
    GetCommandBufferHelperCB get_helper_cb,
    D3DTexture texture,
    size_t array_slice,
    scoped_refptr<media::D3DPictureBuffer> picture_buffer,
    PictureBufferGPUResourceInitDoneCB
        picture_buffer_gpu_resource_init_done_cb) {
  CHECK(std::holds_alternative<ComD3D11Texture2D>(texture))
      << "CopyingTexture2DWrapper only supports D3D11 textures";
  auto result = video_processor_->Init(size_.width(), size_.height());
  if (!result.is_ok())
    return std::move(result).AddHere();

  // Remember the texture + array_slice so later, ProcessTexture can still use
  // it.
  texture_ = std::get<ComD3D11Texture2D>(std::move(texture));
  array_slice_ = array_slice;

  DXGI_COLOR_SPACE_TYPE input_color_space =
      gfx::ColorSpaceWin::GetDXGIColorSpace(input_color_space_);
  DXGI_COLOR_SPACE_TYPE output_color_space =
      gfx::ColorSpaceWin::GetDXGIColorSpace(output_color_space_);
  if (ShouldUseG22TopLeftForYuvCopy(
          input_color_space, output_color_space, GetDxgiFormat(texture_.Get()),
          GetDxgiFormat(output_texture_.Get()), workarounds_)) {
    input_color_space = output_color_space =
        DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_TOPLEFT_P2020;
  }
  video_processor_->SetStreamColorSpace(input_color_space);
  video_processor_->SetOutputColorSpace(output_color_space);

  return output_texture_wrapper_->Init(
      std::move(gpu_task_runner), std::move(get_helper_cb), output_texture_,
      /*array_slice=*/0, std::move(picture_buffer),
      std::move(picture_buffer_gpu_resource_init_done_cb));
}

}  // namespace media
