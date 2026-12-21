// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/windows/d3d12_video_decoder_backend.h"

#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/types/expected.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "gpu/config/gpu_driver_bug_workarounds.h"
#include "media/base/decoder.h"
#include "media/base/media_log.h"
#include "media/base/video_codecs.h"
#include "media/base/video_decoder_config.h"
#include "media/base/video_types.h"
#include "media/gpu/windows/d3d11_texture_selector.h"
#include "media/gpu/windows/d3d12_video_decoder_wrapper.h"
#include "media/gpu/windows/d3d_decoder_configurator.h"
#include "media/gpu/windows/d3d_picture_buffer.h"
#include "media/gpu/windows/d3d_status.h"
#include "media/gpu/windows/d3d_texture_wrapper.h"
#include "media/gpu/windows/format_utils.h"
#include "media/gpu/windows/supported_profile_helpers.h"
#include "media/media_buildflags.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/geometry/size.h"

namespace media {

D3D12VideoDecoderBackend::D3D12VideoDecoderBackend() = default;

D3D12VideoDecoderBackend::~D3D12VideoDecoderBackend() = default;

std::vector<SupportedVideoDecoderConfig>
D3D12VideoDecoderBackend::GetSupportedVideoDecoderConfigs(
    const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
    GetD3DDeviceCB get_d3d_device_cb) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // TODO(crbug.com/542565485): Support copying decoder output textures via
  // D3D12 video processor when `disable_dxgi_zero_copy_video` is set.
  if (gpu_workarounds.disable_d3d11_video_decoder ||
      gpu_workarounds.disable_dxgi_zero_copy_video) {
    return {};
  }

  ComUnknown d3d_device = get_d3d_device_cb.Run(D3DVersion::kD3D12);
  if (!d3d_device) {
    return {};
  }

  ComD3D12Device d3d12_device;
  CHECK_EQ(d3d_device.As(&d3d12_device), S_OK);
  SupportedResolutionRangeMap supported_resolutions =
      GetSupportedD3D12VideoDecoderResolutions(d3d12_device, gpu_workarounds);
  // TODO(crbug.com/542565485): Support format conversion via D3D12 video
  // processor to re-enable 4:2:2/4:4:4/12-bit profiles.
  supported_resolutions.erase(AV1PROFILE_PROFILE_HIGH);
  supported_resolutions.erase(AV1PROFILE_PROFILE_PRO);
  supported_resolutions.erase(HEVCPROFILE_REXT);
  return BuildSupportedVideoDecoderConfigs(supported_resolutions);
}

D3DStatus D3D12VideoDecoderBackend::AcquireDeviceResources(
    GetD3DDeviceCB get_d3d_device_cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  ComUnknown d3d_device = get_d3d_device_cb.Run(D3DVersion::kD3D12);
  if (!d3d_device) {
    return {D3DStatus::Codes::kUnsupportedFeatureLevel,
            "Cannot create D3D12Device"};
  }
  ComD3D12Device device;
  CHECK_EQ(d3d_device.As(&device), S_OK);
  if (device_ == device && command_queue_) {
    return D3DStatus::Codes::kOk;
  }

  ComD3D12VideoDevice video_device;
  HRESULT hr = device.As(&video_device);
  if (FAILED(hr)) {
    return {D3DStatus::Codes::kFailedToGetVideoDevice,
            "Cannot create D3D12VideoDevice", hr};
  }

  // TODO(crbug.com/40233230): Share the command queue across video decoders.
  ComD3D12CommandQueue command_queue;
  D3D12_COMMAND_QUEUE_DESC command_queue_desc{
      D3D12_COMMAND_LIST_TYPE_VIDEO_DECODE};
  hr = device->CreateCommandQueue(&command_queue_desc,
                                  IID_PPV_ARGS(&command_queue));
  if (FAILED(hr)) {
    return {D3DStatus::Codes::kFailedToGetDeviceContext,
            "D3D12Device CreateCommandQueue failed", hr};
  }
  CHECK(command_queue);

  device_ = std::move(device);
  video_device_ = std::move(video_device);
  command_queue_ = std::move(command_queue);
  return D3DStatus::Codes::kOk;
}

void D3D12VideoDecoderBackend::LogDecoderAdapterInfo(MediaLog* media_log) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!device_) {
    return;
  }

  const LUID luid = device_->GetAdapterLuid();
  MEDIA_LOG(INFO, media_log) << "Selected D3D12VideoDecoder adapter LUID:{"
                             << luid.HighPart << ", " << luid.LowPart << "}";
}

