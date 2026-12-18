// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/gpu_video_encode_accelerator_factory.h"

#if BUILDFLAG(IS_WIN)
#include "third_party/microsoft_dxheaders/src/include/directx/d3d12video.h"
// Windows SDK headers should be included after DirectX headers.
#endif

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "gpu/config/gpu_driver_bug_workarounds.h"
#include "gpu/config/gpu_preferences.h"
#include "media/base/decoder.h"
#include "media/base/encoder_status.h"
#include "media/base/media_log.h"
#include "media/base/media_switches.h"
#include "media/base/media_util.h"
#include "media/gpu/buildflags.h"
#include "media/gpu/gpu_video_accelerator_util.h"
#include "media/gpu/video_encode_accelerator_factory.h"
#include "media/video/video_encode_accelerator.h"

#if BUILDFLAG(IS_ANDROID)
#include "media/gpu/android/ndk_video_encode_accelerator.h"
#endif
#if BUILDFLAG(IS_MAC)
#include "media/gpu/mac/vt_video_encode_accelerator_mac.h"
#endif
#if BUILDFLAG(IS_WIN)
#include "media/gpu/windows/d3d12_helpers.h"
#include "media/gpu/windows/d3d12_video_encode_accelerator.h"
#include "media/gpu/windows/media_foundation_video_encode_accelerator_win.h"
#endif
#if BUILDFLAG(USE_V4L2_CODEC) && BUILDFLAG(IS_CHROMEOS)
#include "base/synchronization/lock.h"
#include "media/gpu/v4l2/v4l2_video_encode_accelerator.h"
#endif
#if BUILDFLAG(USE_VAAPI)
#include "media/gpu/vaapi/vaapi_video_encode_accelerator.h"
#endif
#if BUILDFLAG(IS_FUCHSIA)
#include "media/fuchsia/video/fuchsia_video_encode_accelerator.h"
#endif

