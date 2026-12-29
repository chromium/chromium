// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/mojo/services/gpu_mojo_media_client.h"

#include <d3d11.h>
#include <d3d12.h>
#include <wrl.h>

#include <optional>

#include "base/feature_list.h"
#include "base/files/file_util.h"
#include "base/path_service.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/threading/thread_restrictions.h"
#include "base/win/windows_version.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "gpu/ipc/service/gpu_channel.h"
#include "gpu/ipc/service/gpu_channel_manager.h"
#include "media/base/audio_decoder.h"
#include "media/base/media_switches.h"
#include "media/base/offloading_audio_encoder.h"
#include "media/base/win/media_foundation_package_runtime_locator.h"
#include "media/base/win/mf_feature_checks.h"
#include "media/base/win/mf_initializer.h"
#include "media/filters/win/media_foundation_audio_decoder.h"
#include "media/gpu/ipc/service/media_gpu_channel_manager.h"
#include "media/gpu/windows/d3d12_helpers.h"
#include "media/gpu/windows/d3d_video_decoder.h"
#include "media/gpu/windows/mf_audio_encoder.h"
#include "media/gpu/windows/supported_profile_helpers.h"
#include "ui/gl/gl_features.h"

namespace media {

class GpuMojoMediaClientWin final : public GpuMojoMediaClient {
 public:
  GpuMojoMediaClientWin(GpuMojoMediaClientTraits& traits)
      : GpuMojoMediaClientWin(
            // Grab SharedContextState before `traits` is consumed by
            // GpuMojoMediaClient().
            traits.media_gpu_channel_manager
                ? traits.media_gpu_channel_manager->GetSharedContextState()
                : nullptr,
            traits) {}

  ~GpuMojoMediaClientWin() final = default;

 protected:
  std::unique_ptr<VideoDecoder> CreatePlatformVideoDecoder(
      VideoDecoderTraits& traits) final {
    if (gpu_workarounds_.disable_d3d11_video_decoder || !d3d_version_) {
      return nullptr;
    }

    return D3DVideoDecoder::Create(
        gpu_task_runner_, gpu_scheduler_, traits.media_log->Clone(),
        gpu_workarounds_, traits.get_command_buffer_stub_cb,
        GetD3DDeviceCallback(), traits.get_cached_configs_cb.Run(),
        *d3d_version_);
  }

  std::unique_ptr<AudioEncoder> CreatePlatformAudioEncoder(
      scoped_refptr<base::SequencedTaskRunner> task_runner) final {
    auto encoding_runner = base::ThreadPool::CreateCOMSTATaskRunner({});
    auto mf_encoder = std::make_unique<MFAudioEncoder>(encoding_runner);
    return std::make_unique<OffloadingAudioEncoder>(std::move(mf_encoder),
                                                    std::move(encoding_runner),
                                                    std::move(task_runner));
  }

  std::optional<SupportedAudioDecoderConfigs>
  GetPlatformSupportedAudioDecoderConfigs() final {
    SupportedAudioDecoderConfigs audio_configs;

#if BUILDFLAG(ENABLE_PLATFORM_AC4_AUDIO)
    if (FindMediaFoundationPackageDecoder(AudioCodec::kAC4)) {
      audio_configs.emplace_back(AudioCodec::kAC4, AudioCodecProfile::kUnknown);
    }
#endif  // BUILDFLAG(ENABLE_PLATFORM_AC4_AUDIO)

#if BUILDFLAG(ENABLE_PLATFORM_AC3_EAC3_AUDIO)
    // MS preloaded Dolby's AC3,EAC3 decoder into Windows image, but from
    // Windows 11 build 25992, all of them will be removed and provided by Dolby
    // as codec packs.
    // Preloaded decoder dll is placed in SYSTEM folder and named as
    // 'DolbyDecMFT.dll'.
    base::FilePath dolby_dec_mft_path =
        base::PathService::CheckedGet(base::DIR_SYSTEM);
    dolby_dec_mft_path = dolby_dec_mft_path.AppendASCII("DolbyDecMFT.dll");
    bool has_legacy_dolby_ac3_eac3_mft = false;
    {
      // AC3/EAC3 decoder check needs to access file system, so allow scoped
      // blocking here.
      base::ScopedAllowBlocking allow_blocking;
      has_legacy_dolby_ac3_eac3_mft = base::PathExists(dolby_dec_mft_path);
    }
    if (has_legacy_dolby_ac3_eac3_mft ||
        FindMediaFoundationPackageDecoder(AudioCodec::kEAC3)) {
      audio_configs.emplace_back(AudioCodec::kAC3, AudioCodecProfile::kUnknown);
      audio_configs.emplace_back(AudioCodec::kEAC3,
                                 AudioCodecProfile::kUnknown);
    }
#endif  // BUILDFLAG (ENABLE_PLATFORM_AC3_EAC3_AUDIO)

    if (base::win::GetVersion() >= base::win::Version::WIN11_22H2 &&
        InitializeMediaFoundation()) {
      audio_configs.emplace_back(AudioCodec::kAAC, AudioCodecProfile::kXHE_AAC);
    }

    return audio_configs;
  }

