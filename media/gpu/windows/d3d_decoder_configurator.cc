// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/windows/d3d_decoder_configurator.h"

#include <d3d11.h>
#include <d3d9.h>
#include <dxva2api.h>

#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/function_ref.h"
#include "media/base/media_log.h"
#include "media/base/media_switches.h"
#include "media/base/video_codecs.h"
#include "media/base/win/mf_helpers.h"
#include "media/gpu/windows/av1_guids.h"
#include "media/gpu/windows/d3d12_helpers.h"
#include "media/gpu/windows/d3d_status.h"
#include "media/gpu/windows/supported_profile_helpers.h"
#include "media/media_buildflags.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gl/direct_composition_support.h"

namespace media {

namespace {

GUID GetD3D11DecoderGUID(const VideoCodecProfile& profile,
                         uint8_t bit_depth,
                         VideoChromaSampling chroma_sampling,
                         ComD3D11Device device) {
  switch (profile) {
    case H264PROFILE_BASELINE:
    case H264PROFILE_MAIN:
    case H264PROFILE_EXTENDED:
    case H264PROFILE_HIGH:
      return D3D11_DECODER_PROFILE_H264_VLD_NOFGT;
    case VP9PROFILE_PROFILE0:
      return D3D11_DECODER_PROFILE_VP9_VLD_PROFILE0;
    case VP9PROFILE_PROFILE2:
      return D3D11_DECODER_PROFILE_VP9_VLD_10BIT_PROFILE2;
    case AV1PROFILE_PROFILE_MAIN:
      return DXVA_ModeAV1_VLD_Profile0;
    case AV1PROFILE_PROFILE_HIGH:
      return DXVA_ModeAV1_VLD_Profile1;
    case AV1PROFILE_PROFILE_PRO:
      return DXVA_ModeAV1_VLD_Profile2;
#if BUILDFLAG(ENABLE_HEVC_PARSER_AND_HW_DECODER)
    // Per DirectX Video Acceleration Specification for High Efficiency Video
    // Coding - 7.4, DXVA_ModeHEVC_VLD_Main GUID can be used for both main and
    // main still picture profile.
    case HEVCPROFILE_MAIN:
    case HEVCPROFILE_MAIN_STILL_PICTURE:
      return D3D11_DECODER_PROFILE_HEVC_VLD_MAIN;
    case HEVCPROFILE_MAIN10:
      return D3D11_DECODER_PROFILE_HEVC_VLD_MAIN10;
    case HEVCPROFILE_REXT:
      return GetHEVCRangeExtensionGUID(
          bit_depth, chroma_sampling,
          SupportsHEVCRangeExtensionDXVAProfile(device));
#endif  // BUILDFLAG(ENABLE_HEVC_PARSER_AND_HW_DECODER)
    default:
      return {};
  }
}

// Returns the default output format for `bit_depth` and `chroma_sampling`, or
// DXGI_FORMAT_UNKNOWN if they are unsupported.
DXGI_FORMAT GetDefaultOutputFormat(uint8_t bit_depth,
                                   VideoChromaSampling chroma_sampling,
                                   MediaLog* media_log) {
  const DXGI_FORMAT format = GetOutputDXGIFormat(bit_depth, chroma_sampling);
  if (format == DXGI_FORMAT_UNKNOWN) {
    MEDIA_LOG(WARNING, media_log)
        << "D3DVideoDecoder does not support bit depth "
        << base::strict_cast<int>(bit_depth)
        << " with chroma subsampling format "
        << VideoChromaSamplingToString(chroma_sampling);
  }
  return format;
}

// Returns the output format for `decoder_guid`, starting from
// `decoder_dxgi_format` (which must not be DXGI_FORMAT_UNKNOWN), or
// DXGI_FORMAT_UNKNOWN if `decoder_guid` is unsupported. `get_vendor_id` is
// only called when the GPU vendor affects the output format.
DXGI_FORMAT GetDecoderOutputFormat(const VideoDecoderConfig& config,
                                   uint8_t bit_depth,
                                   VideoChromaSampling chroma_sampling,
                                   DXGI_FORMAT decoder_dxgi_format,
                                   const GUID& decoder_guid,
                                   base::FunctionRef<UINT()> get_vendor_id,
                                   MediaLog* media_log) {
  CHECK_NE(decoder_dxgi_format, DXGI_FORMAT_UNKNOWN);
  if (decoder_guid == GUID()) {
    if (config.profile() == HEVCPROFILE_REXT) {
      MEDIA_LOG(INFO, media_log)
          << "D3DVideoDecoder does not support HEVC range extension "
          << config.codec() << " with chroma subsampling format "
          << VideoChromaSamplingToString(chroma_sampling) << " and bit depth "
          << base::strict_cast<int>(bit_depth);
    } else {
      MEDIA_LOG(INFO, media_log)
          << "D3DVideoDecoder does not support codec " << config.codec();
    }
    return DXGI_FORMAT_UNKNOWN;
  }

  // Note that D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN12 and
  // D3D12_VIDEO_DECODE_PROFILE_AV1_PROFILE1 have the same GUID values as
  // DXVA_ModeHEVC_VLD_Main12 and DXVA_ModeAV1_VLD_Profile1 respectively, so
  // the following assignments work for D3D11 and D3D12.
#if BUILDFLAG(ENABLE_HEVC_PARSER_AND_HW_DECODER)
  if (decoder_guid == DXVA_ModeHEVC_VLD_Main12) {
    constexpr UINT kNVIDIADeviceId = 0x10DE;
    if (get_vendor_id() == kNVIDIADeviceId) {
      // NVIDIA driver requires output format to be P010 for HEVC 12b420 range
      // extension profile.
      decoder_dxgi_format = DXGI_FORMAT_P010;
    }
  }
#endif  // BUILDFLAG(ENABLE_HEVC_PARSER_AND_HW_DECODER)
  if (decoder_guid == DXVA_ModeAV1_VLD_Profile1) {
    // AV1 profile 1 is YUV 4:4:4 only.
    if (bit_depth == 8) {
      decoder_dxgi_format = DXGI_FORMAT_AYUV;
    } else if (bit_depth == 10) {
      decoder_dxgi_format = DXGI_FORMAT_Y410;
    }
  }

  MEDIA_LOG(INFO, media_log)
      << "D3DVideoDecoder is using " << GetProfileName(config.profile())
      << " / " << VideoChromaSamplingToString(chroma_sampling);

  return decoder_dxgi_format;
}

}  // namespace

D3DDecoderConfigurator::D3DDecoderConfigurator(
    DXGI_FORMAT decoder_output_dxgifmt,
    GUID decoder_guid,
    gfx::Size coded_size,
    bool supports_swap_chain)
    : dxgi_format_(decoder_output_dxgifmt),
      decoder_guid_(decoder_guid),
      supports_swap_chain_(supports_swap_chain) {
  SetUpD3D11DecoderDescriptor(coded_size);
  SetUpD3D11TextureDescriptor();
}

D3DDecoderConfigurator::D3DDecoderConfigurator(
    DXGI_FORMAT decoder_output_dxgifmt,
    GUID decoder_guid)
    : dxgi_format_(decoder_output_dxgifmt),
      decoder_guid_(decoder_guid),
      supports_swap_chain_(false) {}

// static
std::unique_ptr<D3DDecoderConfigurator> D3DDecoderConfigurator::CreateForD3D11(
    const VideoDecoderConfig& config,
    uint8_t bit_depth,
    VideoChromaSampling chroma_sampling,
    MediaLog* media_log,
    ComD3D11Device device) {
  DXGI_FORMAT decoder_dxgi_format =
      GetDefaultOutputFormat(bit_depth, chroma_sampling, media_log);
  if (decoder_dxgi_format == DXGI_FORMAT_UNKNOWN) {
    return nullptr;
  }

  const GUID decoder_guid =
      GetD3D11DecoderGUID(config.profile(), bit_depth, chroma_sampling, device);
  decoder_dxgi_format = GetDecoderOutputFormat(
      config, bit_depth, chroma_sampling, decoder_dxgi_format, decoder_guid,
      [&device]() -> UINT {
        ComDXGIDevice dxgi_device;
        if (device && SUCCEEDED(device.As(&dxgi_device))) {
          return GetGPUVendorID(dxgi_device);
        }
        return 0;
      },
      media_log);
  if (decoder_dxgi_format == DXGI_FORMAT_UNKNOWN) {
    return nullptr;
  }

  // Whether the decode swap chain is supported on this device. Note that the
  // shared handle decision is not known here; decoder swap chains do not
  // support shared resources (https://crbug.com/911847), so shared handle
  // textures take precedence in CreateD3D11OutputTexture() when it is set.
  const bool supports_nv12_decode_swap_chain =
      gl::DirectCompositionDecodeSwapChainSupported();

  return std::make_unique<D3DDecoderConfigurator>(
      decoder_dxgi_format, decoder_guid, config.coded_size(),
      supports_nv12_decode_swap_chain);
}

// static
std::unique_ptr<D3DDecoderConfigurator> D3DDecoderConfigurator::CreateForD3D12(
    const VideoDecoderConfig& config,
    uint8_t bit_depth,
    VideoChromaSampling chroma_sampling,
    MediaLog* media_log,
    ComD3D12Device device) {
  DXGI_FORMAT decoder_dxgi_format =
      GetDefaultOutputFormat(bit_depth, chroma_sampling, media_log);
  if (decoder_dxgi_format == DXGI_FORMAT_UNKNOWN) {
    return nullptr;
  }

  const GUID decoder_guid =
      GetD3D12VideoDecodeGUID(config.profile(), bit_depth, chroma_sampling);
  decoder_dxgi_format = GetDecoderOutputFormat(
      config, bit_depth, chroma_sampling, decoder_dxgi_format, decoder_guid,
      [&device]() { return GetGPUVendorID(device); }, media_log);
  if (decoder_dxgi_format == DXGI_FORMAT_UNKNOWN) {
    return nullptr;
  }

  return std::make_unique<D3DDecoderConfigurator>(decoder_dxgi_format,
                                                  decoder_guid);
}

bool D3DDecoderConfigurator::SupportsD3D11Device(
    ComD3D11VideoDevice1 video_device) {
  for (UINT i = video_device->GetVideoDecoderProfileCount(); i--;) {
    GUID profile = {};
    if (SUCCEEDED(video_device->GetVideoDecoderProfile(i, &profile))) {
      if (profile == decoder_guid_) {
        return true;
      }
    }
  }
  return false;
}

base::expected<ComD3D11Texture2D, D3DStatus>
D3DDecoderConfigurator::CreateD3D11OutputTexture(ComD3D11Device device,
                                                 gfx::Size size,
                                                 uint32_t array_size,
                                                 bool use_shared_handle) {
  output_texture_desc_.Width = size.width();
  output_texture_desc_.Height = size.height();
  output_texture_desc_.ArraySize = array_size;

  if (use_shared_handle) {
    // Update the decoder output texture usage to support shared handle
    // if required. Decoder swap chains do not support shared resources
    // (https://crbug.com/911847), so the swap chain cannot be used for this
    // texture. The shared handle decision is not known when the configurator
    // is created, so it is applied here instead.
    output_texture_desc_.MiscFlags =
        D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED;
  } else if (supports_swap_chain_) {
    // Decode swap chains do not support shared resources.
    // TODO(sunnyps): Find a workaround for when the decoder moves to its own
    // thread and D3D device.  See https://crbug.com/911847
    // TODO(liberato): This depends on the configuration of the TextureSelector,
    // to some degree. We should unset the flag only if it's binding and the
    // decode swap chain is supported, as Intel driver is buggy on Gen9 and
    // older devices without the flag. See https://crbug.com/1107403
    output_texture_desc_.MiscFlags = 0;
  } else {
    // Create non-shareable texture for d3d11 video decoder.
    output_texture_desc_.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
  }

  ComD3D11Texture2D texture;
  HRESULT hr =
      device->CreateTexture2D(&output_texture_desc_, nullptr, &texture);
  if (FAILED(hr)) {
    return base::unexpected(
        D3DStatus{D3DStatus::Codes::kCreateDecoderOutputTextureFailed, hr});
  }
  hr = SetDebugName(texture.Get(), "D3D11Decoder_ConfiguratorOutput");
  if (FAILED(hr)) {
    return base::unexpected(
        D3DStatus{D3DStatus::Codes::kCreateDecoderOutputTextureFailed, hr});
  }
  return texture;
}

// private
void D3DDecoderConfigurator::SetUpD3D11DecoderDescriptor(
    const gfx::Size& coded_size) {
  decoder_desc_ = {};
  decoder_desc_.Guid = decoder_guid_;
  decoder_desc_.SampleWidth = coded_size.width();
  decoder_desc_.SampleHeight = coded_size.height();
  decoder_desc_.OutputFormat = dxgi_format_;
}

// private
void D3DDecoderConfigurator::SetUpD3D11TextureDescriptor() {
  output_texture_desc_ = {};
  output_texture_desc_.MipLevels = 1;
  output_texture_desc_.Format = dxgi_format_;
  output_texture_desc_.SampleDesc.Count = 1;
  output_texture_desc_.Usage = D3D11_USAGE_DEFAULT;
  output_texture_desc_.BindFlags =
      D3D11_BIND_DECODER | D3D11_BIND_SHADER_RESOURCE;
}

}  // namespace media