namespace media {

namespace {
#if BUILDFLAG(USE_V4L2_CODEC) && BUILDFLAG(IS_CHROMEOS)
std::unique_ptr<VideoEncodeAccelerator> CreateV4L2VEA(
    const gpu::GpuPreferences&,
    const gpu::GpuDriverBugWorkarounds&,
    const gpu::GPUInfo::GPUDevice&,
    gpu::Scheduler*) {
  // TODO(crbug.com/901264): Encoders use hack for passing offset within
  // a DMA-buf, which is not supported upstream.
  return base::WrapUnique<VideoEncodeAccelerator>(
      new V4L2VideoEncodeAccelerator(base::MakeRefCounted<V4L2Device>()));
}
#endif

#if BUILDFLAG(USE_VAAPI)
std::unique_ptr<VideoEncodeAccelerator> CreateVaapiVEA(
    const gpu::GpuPreferences&,
    const gpu::GpuDriverBugWorkarounds&,
    const gpu::GPUInfo::GPUDevice&,
    gpu::Scheduler*) {
#if BUILDFLAG(IS_LINUX)
  if (!base::FeatureList::IsEnabled(kAcceleratedVideoEncodeLinux)) {
    return nullptr;
  }
#endif  // BUILDFLAG(IS_LINUX)
  return base::WrapUnique<VideoEncodeAccelerator>(
      new VaapiVideoEncodeAccelerator());
}
#endif

#if BUILDFLAG(IS_ANDROID)
std::unique_ptr<VideoEncodeAccelerator> CreateAndroidVEA(
    const gpu::GpuPreferences&,
    const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
    const gpu::GPUInfo::GPUDevice&,
    gpu::Scheduler* gpu_scheduler) {
  return base::WrapUnique<VideoEncodeAccelerator>(new NdkVideoEncodeAccelerator(
      base::SequencedTaskRunner::GetCurrentDefault(), gpu_workarounds,
      gpu_scheduler));
}
#endif

#if BUILDFLAG(IS_MAC)
std::unique_ptr<VideoEncodeAccelerator> CreateVTVEA(
    const gpu::GpuPreferences&,
    const gpu::GpuDriverBugWorkarounds&,
    const gpu::GPUInfo::GPUDevice&,
    gpu::Scheduler* gpu_scheduler) {
  return base::WrapUnique<VideoEncodeAccelerator>(
      new VTVideoEncodeAccelerator(gpu_scheduler));
}
#endif

#if BUILDFLAG(IS_WIN)
std::unique_ptr<VideoEncodeAccelerator> CreateMediaFoundationVEA(
    const gpu::GpuPreferences& gpu_preferences,
    const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
    const gpu::GPUInfo::GPUDevice& gpu_device,
    gpu::Scheduler* gpu_scheduler) {
  if (!base::FeatureList::IsEnabled(kMediaFoundationVideoEncodeAccelerator)) {
    return nullptr;
  }
  return base::WrapUnique<VideoEncodeAccelerator>(
      new MediaFoundationVideoEncodeAccelerator(
          gpu_preferences, gpu_workarounds, gpu_device.luid, gpu_scheduler));
}

Microsoft::WRL::ComPtr<IDXGIAdapter> GetDxgiAdapterByLuid(CHROME_LUID luid) {
  Microsoft::WRL::ComPtr<IDXGIFactory4> dxgi_factory4;
  if (FAILED(::CreateDXGIFactory1(IID_PPV_ARGS(&dxgi_factory4)))) {
    LOG(ERROR) << "Failed to create DXGI factory";
    return nullptr;
  }
  Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
  if (FAILED(dxgi_factory4->EnumAdapterByLuid(
          {.LowPart = luid.LowPart, .HighPart = luid.HighPart},
          IID_PPV_ARGS(&adapter)))) {
    LOG(ERROR) << "Failed to enum adapter by LUID";
    return nullptr;
  }
  return adapter;
}

std::unique_ptr<VideoEncodeAccelerator> CreateD3D12VEA(
    const gpu::GpuPreferences&,
    const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
    const gpu::GPUInfo::GPUDevice& gpu_device,
    gpu::Scheduler* gpu_scheduler) {
  if (gpu_workarounds.disable_d3d12_video_encoder) {
    return nullptr;
  }
  if (!base::FeatureList::IsEnabled(kD3D12VideoEncodeAccelerator)) {
    return nullptr;
  }
  // TODO(crbug.com/40275246): Consider use secondary adapter in case the
  // default one does not support the desired codec but others do.
  Microsoft::WRL::ComPtr<IDXGIAdapter> adapter =
      GetDxgiAdapterByLuid(gpu_device.luid);
  if (!adapter) {
    LOG(ERROR) << "Failed to get an adapter by LUID";
    return nullptr;
  }
  ComD3D12Device d3d12_device = CreateD3D12Device(adapter.Get());
  if (!d3d12_device) {
    LOG(ERROR) << "Failed to create D3D12 device";
    return nullptr;
  }
  return base::WrapUnique<VideoEncodeAccelerator>(
      new D3D12VideoEncodeAccelerator(std::move(d3d12_device), gpu_workarounds,
                                      gpu_scheduler));
}
#endif

#if BUILDFLAG(IS_FUCHSIA)
std::unique_ptr<VideoEncodeAccelerator> CreateFuchsiaVEA(
    const gpu::GpuPreferences&,
    const gpu::GpuDriverBugWorkarounds&,
    const gpu::GPUInfo::GPUDevice&,
    gpu::Scheduler*) {
  if (!base::FeatureList::IsEnabled(kFuchsiaMediacodecVideoEncoder)) {
    return nullptr;
  }
  return base::WrapUnique<VideoEncodeAccelerator>(
      new FuchsiaVideoEncodeAccelerator());
}
#endif

// Transitional adapter wrapping legacy Create*VEA functions until each
// platform backend is migrated to its own VideoEncodeAcceleratorFactory
// implementation.
class LegacyVideoEncodeAcceleratorFactory
    : public VideoEncodeAcceleratorFactory {
 public:
  using CreateVEAFn = std::unique_ptr<VideoEncodeAccelerator> (*)(
      const gpu::GpuPreferences&,
      const gpu::GpuDriverBugWorkarounds&,
      const gpu::GPUInfo::GPUDevice&,
      gpu::Scheduler*);

  LegacyVideoEncodeAcceleratorFactory(
      CreateVEAFn create_vea,
      const gpu::GpuPreferences& gpu_preferences,
      const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
      const gpu::GPUInfo::GPUDevice& gpu_device)
      : create_vea_(create_vea),
        gpu_preferences_(gpu_preferences),
        gpu_workarounds_(gpu_workarounds),
        gpu_device_(gpu_device) {}
  ~LegacyVideoEncodeAcceleratorFactory() override = default;

 protected:
  std::optional<VideoEncodeAccelerator::SupportedProfiles>
  ComputeSupportedProfiles() const override {
    std::unique_ptr<VideoEncodeAccelerator> vea =
        CreateVEAInternal(/*gpu_scheduler=*/nullptr);
    if (!vea) {
      return std::nullopt;
    }
    VideoEncodeAccelerator::SupportedProfiles profiles =
        vea->GetSupportedProfiles();
#if BUILDFLAG(USE_V4L2_CODEC) && BUILDFLAG(IS_CHROMEOS)
    // V4L2 encoder devices may not be visible yet when the GPU process starts;
    // keep retrying while empty.
    if (profiles.empty()) {
      return std::nullopt;
    }
#endif
    return profiles;
  }

  std::unique_ptr<VideoEncodeAccelerator> CreateVEAInternal(
      gpu::Scheduler* gpu_scheduler) const override {
    return create_vea_(gpu_preferences_, gpu_workarounds_, gpu_device_,
                       gpu_scheduler);
  }

 private:
  const CreateVEAFn create_vea_;
  const gpu::GpuPreferences gpu_preferences_;
  const gpu::GpuDriverBugWorkarounds gpu_workarounds_;
  const gpu::GPUInfo::GPUDevice gpu_device_;
};

std::vector<std::unique_ptr<VideoEncodeAcceleratorFactory>> CreateVEAFactories(
    const gpu::GpuPreferences& gpu_preferences,
    const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
    const gpu::GPUInfo::GPUDevice& gpu_device) {
  std::vector<std::unique_ptr<VideoEncodeAcceleratorFactory>> factories;
#if BUILDFLAG(USE_VAAPI) || \
    (BUILDFLAG(USE_V4L2_CODEC) && BUILDFLAG(IS_CHROMEOS))
  // Mirror the decoder's runtime selection so encode and decode share a
  // consistent hardware backend.
  switch (ActiveLinuxVideoDecoderType()) {
#if BUILDFLAG(USE_VAAPI)
    case VideoDecoderType::kVaapi:
      factories.push_back(std::make_unique<LegacyVideoEncodeAcceleratorFactory>(
          &CreateVaapiVEA, gpu_preferences, gpu_workarounds, gpu_device));
      break;
#endif  // BUILDFLAG(USE_VAAPI)
#if BUILDFLAG(USE_V4L2_CODEC) && BUILDFLAG(IS_CHROMEOS)
    case VideoDecoderType::kV4L2:
      factories.push_back(std::make_unique<LegacyVideoEncodeAcceleratorFactory>(
          &CreateV4L2VEA, gpu_preferences, gpu_workarounds, gpu_device));
      break;
#endif  // BUILDFLAG(USE_V4L2_CODEC) && BUILDFLAG(IS_CHROMEOS)
    default:
      break;
  }
#elif BUILDFLAG(IS_ANDROID)
  factories.push_back(std::make_unique<LegacyVideoEncodeAcceleratorFactory>(
      &CreateAndroidVEA, gpu_preferences, gpu_workarounds, gpu_device));
#elif BUILDFLAG(IS_MAC)
  factories.push_back(std::make_unique<LegacyVideoEncodeAcceleratorFactory>(
      &CreateVTVEA, gpu_preferences, gpu_workarounds, gpu_device));
#elif BUILDFLAG(IS_WIN)
  factories.push_back(std::make_unique<LegacyVideoEncodeAcceleratorFactory>(
      &CreateD3D12VEA, gpu_preferences, gpu_workarounds, gpu_device));
  factories.push_back(std::make_unique<LegacyVideoEncodeAcceleratorFactory>(
      &CreateMediaFoundationVEA, gpu_preferences, gpu_workarounds, gpu_device));
#elif BUILDFLAG(IS_FUCHSIA)
  factories.push_back(std::make_unique<LegacyVideoEncodeAcceleratorFactory>(
      &CreateFuchsiaVEA, gpu_preferences, gpu_workarounds, gpu_device));
#endif
  return factories;
}

const std::vector<std::unique_ptr<VideoEncodeAcceleratorFactory>>&
GetVEAFactories(const gpu::GpuPreferences& gpu_preferences,
                const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
                const gpu::GPUInfo::GPUDevice& gpu_device) {
  if (gpu_preferences.disable_accelerated_video_encode) {
    static const base::NoDestructor<
        std::vector<std::unique_ptr<VideoEncodeAcceleratorFactory>>>
        empty_vector;
    return *empty_vector;
  }

  // Array of VideoEncodeAcceleratorFactory instances potentially usable on the
  // current platform. This list is ordered by priority, from most to least
  // preferred, if applicable. This list is composed once and then reused.
  static const base::NoDestructor<
      std::vector<std::unique_ptr<VideoEncodeAcceleratorFactory>>>
      vea_factories(
          CreateVEAFactories(gpu_preferences, gpu_workarounds, gpu_device));

  return *vea_factories;
}

VideoEncodeAccelerator::SupportedProfiles GetSupportedProfilesInternal(
    const gpu::GpuPreferences& gpu_preferences,
    const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
    const gpu::GPUInfo::GPUDevice& gpu_device) {
  if (gpu_preferences.disable_accelerated_video_encode) {
    return VideoEncodeAccelerator::SupportedProfiles();
  }

  VideoEncodeAccelerator::SupportedProfiles profiles;
  for (const auto& vea_factory :
       GetVEAFactories(gpu_preferences, gpu_workarounds, gpu_device)) {
    GpuVideoAcceleratorUtil::InsertUniqueEncodeProfiles(
        vea_factory->GetSupportedProfiles(), &profiles);
  }

  if (gpu_workarounds.disable_accelerated_vp8_encode) {
    std::erase_if(profiles, [](const auto& vea_profile) {
      return vea_profile.profile == VP8PROFILE_ANY;
    });
  }

  if (gpu_workarounds.disable_accelerated_vp9_encode) {
    std::erase_if(profiles, [](const auto& vea_profile) {
      return vea_profile.profile >= VP9PROFILE_PROFILE0 &&
             vea_profile.profile <= VP9PROFILE_PROFILE3;
    });
  }

  if (gpu_workarounds.disable_accelerated_h264_encode) {
    std::erase_if(profiles, [](const auto& vea_profile) {
      return vea_profile.profile >= H264PROFILE_MIN &&
             vea_profile.profile <= H264PROFILE_MAX;
    });
  }

  return profiles;
}

}  // anonymous namespace

// static
MEDIA_GPU_EXPORT
base::expected<std::unique_ptr<VideoEncodeAccelerator>, EncoderStatus>
GpuVideoEncodeAcceleratorFactory::CreateVEA(
    const VideoEncodeAccelerator::Config& config,
    VideoEncodeAccelerator::Client* client,
    const gpu::GpuPreferences& gpu_preferences,
    const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
    const gpu::GPUInfo::GPUDevice& gpu_device,
    std::unique_ptr<MediaLog> media_log,
    GetCommandBufferHelperCB get_command_buffer_helper_cb,
    scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner,
    gpu::Scheduler* gpu_scheduler) {
  // NullMediaLog silently and safely does nothing.
  if (!media_log) {
    media_log = std::make_unique<media::NullMediaLog>();
  }

  EncoderStatus initialization_err{
      EncoderStatus::Codes::kEncoderInitializationError};
  const auto& vea_factories =
      GetVEAFactories(gpu_preferences, gpu_workarounds, gpu_device);
  for (const auto& vea_factory : vea_factories) {
    // If there are multiple VEA implementations, we need to ensure that the
    // profile is supported before creating and initializing VEA, otherwise it
    // will lead to an unexpected initialization failure.
    if (vea_factories.size() > 1) {
      const auto profiles = vea_factory->GetSupportedProfiles();
      if (!std::ranges::contains(
              profiles, config.output_profile,
              &VideoEncodeAccelerator::SupportedProfile::profile)) {
        continue;
      }
    }

    std::unique_ptr<VideoEncodeAccelerator> vea =
        vea_factory->CreateVEA(gpu_scheduler);
    if (!vea) {
      continue;
    }

    if (!get_command_buffer_helper_cb.is_null()) {
      vea->SetCommandBufferHelperCB(get_command_buffer_helper_cb,
                                    gpu_task_runner);
    }
    if (auto status = vea->Initialize(config, client, media_log->Clone());
        !status.is_ok()) {
      DLOG(ERROR) << "VEA initialize failed (" << config.AsHumanReadableString()
                  << "): " << status.message();
      initialization_err = status;
      continue;
    }
    return vea;
  }
  return base::unexpected(std::move(initialization_err));
}

// static
MEDIA_GPU_EXPORT VideoEncodeAccelerator::SupportedProfiles
GpuVideoEncodeAcceleratorFactory::GetSupportedProfiles(
    const gpu::GpuPreferences& gpu_preferences,
    const gpu::GpuDriverBugWorkarounds& gpu_workarounds,
    const gpu::GPUInfo::GPUDevice& gpu_device) {
  if (gpu_preferences.disable_accelerated_video_encode) {
    return {};
  }

  // Cache the supported profiles so that they will not be computed more than
  // once per GPU process. It is assumed that |gpu_preferences| do not change
  // between calls.
#if BUILDFLAG(USE_V4L2_CODEC) && BUILDFLAG(IS_CHROMEOS)
  // V4L2-only: the encoder devices may not be visible at the time the GPU
  // process is starting. If the capabilities vector is empty, try to query the
  // devices again in the hope that they will have appeared in the meantime.
  // TODO(crbug.com/948147): trigger query when an device add/remove event
  // (e.g. via udev) has happened instead.
  static base::NoDestructor<base::Lock> profiles_lock;
  base::AutoLock lock(*profiles_lock);
  static base::NoDestructor<VideoEncodeAccelerator::SupportedProfiles> profiles;
  if (profiles->empty()) {
    *profiles = GetSupportedProfilesInternal(gpu_preferences, gpu_workarounds,
                                             gpu_device);
  }
  return *profiles;
#else
  static const base::NoDestructor<VideoEncodeAccelerator::SupportedProfiles>
      profiles(GetSupportedProfilesInternal(gpu_preferences, gpu_workarounds,
                                            gpu_device));
  return *profiles;
#endif
}

}  // namespace media