  std::optional<SupportedVideoDecoderConfigs>
  GetPlatformSupportedVideoDecoderConfigs() final {
    // This method must be called on the GPU main thread.
    SupportedVideoDecoderConfigs supported_configs;
    if (gpu_preferences_.disable_accelerated_video_decode) {
      return supported_configs;
    }
    // `disable_d3d11_video_decoder` disables D3DVideoDecoder as a whole (see
    // CreatePlatformVideoDecoder()). The blocklisted driver bugs are in
    // hardware video decode, so it applies to the D3D12 backend too.
    if (!gpu_workarounds_.disable_d3d11_video_decoder && d3d_version_) {
      supported_configs = D3DVideoDecoder::GetSupportedVideoDecoderConfigs(
          gpu_workarounds_, GetD3DDeviceCallback(), *d3d_version_);
    }
    return supported_configs;
  }

  std::unique_ptr<AudioDecoder> CreatePlatformAudioDecoder(
      scoped_refptr<base::SequencedTaskRunner> task_runner,
      std::unique_ptr<MediaLog> media_log) final {
    return MediaFoundationAudioDecoder::Create();
  }

  VideoDecoderType GetPlatformDecoderImplementationType() final {
    if (d3d_version_ == D3DVersion::kD3D12) {
      return VideoDecoderType::kD3D12;
    }
    return VideoDecoderType::kD3D11;
  }

 private:
  GpuMojoMediaClientWin(
      scoped_refptr<gpu::SharedContextState> shared_context_state,
      GpuMojoMediaClientTraits& traits)
      : GpuMojoMediaClient(traits) {
    // Note: `traits` is empty after GpuMojoMediaClient().
    if (!shared_context_state) {
      return;
    }

    if (shared_context_state->IsGraphiteDawnD3D12()) {
      // On Graphite-Dawn D3D12, GetD3D11Device() returns a
      // D3D11On12 device , so do not fall back to the D3D11 backend.
      // TODO(crbug.com/542565485): Do not run the browser in D3D12 mode if
      // `gpu_workarounds_.disable_dxgi_zero_copy_video` is true or
      // `D3D12DeviceSupportsVideoDecode(d3d12_device_)` returns false.
      if (base::FeatureList::IsEnabled(features::kDCompOnD3D12) &&
          !gpu_workarounds_.disable_dxgi_zero_copy_video) {
        auto d3d12_command_queue = shared_context_state->GetD3D12CommandQueue();
        if (d3d12_command_queue &&
            SUCCEEDED(
                d3d12_command_queue->GetDevice(IID_PPV_ARGS(&d3d12_device_))) &&
            D3D12DeviceSupportsVideoDecode(d3d12_device_)) {
          d3d_version_ = D3DVersion::kD3D12;
          return;
        }
        d3d12_device_.Reset();
      }
      return;
    }

    // Otherwise use the D3D11 backend. With `kD3D12VideoDecoder` it decodes
    // through a D3D12 device on the D3D11 device's adapter into D3D11 textures.
    d3d11_device_ = shared_context_state->GetD3D11Device();
    if (d3d11_device_) {
      d3d_version_ = D3DVersion::kD3D11;
      if (base::FeatureList::IsEnabled(kD3D12VideoDecoder)) {
        Microsoft::WRL::ComPtr<IDXGIDevice> dxgi_device;
        CHECK_EQ(d3d11_device_.As(&dxgi_device), S_OK);
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        CHECK_EQ(dxgi_device->GetAdapter(&adapter), S_OK);
        d3d12_device_ = CreateD3D12Device(adapter.Get());
      }
    }
  }

  GetD3DDeviceCB GetD3DDeviceCallback() {
    return base::BindRepeating(
        [](Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device,
           Microsoft::WRL::ComPtr<ID3D12Device> d3d12_device,
           D3DVersion d3d_version) -> Microsoft::WRL::ComPtr<IUnknown> {
          if (d3d_version == D3DVersion::kD3D11) {
            return d3d11_device;
          } else if (d3d_version == D3DVersion::kD3D12) {
            return d3d12_device;
          }
          NOTREACHED();
        },
        d3d11_device_, d3d12_device_);
  }

  // The D3D11 device media decodes on, or null when using the D3D12 backend.
  // Computed once at construction.
  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device_;
  // The D3D12 device media decodes on. Used by the D3D12 backend, or by the
  // D3D11 backend when `kD3D12VideoDecoder` is enabled; null otherwise.
  Microsoft::WRL::ComPtr<ID3D12Device> d3d12_device_;
  // Which D3DVideoDecoderBackend to use, or nullopt if no usable device exists.
  std::optional<D3DVersion> d3d_version_;
};

std::unique_ptr<GpuMojoMediaClient> CreateGpuMediaService(
    GpuMojoMediaClientTraits& traits) {
  return std::make_unique<GpuMojoMediaClientWin>(traits);
}

}  // namespace media
