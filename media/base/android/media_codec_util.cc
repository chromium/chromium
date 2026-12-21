// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/android/media_codec_util.h"

#include <stddef.h>

#include <vector>

#include "base/android/android_info.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_util.h"
#include "base/system/sys_info.h"
#include "media/base/android/media_codec_bridge.h"
#include "media/base/video_codecs.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/re2/src/re2/re2.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "media/base/android/media_jni_headers/CodecProfileLevelList_jni.h"
#include "media/base/android/media_jni_headers/MediaCodecUtil_jni.h"

using base::android::ConvertUTF8ToJavaString;
using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace media {

namespace {
constexpr char kMp3MimeType[] = "audio/mpeg";
constexpr char kAacMimeType[] = "audio/mp4a-latm";
constexpr char kOpusMimeType[] = "audio/opus";
constexpr char kVorbisMimeType[] = "audio/vorbis";
constexpr char kFLACMimeType[] = "audio/flac";
constexpr char kAc3MimeType[] = "audio/ac3";
constexpr char kEac3MimeType[] = "audio/eac3";
constexpr char kBitstreamAudioMimeType[] = "audio/raw";
constexpr char kAvcMimeType[] = "video/avc";
constexpr char kDolbyVisionMimeType[] = "video/dolby-vision";
constexpr char kHevcMimeType[] = "video/hevc";
constexpr char kVp8MimeType[] = "video/x-vnd.on2.vp8";
constexpr char kVp9MimeType[] = "video/x-vnd.on2.vp9";
constexpr char kAv1MimeType[] = "video/av01";
constexpr char kDtsMimeType[] = "audio/vnd.dts";
constexpr char kDtseMimeType[] = "audio/vnd.dts;profile=lbr";
constexpr char kDtsxP2MimeType[] = "audio/vnd.dts.uhd;profile=p2";
}  // namespace

static CodecProfileLevel MediaCodecProfileLevelToChromiumProfileLevel(
    JNIEnv* env,
    jni_zero::JavaRef<JCodecProfileLevelList_CodecProfileLevelAdapter>
        j_codec_profile_level) {
  VideoCodec codec = static_cast<VideoCodec>(
      Java_CodecProfileLevelAdapter_getCodec(env, j_codec_profile_level));
  VideoCodecProfile profile = static_cast<VideoCodecProfile>(
      Java_CodecProfileLevelAdapter_getProfile(env, j_codec_profile_level));
  auto level = static_cast<VideoCodecLevel>(
      Java_CodecProfileLevelAdapter_getLevel(env, j_codec_profile_level));
  return {codec, profile, level};
}

static bool IsDecoderSupportedByDevice(std::string_view android_mime_type) {
  if (android_mime_type == kVp8MimeType) {
    std::string hardware = base::SysInfo::GetAndroidHardware();
    // MediaTek decoders do not work properly on vp8 until Android T. See
    // http://crbug.com/446974 and http://crbug.com/597836.
    if (hardware.starts_with("mt") &&
        base::android::android_info::sdk_int() <
            base::android::android_info::SDK_VERSION_T) {
      // The following chipsets have been confirmed by MediaTek to work on P+
      return hardware.starts_with("mt5599") || hardware.starts_with("mt5895") ||
             hardware.starts_with("mt8768") || hardware.starts_with("mt8696") ||
             hardware.starts_with("mt5887");
    }
  }
  return true;
}

static bool JNI_MediaCodecUtil_IsDecoderSupportedForDevice(
    JNIEnv* env,
    const std::string& mime_type) {
  return IsDecoderSupportedByDevice(mime_type);
}

static int32_t JNI_MediaCodecUtil_EstimateVideoMaxInputSize(
    JNIEnv* env,
    const std::string& mime_type,
    int32_t width,
    int32_t height) {
  VideoCodec codec = VideoCodec::kUnknown;
  if (mime_type == kAvcMimeType) {
    codec = VideoCodec::kH264;
  } else if (mime_type == kHevcMimeType) {
    codec = VideoCodec::kHEVC;
  } else if (mime_type == kVp8MimeType) {
    codec = VideoCodec::kVP8;
  } else if (mime_type == kVp9MimeType) {
    codec = VideoCodec::kVP9;
  } else if (mime_type == kAv1MimeType) {
    codec = VideoCodec::kAV1;
  } else if (mime_type == kDolbyVisionMimeType) {
    codec = VideoCodec::kDolbyVision;
  }

  return base::checked_cast<int32_t>(
      MediaCodecUtil::EstimateVideoBufferSize(codec, width, height));
}

static bool CanDecodeInternal(const std::string& mime, bool is_secure) {
  if (mime.empty())
    return false;

  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jstring> j_mime = ConvertUTF8ToJavaString(env, mime);
  return Java_MediaCodecUtil_canDecode(env, j_mime, is_secure);
}

// static
std::string MediaCodecUtil::CodecToAndroidMimeType(AudioCodec codec) {
  return CodecToAndroidMimeType(codec, kUnknownSampleFormat);
}

// static
std::string MediaCodecUtil::CodecToAndroidMimeType(AudioCodec codec,
                                                   SampleFormat sample_format) {
  // Passthrough is possible for some bitstream formats.
  if (sample_format == kSampleFormatDts ||
      sample_format == kSampleFormatDtsxP2 ||
      sample_format == kSampleFormatAc3 || sample_format == kSampleFormatEac3 ||
      sample_format == kSampleFormatMpegHAudio) {
    return kBitstreamAudioMimeType;
  }

  switch (codec) {
    case AudioCodec::kMP3:
      return kMp3MimeType;
    case AudioCodec::kVorbis:
      return kVorbisMimeType;
    case AudioCodec::kFLAC:
      return kFLACMimeType;
    case AudioCodec::kOpus:
      return kOpusMimeType;
    case AudioCodec::kAAC:
      return kAacMimeType;
    case AudioCodec::kAC3:
      return kAc3MimeType;
    case AudioCodec::kEAC3:
      return kEac3MimeType;
    case AudioCodec::kDTS:
      return kDtsMimeType;
    case AudioCodec::kDTSE:
      return kDtseMimeType;
    case AudioCodec::kDTSXP2:
      return kDtsxP2MimeType;
    default:
      return std::string();
  }
}

// static
std::string MediaCodecUtil::CodecToAndroidMimeType(VideoCodec codec) {
  switch (codec) {
    case VideoCodec::kH264:
      return kAvcMimeType;
    case VideoCodec::kHEVC:
      return kHevcMimeType;
    case VideoCodec::kVP8:
      return kVp8MimeType;
    case VideoCodec::kVP9:
      return kVp9MimeType;
    case VideoCodec::kDolbyVision:
      return kDolbyVisionMimeType;
    case VideoCodec::kAV1:
      return kAv1MimeType;
    default:
      return std::string();
  }
}

// static
bool MediaCodecUtil::IsVp8DecoderAvailable() {
  return IsDecoderSupportedByDevice(kVp8MimeType);
}

// static
size_t MediaCodecUtil::EstimateVideoBufferSize(VideoCodec codec,
                                               int width,
                                               int height) {
  size_t max_pixels = 0;
  size_t min_compression_ratio = 1;

  switch (codec) {
    case VideoCodec::kH264:
      // Round up width/height to an integer number of macroblocks.
      max_pixels = ((width + 15) / 16) * ((height + 15) / 16) * 16 * 16;
      min_compression_ratio = 2;
      break;
    case VideoCodec::kVP8:
      max_pixels = width * height;
      min_compression_ratio = 2;
      break;
    case VideoCodec::kHEVC:
    case VideoCodec::kVP9:
    case VideoCodec::kAV1:
    case VideoCodec::kDolbyVision:
      max_pixels = width * height;
      min_compression_ratio = 4;
      break;
    default:
      // Leave the default max input size if codec is unknown or unsupported
      // by this heuristic.
      return 0;
  }

  // Estimate the maximum input size assuming three channel 4:2:0 subsampled
  // input frames.
  return (max_pixels * 3) / (2 * min_compression_ratio);
}

// static
std::optional<gfx::Size> MediaCodecUtil::LookupCodedSizeAlignment(
    std::string_view name,
    std::optional<int> host_sdk_int) {
  // Below we build a map of codec names to coded size alignments. We do this on
  // a best effort basis to avoid glitches during a coded size change.
  //
  // A codec name may have multiple entries, if so they must be in descending
  // order by SDK version since the array is scanned from front to back.
  //
  // When testing codec names, we don't require an exact match, just that the
  // name we're looking up starts with `name_prefix` since many codecs have
  // multiple variants with various suffixes appended.
  //
  // New alignments can be added by inspecting logcat or
  // chrome://media-internals after running the test page at
  // https://crbug.com/1456427#c69.
  struct CodecAlignment {
    const char* name_regex;
    gfx::Size alignment;
    int sdk_int = base::android::android_info::SDK_VERSION_Q;
  };
  using base::android::android_info::SDK_VERSION_Q;
  using base::android::android_info::SDK_VERSION_R;
  using base::android::android_info::SDK_VERSION_Sv2;
  using base::android::android_info::SDK_VERSION_U;
  constexpr CodecAlignment kCodecAlignmentMap[] = {
      // Codec2 software decoders.
      {"c2.android.avc", gfx::Size(128, 2), SDK_VERSION_Sv2},
      {"c2.android.avc", gfx::Size(32, 2), SDK_VERSION_R},
      {"c2.android.avc", gfx::Size(64, 2)},
      {"c2.android.hevc", gfx::Size(128, 2), SDK_VERSION_Sv2},
      {"c2.android.hevc", gfx::Size(32, 2), SDK_VERSION_R},
      {"c2.android.hevc", gfx::Size(64, 2)},
      {"c2.android.(vp8|vp9|av1)", gfx::Size(16, 2)},

      // Codec1 software decoders.
      {"omx.google.(h264|hevc|vp8|vp9)", gfx::Size(2, 2)},

      // Google AV1 hardware decoder.
      {"c2.google.av1", gfx::Size(64, 16), SDK_VERSION_U},
      {"c2.google.av1", gfx::Size(64, 8)},

      // Qualcomm
      {"c2.qti.(avc|vp8)", gfx::Size(16, 16)},
      {"c2.qti.(hevc|vp9)", gfx::Size(8, 8)},
      {"omx.qcom.video.decoder.avc", gfx::Size(16, 16)},
      {"omx.qcom.video.decoder.hevc", gfx::Size(8, 8)},
      {"omx.qcom.video.decoder.vp8", gfx::Size(16, 16), SDK_VERSION_R},
      {"omx.qcom.video.decoder.vp8", gfx::Size(1, 1)},
      {"omx.qcom.video.decoder.vp9", gfx::Size(8, 8), SDK_VERSION_R},
      {"omx.qcom.video.decoder.vp9", gfx::Size(1, 1)},

      // Samsung
      {"(omx|c2).exynos.h264", gfx::Size(16, 16)},
      {"(omx|c2).exynos.hevc", gfx::Size(8, 8)},
      {"(omx|c2).exynos.(vp8|vp9)", gfx::Size(1, 1)},

      // Unisoc
      {"omx.sprd.(h264|vpx)", gfx::Size(16, 16)},
      {"omx.sprd.(hevc|vp9)", gfx::Size(64, 64)},
      {"c2.unisoc.av1", gfx::Size(64, 64)},

      // cros-codecs
      {"c2.cros-codecs.vaapi.avc", gfx::Size(16, 16)},
      {"c2.cros-codecs.vaapi.hevc", gfx::Size(8, 8)},
      {"c2.cros-codecs.vaapi.(vp8|vp9|av1)", gfx::Size(1, 1)},
      {"c2.cros-codecs.v4l2.(avc|hevc|vp9|av1)", gfx::Size(1, 1)},
  };

  const auto lower_name = base::ToLowerASCII(name);

  const auto sdk_int =
      host_sdk_int.value_or(base::android::android_info::sdk_int());
  for (const auto& entry : kCodecAlignmentMap) {
    if (sdk_int >= entry.sdk_int &&
        RE2::PartialMatch(lower_name, entry.name_regex)) {
      return entry.alignment;
    }
  }

  return std::nullopt;
}

// static
bool MediaCodecUtil::CanDecode(VideoCodec codec, bool is_secure) {
  return CanDecodeInternal(CodecToAndroidMimeType(codec), is_secure);
}

// static
bool MediaCodecUtil::CanDecode(AudioCodec codec) {
  return CanDecodeInternal(CodecToAndroidMimeType(codec), false);
}

// static
void MediaCodecUtil::AddSupportedCodecProfileLevels(
    std::vector<CodecProfileLevel>* result) {
  DCHECK(result);
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jobjectArray> j_codec_profile_levels(
      Java_MediaCodecUtil_getSupportedCodecProfileLevels(env));
  for (ScopedJavaLocalRef<JCodecProfileLevelList_CodecProfileLevelAdapter>
           java_codec_profile_level : j_codec_profile_levels.CreateView(env)) {
    result->push_back(MediaCodecProfileLevelToChromiumProfileLevel(
        env, java_codec_profile_level));
  }
}

// static
bool MediaCodecUtil::RequiresSecureDecoderComponent(
    jni_zero::JavaRef<JMediaCrypto> media_crypto,
    std::string_view mime_type) {
  JNIEnv* env = AttachCurrentThread();
  return Java_MediaCodecUtil_requiresSecureDecoderComponent(
      env, media_crypto, ConvertUTF8ToJavaString(env, mime_type));
}

// static
bool MediaCodecUtil::IsKnownUnaccelerated(VideoCodec codec,
                                          MediaCodecDirection direction) {
  auto* env = AttachCurrentThread();
  auto j_mime = ConvertUTF8ToJavaString(env, CodecToAndroidMimeType(codec));
  auto j_codec_name = Java_MediaCodecUtil_getDefaultCodecName(
      env, j_mime, static_cast<int>(direction), /*requireSoftwareCodec=*/false,
      /*requireHardwareCodec=*/true, /*requireSecure=*/false);

  auto codec_name =
      base::android::ConvertJavaStringToUTF8(env, j_codec_name.obj());
  DVLOG(1) << __func__ << "Default hardware codec for " << GetCodecName(codec)
           << " : " << codec_name
           << ", direction: " << static_cast<int>(direction);
  return codec_name.empty();
}

}  // namespace media

DEFINE_JNI(CodecProfileLevelList)
DEFINE_JNI(MediaCodecUtil)