base::expected<std::unique_ptr<D3DDecoderConfigurator>, D3DStatus>
D3D12VideoDecoderBackend::CreateDecoderConfigurator(
    uint8_t bit_depth,
    const VideoDecoderConfig& config,
    VideoChromaSampling chroma_sampling,
    MediaLog* media_log) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  auto decoder_configurator = D3DDecoderConfigurator::CreateForD3D12(
      config, bit_depth, chroma_sampling, media_log, device_);
  if (!decoder_configurator) {
    return base::unexpected(D3DStatus::Codes::kDecoderUnsupportedProfile);
  }
  return decoder_configurator;
}

base::expected<std::unique_ptr<TextureSelector>, D3DStatus>
D3D12VideoDecoderBackend::CreateTextureSelector(
    D3DDecoderConfigurator* decoder_configurator,
    const VideoDecoderConfig&,
    const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
    bool use_shared_handle,
    MediaLog* media_log) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(decoder_configurator);

  // TODO(crbug.com/542565485): Support copying decoder output textures via
  // D3D12 video processor when `disable_dxgi_zero_copy_video` is set.
  if (gpu_workarounds.disable_dxgi_zero_copy_video) {
    return base::unexpected(
        D3DStatus{D3DStatus::Codes::kCreateTextureSelectorFailed,
                  "D3D12 backend requires zero-copy video"});
  }

  const DXGI_FORMAT format = decoder_configurator->TextureFormat();
  VideoPixelFormat pixel_format;
  viz::SharedImageFormat si_format;
  switch (format) {
    case DXGI_FORMAT_NV12:
      pixel_format = PIXEL_FORMAT_NV12;
      si_format = viz::MultiPlaneFormat::kNV12;
      break;
    case DXGI_FORMAT_P010:
      pixel_format = PIXEL_FORMAT_P010LE;
      si_format = viz::MultiPlaneFormat::kP010;
      break;
    default:
      MEDIA_LOG(ERROR, media_log)
          << "D3D12VideoDecoder cannot convert output format "
          << DxgiFormatToString(format);
      return base::unexpected(
          D3DStatus{D3DStatus::Codes::kCreateTextureSelectorFailed,
                    "D3D12 backend cannot convert output format"});
  }

  MEDIA_LOG(INFO, media_log)
      << "D3D12VideoDecoder: Selected " << DxgiFormatToString(format);
  return std::make_unique<TextureSelector>(
      pixel_format, si_format, /*video_device=*/nullptr,
      /*device_context=*/nullptr, use_shared_handle, gpu_workarounds);
}

base::expected<std::unique_ptr<D3DVideoDecoderWrapper>, D3DStatus>
D3D12VideoDecoderBackend::CreateVideoDecoderWrapper(
    GetD3DDeviceCB,
    D3DDecoderConfigurator* decoder_configurator,
    const VideoDecoderConfig& config,
    uint8_t bit_depth,
    VideoChromaSampling chroma_sampling,
    int max_decode_requests,
    const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
    MediaLog* media_log) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(decoder_configurator);
  CHECK(video_device_);
  CHECK(command_queue_);

  MEDIA_LOG(INFO, media_log) << "D3DVideoDecoder is using native D3D12 backend";
  return D3D12VideoDecoderWrapper::Create(
      media_log, video_device_, decoder_configurator->TextureFormat(), config,
      bit_depth, chroma_sampling, max_decode_requests, gpu_workarounds,
      command_queue_);
}

std::unique_ptr<D3DTextureWrapper>
D3D12VideoDecoderBackend::CreateOutputTextureWrapper(
    TextureSelector* texture_selector,
    const gfx::ColorSpace& color_space,
    const gfx::Size& size,
    const gpu::GpuDriverBugWorkarounds& gpu_workarounds) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(texture_selector);
  CHECK(command_queue_);
  return std::make_unique<DefaultD3DTextureWrapper>(
      size, color_space, texture_selector->OutputSharedImageFormat(),
      command_queue_, gpu_workarounds);
}

