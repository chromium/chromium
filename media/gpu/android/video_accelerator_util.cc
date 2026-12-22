// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/android/video_accelerator_util.h"

#include <utility>

#include "base/android/jni_string.h"
#include "base/no_destructor.h"
#include "media/base/media_switches.h"
#include "media/base/video_codecs.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "media/base/android/media_jni_headers/VideoAcceleratorUtil_jni.h"

namespace {
std::optional<std::vector<media::MediaCodecDecoderInfo>>&
GetDecoderInfoOverrideForTesting() {
  static base::NoDestructor<
      std::optional<std::vector<media::MediaCodecDecoderInfo>>>
      override_infos;
  return *override_infos;
}

bool isEncoderSupportedProfile(media::VideoCodecProfile profile) {
  media::VideoCodec codec = media::VideoCodecProfileToVideoCodec(profile);
  if (codec == media::VideoCodec::kHEVC) {
#if BUILDFLAG(ENABLE_HEVC_PARSER_AND_HW_DECODER)
    // Currently only 8bit NV12 and I420 encoding is supported, so limit
    // this to main profile only just like other platforms.
    return base::FeatureList::IsEnabled(media::kPlatformHEVCEncoderSupport) &&
           profile == media::VideoCodecProfile::HEVCPROFILE_MAIN;
#else
    return false;
#endif
  }
  return true;
}
}  // namespace

namespace media {

MediaCodecDecoderInfo::MediaCodecDecoderInfo() = default;
MediaCodecDecoderInfo::MediaCodecDecoderInfo(
    const MediaCodecDecoderInfo& other) = default;
MediaCodecDecoderInfo::~MediaCodecDecoderInfo() = default;

const std::vector<MediaCodecEncoderInfo>& GetEncoderInfoCache() {
  static const base::NoDestructor<std::vector<MediaCodecEncoderInfo>> infos([] {
    // Sadly the NDK doesn't provide a mechanism for accessing the equivalent of
    // the SDK's MediaCodecList, so we must call into Java to enumerate support.
    JNIEnv* env = jni_zero::AttachCurrentThread();
    CHECK(env);
    auto java_profiles =
        VideoAcceleratorUtilJni::getSupportedEncoderProfiles(env);

    std::vector<MediaCodecEncoderInfo> cpp_infos;
    if (!java_profiles) {
      // Per histograms this happens ~0% of the time, so no need for fallback.
      return cpp_infos;
    }

    for (auto java_profile : java_profiles.CreateView(env)) {
      MediaCodecEncoderInfo info;
      info.profile.profile =
          static_cast<VideoCodecProfile>(java_profile->getProfile(env));
      if (!isEncoderSupportedProfile(info.profile.profile)) {
        continue;
      }
      info.profile.min_resolution = gfx::Size(java_profile->getMinWidth(env),
                                              java_profile->getMinHeight(env));
      info.profile.max_resolution = gfx::Size(java_profile->getMaxWidth(env),
                                              java_profile->getMaxHeight(env));
      info.profile.max_framerate_numerator =
          java_profile->getMaxFramerateNumerator(env);
      info.profile.max_framerate_denominator =
          java_profile->getMaxFramerateDenominator(env);
      if (java_profile->supportsCbr(env)) {
        info.profile.rate_control_modes |=
            VideoEncodeAccelerator::kConstantMode;
      }
      if (java_profile->supportsVbr(env)) {
        info.profile.rate_control_modes |=
            VideoEncodeAccelerator::kVariableMode;
      }
      info.profile.is_software_codec = java_profile->isSoftwareCodec(env);

      int num_temporal_layers = java_profile->getMaxNumberOfTemporalLayers(env);

      info.profile.scalability_modes.push_back(SVCScalabilityMode::kL1T1);
      if (num_temporal_layers >= 2) {
        info.profile.scalability_modes.push_back(SVCScalabilityMode::kL1T2);
      }
      if (num_temporal_layers >= 3) {
        info.profile.scalability_modes.push_back(SVCScalabilityMode::kL1T3);
      }
      info.name =
          base::android::ConvertJavaStringToUTF8(java_profile->getName(env));
      cpp_infos.push_back(info);
    }

    // Use a stable sort since codec information is returned in a rank order
    // specified by the OEM.
    std::stable_sort(
        cpp_infos.begin(), cpp_infos.end(),
        [](const MediaCodecEncoderInfo& a, const MediaCodecEncoderInfo& b) {
          return a.profile.profile < b.profile.profile;
        });
    return cpp_infos;
  }());
  return *infos;
}

const std::vector<MediaCodecDecoderInfo>& GetDecoderInfoCache() {
  if (const auto& override_infos = GetDecoderInfoOverrideForTesting()) {
    return *override_infos;
  }
  static const base::NoDestructor<std::vector<MediaCodecDecoderInfo>> infos([] {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    CHECK(env);
    auto java_profiles =
        VideoAcceleratorUtilJni::getSupportedDecoderProfiles(env);

    std::vector<MediaCodecDecoderInfo> cpp_infos;
    if (!java_profiles) {
      // Per histograms this happens ~0% of the time, so no need for fallback.
      return cpp_infos;
    }

    for (auto java_profile : java_profiles.CreateView(env)) {
      MediaCodecDecoderInfo info;
      info.profile =
          static_cast<VideoCodecProfile>(java_profile->getProfile(env));
      info.level = java_profile->getLevel(env);
      info.coded_size_min = gfx::Size(java_profile->getMinWidth(env),
                                      java_profile->getMinHeight(env));
      info.coded_size_max = gfx::Size(java_profile->getMaxWidth(env),
                                      java_profile->getMaxHeight(env));
      info.is_software_codec = java_profile->isSoftwareCodec(env);

      bool supports_secure_playback = java_profile->supportsSecurePlayback(env);
      bool requires_secure_playback = java_profile->requiresSecurePlayback(env);
      // If the decoder requires secure playback, it must support secure
      // playback.
      DCHECK(!requires_secure_playback || supports_secure_playback);
      info.secure_codec_capability =
          requires_secure_playback
              ? SecureCodecCapability::kEncrypted
              : (supports_secure_playback ? SecureCodecCapability::kAny
                                          : SecureCodecCapability::kClear);
      info.name =
          base::android::ConvertJavaStringToUTF8(java_profile->getName(env));
      cpp_infos.push_back(info);
    }

    // Use a stable sort since codec information is returned in a rank order
    // specified by the OEM.
    std::stable_sort(
        cpp_infos.begin(), cpp_infos.end(),
        [](const MediaCodecDecoderInfo& a, const MediaCodecDecoderInfo& b) {
          return a.profile < b.profile;
        });
    return cpp_infos;
  }());
  return *infos;
}

void SetDecoderInfoCacheForTesting(
    std::optional<std::vector<MediaCodecDecoderInfo>> decoder_infos) {
  GetDecoderInfoOverrideForTesting() = std::move(decoder_infos);  // IN-TEST
}

}  // namespace media

DEFINE_JNI(VideoAcceleratorUtil)