base::expected<scoped_refptr<D3DPictureBuffer>, D3DStatus>
D3D12VideoDecoderBackend::CreateAndInitPictureBuffer(
    const gfx::Size& size,
    uint32_t /*array_size*/,
    size_t array_slice,
    size_t picture_index,
    bool use_single_video_decoder_texture,
    std::unique_ptr<D3DTextureWrapper> texture_wrapper,
    D3DDecoderConfigurator* decoder_configurator,
    TextureSelector*,
    scoped_refptr<base::SequencedTaskRunner> decoder_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner,
    base::RepeatingCallback<scoped_refptr<CommandBufferHelper>()> get_helper_cb,
    MediaLog* media_log,
    base::OnceCallback<void(scoped_refptr<D3DPictureBuffer>)> init_done_cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(texture_wrapper);
  CHECK(use_single_video_decoder_texture);
  CHECK_EQ(array_slice, 0u);

  auto resource_result =
      CreateD3D12OutputResource(size, decoder_configurator, media_log);
  if (!resource_result.has_value()) {
    return base::unexpected(std::move(resource_result).error().AddHere());
  }

  auto picture_buffer = base::MakeRefCounted<D3D12PictureBufferImpl>(
      std::move(decoder_task_runner), std::move(resource_result).value(),
      array_slice, std::move(texture_wrapper), size, picture_index);
  // Keep the decoder idle until GPU-side shared-image initialization finishes.
  // `add_client_use()` must precede InitD3D12() so `init_done_cb`'s
  // `remove_client_use()` cannot underflow the count if InitD3D12() fails
  // after posting GPU-thread work.
  picture_buffer->add_client_use();
  D3DStatus result = picture_buffer->InitD3D12(
      std::move(gpu_task_runner), std::move(get_helper_cb), media_log->Clone(),
      std::move(init_done_cb));
  if (!result.is_ok()) {
    MEDIA_LOG(ERROR, media_log) << "Failed to initialize D3D12 picture buffer";
    return base::unexpected(std::move(result).AddHere());
  }

  return scoped_refptr<D3DPictureBuffer>(std::move(picture_buffer));
}

void D3D12VideoDecoderBackend::ReleaseResources() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Each D3D12 picture buffer owns its own resource (no cached array texture)
  // and D3D12 has no immediate device context to flush.
}

bool D3D12VideoDecoderBackend::ShouldUseDXVADeviceForHEVCRangeExtension(
    const VideoDecoderConfig& config) const {
#if BUILDFLAG(ENABLE_HEVC_PARSER_AND_HW_DECODER)
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return config.profile() == HEVCPROFILE_REXT;
#else
  return false;
#endif
}

VideoDecoderType D3D12VideoDecoderBackend::GetDecoderType() const {
  return VideoDecoderType::kD3D12;
}

base::expected<ComD3D12Resource, D3DStatus>
D3D12VideoDecoderBackend::CreateD3D12OutputResource(
    const gfx::Size& size,
    D3DDecoderConfigurator* decoder_configurator,
    MediaLog* media_log) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(device_);
  CHECK(decoder_configurator);

  // TODO(crbug.com/542565485): Handle HEIGHT_ALIGNMENT_MULTIPLE_32_REQUIRED
  // and REFERENCE_ONLY_ALLOCATIONS_REQUIRED decode configuration flags.
  D3D12_HEAP_PROPERTIES heap_properties{.Type = D3D12_HEAP_TYPE_DEFAULT};
  D3D12_RESOURCE_DESC desc{
      .Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
      .Alignment = 0,
      .Width = static_cast<UINT64>(size.width()),
      .Height = static_cast<UINT>(size.height()),
      .DepthOrArraySize = 1,
      .MipLevels = 1,
      .Format = decoder_configurator->TextureFormat(),
      .SampleDesc = {.Count = 1, .Quality = 0},
      .Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN,
      .Flags = D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS,
  };

  ComD3D12Resource resource;
  HRESULT hr = device_->CreateCommittedResource(
      &heap_properties, D3D12_HEAP_FLAG_SHARED, &desc,
      D3D12_RESOURCE_STATE_COMMON, /*pOptimizedClearValue=*/nullptr,
      IID_PPV_ARGS(&resource));
  if (FAILED(hr)) {
    MEDIA_LOG(ERROR, media_log)
        << "CreateCommittedResource for D3D12 video decoder output texture "
           "failed: "
        << logging::SystemErrorCodeToString(hr) << " size=" << size.ToString()
        << " format="
        << DxgiFormatToString(decoder_configurator->TextureFormat());
    return base::unexpected(
        D3DStatus{D3DStatus::Codes::kCreateDecoderOutputTextureFailed, hr});
  }
  hr = resource->SetName(L"D3D12Decoder_Output");
  if (FAILED(hr)) {
    MEDIA_LOG(ERROR, media_log)
        << "SetName for D3D12 video decoder output texture failed: "
        << logging::SystemErrorCodeToString(hr);
    return base::unexpected(
        D3DStatus{D3DStatus::Codes::kCreateDecoderOutputTextureFailed, hr});
  }
  return resource;
}

}  // namespace media
