// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/ffmpeg/ffmpeg_common.h"

#include <array>
#include <optional>
#include <string_view>

#include "base/containers/span.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/numerics/byte_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "build/build_config.h"
#include "crypto/obsolete/sha1.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/audio_timestamp_helper.h"
#include "media/base/decoder_buffer.h"
#include "media/base/encryption_scheme.h"
#include "media/base/limits.h"
#include "media/base/media_util.h"
#include "media/base/supported_types.h"
#include "media/base/video_aspect_ratio.h"
#include "media/base/video_color_space.h"
#include "media/base/video_decoder_config.h"
#include "media/base/video_frame.h"
#include "media/base/video_util.h"
#include "media/formats/common/opus_constants.h"
#include "media/formats/mp4/box_definitions.h"
#include "media/media_buildflags.h"

#if BUILDFLAG(USE_PROPRIETARY_CODECS)
#include "media/formats/mp4/aac.h"
#if BUILDFLAG(ENABLE_PLATFORM_HEVC)
#include "media/formats/mp4/hevc.h"
#endif
#if BUILDFLAG(ENABLE_PLATFORM_DOLBY_VISION)
#include "media/formats/mp4/dolby_vision.h"
#endif  // BUILDFLAG(ENABLE_PLATFORM_DOLBY_VISION)
#endif

namespace media {

namespace {

EncryptionScheme GetEncryptionScheme(const AVStream* stream) {
  AVDictionaryEntry* key =
      av_dict_get(stream->metadata, "enc_key_id", nullptr, 0);
  return key ? EncryptionScheme::kCenc : EncryptionScheme::kUnencrypted;
}

VideoDecoderConfig::AlphaMode GetAlphaMode(const AVStream* stream) {
  AVDictionaryEntry* alpha_mode =
      av_dict_get(stream->metadata, "alpha_mode", nullptr, 0);
  return alpha_mode && std::string_view(alpha_mode->value) == "1"
             ? VideoDecoderConfig::AlphaMode::kHasAlpha
             : VideoDecoderConfig::AlphaMode::kIsOpaque;
}

VideoColorSpace GetGuessedColorSpace(const VideoColorSpace& color_space) {
  return VideoColorSpace::FromGfxColorSpace(
      // convert to gfx color space and make a guess.
      color_space.GuessGfxColorSpace());
}

const char* GetAllowedVideoDecoders() {
  // This should match the configured lists in //third_party/ffmpeg.
#if BUILDFLAG(USE_PROPRIETARY_CODECS) && BUILDFLAG(ENABLE_FFMPEG_VIDEO_DECODERS)
  return "h264";
#else
  return "";
#endif
}

void ApplyCodecContextSecuritySettings(AVCodecContext* codec_context) {
  // Future versions of ffmpeg may copy the allow list from the format
  // context.
  if (!codec_context->codec_whitelist) {
    // Note: FFmpeg will try to free this string, so we must duplicate it.
    codec_context->codec_whitelist =
        av_strdup(codec_context->codec_type == AVMEDIA_TYPE_AUDIO
                      ? GetAllowedAudioDecoders()
                      : GetAllowedVideoDecoders());
  }

  // Note: This is security sensitive. FFmpeg may not always continue safely
  // in the presence of errors. See https://crbug.com/379418979
  codec_context->err_recognition |= AV_EF_EXPLODE;
}

template <typename T>
void CopyBufferFromConfig(const T& config, AVCodecContext* codec_context) {
  if (config.extra_data().empty()) {
    codec_context->extradata = nullptr;
    codec_context->extradata_size = 0;
    return;
  }
  codec_context->extradata_size = config.extra_data().size();
  codec_context->extradata = reinterpret_cast<uint8_t*>(
      av_malloc(config.extra_data().size() + AV_INPUT_BUFFER_PADDING_SIZE));
  // SAFETY:
  // https://ffmpeg.org/doxygen/6.0/structAVCodecContext.html#abe964316aaaa61967b012efdcced79c4
  // ffmpeg documentation: The allocated memory should be
  // `AV_INPUT_BUFFER_PADDING_SIZE` bytes larger than `extradata_size`. And the
  // memory must be allocated using `av_malloc`.
  //
  // We allocated the appropriate memory according to this rule above and
  // converted it to `base::span` here. So this is safe.
  base::span allocated_extradata = UNSAFE_BUFFERS(
      base::span(codec_context->extradata,
                 static_cast<size_t>(config.extra_data().size() +
                                     AV_INPUT_BUFFER_PADDING_SIZE)));
  auto [extradata, padding] =
      allocated_extradata.split_at(config.extra_data().size());
  extradata.copy_from_nonoverlapping(config.extra_data());
  std::ranges::fill(padding, '\0');
}

struct FlacStreamInfo {
  int sample_rate = 0;
  int channels = 0;
};

// Parses the sample rate and channel count from a FLAC STREAMINFO block in
// `extra_data`, which is either the bare 34-byte block or "fLaC" followed by
// the 4-byte metadata block header and the block. FFmpeg's Ogg FLAC demuxer
// leaves both unset without the FLAC decoder, so FFmpegDemuxer needs this to
// build a valid AudioDecoderConfig before SymphoniaAudioDecoder is created.
std::optional<FlacStreamInfo> ParseFlacStreamInfo(
    base::span<const uint8_t> extra_data) {
  constexpr size_t kStreamInfoSize = 34;
  constexpr size_t kMarkerAndHeaderSize = 8;
  base::span<const uint8_t> stream_info;
  if (extra_data.size() == kStreamInfoSize) {
    stream_info = extra_data;
  } else if (extra_data.size() >= kMarkerAndHeaderSize + kStreamInfoSize &&
             extra_data.first<4>() == base::byte_span_from_cstring("fLaC")) {
    stream_info =
        extra_data.subspan(kMarkerAndHeaderSize).first(kStreamInfoSize);
  } else {
    return std::nullopt;
  }

  // Starting at bit 80: a 20-bit sample rate, then the channel count minus
  // one in 3 bits.
  FlacStreamInfo info;
  info.sample_rate =
      (stream_info[10] << 12) | (stream_info[11] << 4) | (stream_info[12] >> 4);
  info.channels = ((stream_info[12] >> 1) & 0x07) + 1;
  return info;
}

}  // namespace

static const AVRational kMicrosBase = { 1, base::Time::kMicrosecondsPerSecond };

base::TimeDelta ConvertFromTimeBase(const AVRational& time_base,
                                    int64_t timestamp) {
  int64_t microseconds = av_rescale_q(timestamp, time_base, kMicrosBase);
  return base::Microseconds(microseconds);
}

int64_t ConvertToTimeBase(const AVRational& time_base,
                          const base::TimeDelta& timestamp) {
  return av_rescale_q(timestamp.InMicroseconds(), kMicrosBase, time_base);
}

AudioCodec CodecIDToAudioCodec(AVCodecID codec_id) {
  switch (codec_id) {
    case AV_CODEC_ID_AAC:
      return AudioCodec::kAAC;
#if BUILDFLAG(ENABLE_PLATFORM_AC3_EAC3_AUDIO)
    case AV_CODEC_ID_AC3:
      return AudioCodec::kAC3;
    case AV_CODEC_ID_EAC3:
      return AudioCodec::kEAC3;
#endif
    case AV_CODEC_ID_MP3:
      return AudioCodec::kMP3;
    case AV_CODEC_ID_VORBIS:
      return AudioCodec::kVorbis;
    case AV_CODEC_ID_PCM_U8:
    case AV_CODEC_ID_PCM_S16LE:
    case AV_CODEC_ID_PCM_S24LE:
    case AV_CODEC_ID_PCM_S32LE:
    case AV_CODEC_ID_PCM_F32LE:
      return AudioCodec::kPCM;
    case AV_CODEC_ID_PCM_S16BE:
      return AudioCodec::kPCM_S16BE;
    case AV_CODEC_ID_PCM_S24BE:
      return AudioCodec::kPCM_S24BE;
    case AV_CODEC_ID_FLAC:
      return AudioCodec::kFLAC;
    case AV_CODEC_ID_PCM_ALAW:
      return AudioCodec::kPCM_ALAW;
    case AV_CODEC_ID_PCM_MULAW:
      return AudioCodec::kPCM_MULAW;
    case AV_CODEC_ID_OPUS:
      return AudioCodec::kOpus;
    case AV_CODEC_ID_ALAC:
      return AudioCodec::kALAC;
#if BUILDFLAG(ENABLE_PLATFORM_MPEG_H_AUDIO)
    case AV_CODEC_ID_MPEGH_3D_AUDIO:
      return AudioCodec::kMpegHAudio;
#endif
    default:
      DVLOG(1) << "Unknown audio CodecID: " << codec_id;
  }
  return AudioCodec::kUnknown;
}

AVCodecID AudioCodecToCodecID(AudioCodec audio_codec,
                              SampleFormat sample_format) {
  switch (audio_codec) {
    case AudioCodec::kAAC:
      return AV_CODEC_ID_AAC;
    case AudioCodec::kALAC:
      return AV_CODEC_ID_ALAC;
    case AudioCodec::kMP3:
      return AV_CODEC_ID_MP3;
    case AudioCodec::kPCM:
      switch (sample_format) {
        case kSampleFormatU8:
          return AV_CODEC_ID_PCM_U8;
        case kSampleFormatS16:
          return AV_CODEC_ID_PCM_S16LE;
        case kSampleFormatS24:
          return AV_CODEC_ID_PCM_S24LE;
        case kSampleFormatS32:
          return AV_CODEC_ID_PCM_S32LE;
        case kSampleFormatF32:
          return AV_CODEC_ID_PCM_F32LE;
        default:
          DVLOG(1) << "Unsupported sample format: " << sample_format;
      }
      break;
    case AudioCodec::kPCM_S16BE:
      return AV_CODEC_ID_PCM_S16BE;
    case AudioCodec::kPCM_S24BE:
      return AV_CODEC_ID_PCM_S24BE;
    case AudioCodec::kVorbis:
      return AV_CODEC_ID_VORBIS;
    case AudioCodec::kFLAC:
      return AV_CODEC_ID_FLAC;
    case AudioCodec::kPCM_ALAW:
      return AV_CODEC_ID_PCM_ALAW;
    case AudioCodec::kPCM_MULAW:
      return AV_CODEC_ID_PCM_MULAW;
    case AudioCodec::kOpus:
      return AV_CODEC_ID_OPUS;
#if BUILDFLAG(ENABLE_PLATFORM_MPEG_H_AUDIO)
    case AudioCodec::kMpegHAudio:
      return AV_CODEC_ID_MPEGH_3D_AUDIO;
#endif
    default:
      DVLOG(1) << "Unknown AudioCodec: " << audio_codec;
  }
  return AV_CODEC_ID_NONE;
}

// Converts an FFmpeg video codec ID into its corresponding supported codec id.
static VideoCodec CodecIDToVideoCodec(AVCodecID codec_id) {
  switch (codec_id) {
    case AV_CODEC_ID_H264:
      return VideoCodec::kH264;
#if BUILDFLAG(ENABLE_PLATFORM_HEVC)
    case AV_CODEC_ID_HEVC:
      return VideoCodec::kHEVC;
#endif
    case AV_CODEC_ID_THEORA:
      return VideoCodec::kTheora;
    case AV_CODEC_ID_MPEG4:
      return VideoCodec::kMPEG4;
    case AV_CODEC_ID_VP8:
      return VideoCodec::kVP8;
    case AV_CODEC_ID_VP9:
      return VideoCodec::kVP9;
    case AV_CODEC_ID_AV1:
      return VideoCodec::kAV1;
    case AV_CODEC_ID_AV2:
      return VideoCodec::kAV2;
    default:
      DVLOG(1) << "Unknown video CodecID: " << codec_id;
  }
  return VideoCodec::kUnknown;
}

AVCodecID VideoCodecToCodecID(VideoCodec video_codec) {
  switch (video_codec) {
    case VideoCodec::kH264:
      return AV_CODEC_ID_H264;
#if BUILDFLAG(ENABLE_PLATFORM_HEVC)
    case VideoCodec::kHEVC:
      return AV_CODEC_ID_HEVC;
#endif
    case VideoCodec::kTheora:
      return AV_CODEC_ID_THEORA;
    case VideoCodec::kMPEG4:
      return AV_CODEC_ID_MPEG4;
    case VideoCodec::kVP8:
      return AV_CODEC_ID_VP8;
    case VideoCodec::kVP9:
      return AV_CODEC_ID_VP9;
    case VideoCodec::kAV1:
      return AV_CODEC_ID_AV1;
    case VideoCodec::kAV2:
      return AV_CODEC_ID_AV2;
    default:
      DVLOG(1) << "Unknown VideoCodec: " << video_codec;
  }
  return AV_CODEC_ID_NONE;
}

static VideoCodecProfile ProfileIDToVideoCodecProfile(int profile) {
  // Clear out the CONSTRAINED & INTRA flags which are strict subsets of the
  // corresponding profiles with which they're used.
  profile &= ~AV_PROFILE_H264_CONSTRAINED;
  profile &= ~AV_PROFILE_H264_INTRA;
  switch (profile) {
    case AV_PROFILE_H264_BASELINE:
      return H264PROFILE_BASELINE;
    case AV_PROFILE_H264_MAIN:
      return H264PROFILE_MAIN;
    case AV_PROFILE_H264_EXTENDED:
      return H264PROFILE_EXTENDED;
    case AV_PROFILE_H264_HIGH:
      return H264PROFILE_HIGH;
    case AV_PROFILE_H264_HIGH_10:
      return H264PROFILE_HIGH10PROFILE;
    case AV_PROFILE_H264_HIGH_422:
      return H264PROFILE_HIGH422PROFILE;
    case AV_PROFILE_H264_HIGH_444_PREDICTIVE:
      return H264PROFILE_HIGH444PREDICTIVEPROFILE;
    default:
      DVLOG(1) << "Unknown profile id: " << profile;
  }
  return VIDEO_CODEC_PROFILE_UNKNOWN;
}

static int VideoCodecProfileToProfileID(VideoCodecProfile profile) {
  switch (profile) {
    case H264PROFILE_BASELINE:
      return AV_PROFILE_H264_BASELINE;
    case H264PROFILE_MAIN:
      return AV_PROFILE_H264_MAIN;
    case H264PROFILE_EXTENDED:
      return AV_PROFILE_H264_EXTENDED;
    case H264PROFILE_HIGH:
      return AV_PROFILE_H264_HIGH;
    case H264PROFILE_HIGH10PROFILE:
      return AV_PROFILE_H264_HIGH_10;
    case H264PROFILE_HIGH422PROFILE:
      return AV_PROFILE_H264_HIGH_422;
    case H264PROFILE_HIGH444PREDICTIVEPROFILE:
      return AV_PROFILE_H264_HIGH_444_PREDICTIVE;
    default:
      DVLOG(1) << "Unknown VideoCodecProfile: " << profile;
  }
  return AV_PROFILE_UNKNOWN;
}

SampleFormat AVSampleFormatToSampleFormat(AVSampleFormat sample_format,
                                          AVCodecID codec_id) {
  switch (sample_format) {
    case AV_SAMPLE_FMT_U8:
      return kSampleFormatU8;
    case AV_SAMPLE_FMT_S16:
      return kSampleFormatS16;
    case AV_SAMPLE_FMT_S32:
      if (codec_id == AV_CODEC_ID_PCM_S24LE)
        return kSampleFormatS24;
      else
        return kSampleFormatS32;
    case AV_SAMPLE_FMT_FLT:
      return kSampleFormatF32;
    case AV_SAMPLE_FMT_S16P:
      return kSampleFormatPlanarS16;
    case  AV_SAMPLE_FMT_S32P:
      return kSampleFormatPlanarS32;
    case AV_SAMPLE_FMT_FLTP:
      return kSampleFormatPlanarF32;
    default:
      switch (codec_id) {
        case AV_CODEC_ID_PCM_U8:
          return kSampleFormatU8;
        case AV_CODEC_ID_PCM_S16LE:
          return kSampleFormatS16;
        case AV_CODEC_ID_PCM_S24LE:
          return kSampleFormatS24;
        case AV_CODEC_ID_PCM_S32LE:
          return kSampleFormatS32;
        case AV_CODEC_ID_PCM_F32LE:
          return kSampleFormatF32;
        default:
      }
      DVLOG(1) << "Unknown AVSampleFormat: " << sample_format;
  }
  // In all cases except for PCM and bitstream formats, this value doesn't
  // matter. All current decoders will try to decode to float planar. As
  // such we just return float planar for unknown values. When ffmpeg is
  // configured without parsers and decoders, it will always return unknown.
  return kSampleFormatPlanarF32;
}

static AVSampleFormat SampleFormatToAVSampleFormat(SampleFormat sample_format) {
  switch (sample_format) {
    case kSampleFormatU8:
      return AV_SAMPLE_FMT_U8;
    case kSampleFormatS16:
      return AV_SAMPLE_FMT_S16;
    // pcm_s24le is treated as a codec with sample format s32 in ffmpeg
    case kSampleFormatS24:
    case kSampleFormatS32:
      return AV_SAMPLE_FMT_S32;
    case kSampleFormatF32:
      return AV_SAMPLE_FMT_FLT;
    case kSampleFormatPlanarS16:
      return AV_SAMPLE_FMT_S16P;
    case kSampleFormatPlanarF32:
      return AV_SAMPLE_FMT_FLTP;
    default:
      DVLOG(1) << "Unknown SampleFormat: " << sample_format;
  }
  return AV_SAMPLE_FMT_NONE;
}

bool AVCodecContextToAudioDecoderConfig(const AVCodecContext* codec_context,
                                        EncryptionScheme encryption_scheme,
                                        AudioDecoderConfig* config) {
  DCHECK_EQ(codec_context->codec_type, AVMEDIA_TYPE_AUDIO);

  AudioCodec codec = CodecIDToAudioCodec(codec_context->codec_id);

  SampleFormat sample_format = AVSampleFormatToSampleFormat(
      codec_context->sample_fmt, codec_context->codec_id);

  int channels = codec_context->ch_layout.nb_channels;
  int sample_rate = codec_context->sample_rate;

  // Opus always decodes at 48 kHz, whatever rate the container reports.
  // FFmpeg's Opus decoder used to set this while probing the stream.
  if (codec == AudioCodec::kOpus) {
    sample_rate = kOpusDefaultSampleRate;
  }

  // Some containers, such as Ogg, only carry FLAC's channel count and sample
  // rate in STREAMINFO, which FFmpeg's FLAC decoder used to read while probing
  // the stream.
  if (codec == AudioCodec::kFLAC && (channels <= 0 || sample_rate <= 0)) {
    if (std::optional<FlacStreamInfo> info =
            ParseFlacStreamInfo(AVCodecContextExtraDataToSpan(codec_context))) {
      if (channels <= 0) {
        channels = info->channels;
      }
      if (sample_rate <= 0) {
        sample_rate = info->sample_rate;
      }
    }
  }

  ChannelLayout channel_layout =
      ChannelLayoutToChromeChannelLayout(codec_context->ch_layout);

  // If there is a mismatch of `channel_layout` and `nb_channels`, we trust the
  // count. We skip this check for DISCRETE layouts since it does not have a
  // specific channel count.
  if (channel_layout != CHANNEL_LAYOUT_DISCRETE &&
      ChannelLayoutToChannelCount(channel_layout) != channels) {
    channel_layout = GuessChannelLayout(channels);
  }

  switch (codec) {
    // For AC3/EAC3 we enable only demuxing, but not decoding, so FFmpeg does
    // not fill |sample_fmt|.
    case AudioCodec::kAC3:
    case AudioCodec::kEAC3:
#if BUILDFLAG(ENABLE_PLATFORM_AC3_EAC3_AUDIO)
      // The spec for AC3/EAC3 audio is ETSI TS 102 366. According to sections
      // F.3.1 and F.5.1 in that spec the sample_format for AC3/EAC3 must be 16.
      sample_format = kSampleFormatS16;
      break;
#else
      NOTREACHED();
#endif
#if BUILDFLAG(ENABLE_PLATFORM_MPEG_H_AUDIO)
    case AudioCodec::kMpegHAudio:
      channel_layout = CHANNEL_LAYOUT_BITSTREAM;
      sample_format = kSampleFormatMpegHAudio;
      break;
#endif

    default:
      break;
  }

  base::TimeDelta seek_preroll;
  if (codec_context->seek_preroll > 0 && sample_rate > 0) {
    seek_preroll = base::Microseconds(codec_context->seek_preroll * 1000000.0 /
                                      sample_rate);
  }

  // AVStream occasionally has invalid extra data. See http://crbug.com/517163
  if ((codec_context->extradata_size == 0) !=
      (codec_context->extradata == nullptr)) {
    DLOG(ERROR) << __func__
                << (codec_context->extradata == nullptr ? " NULL" : " Non-NULL")
                << " extra data cannot have size of "
                << codec_context->extradata_size << ".";
    return false;
  }

  std::vector<uint8_t> extra_data;
  if (codec_context->extradata_size > 0) {
    extra_data.resize(codec_context->extradata_size);
    base::span(extra_data)
        .copy_from_nonoverlapping(AVCodecContextExtraDataToSpan(codec_context));
  }

  // FFmpeg exports AAC edit list padding in
  // AVCodecParameters::initial_padding, which propagates to
  // codec_context->delay. AAC does not have a pipeline decoder delay, and
  // this padding is already discarded using container-level discard padding.
  // Pass 0 here to prevent AudioDiscardHelper from treating it as decoder
  // delay and failing.
  int codec_delay = codec_context->delay;
  if (codec == AudioCodec::kAAC) {
    codec_delay = 0;
  }

  config->Initialize(codec, sample_format, {channel_layout, channels},
                     sample_rate, extra_data, encryption_scheme, seek_preroll,
                     codec_delay);

#if BUILDFLAG(ENABLE_PLATFORM_AC3_EAC3_AUDIO)
  // These are bitstream formats unknown to ffmpeg, so they don't have
  // a known sample format size.
  if (codec == AudioCodec::kAC3 || codec == AudioCodec::kEAC3)
    return true;
#endif
#if BUILDFLAG(ENABLE_PLATFORM_MPEG_H_AUDIO)
  if (codec == AudioCodec::kMpegHAudio)
    return true;
#endif

#if BUILDFLAG(USE_PROPRIETARY_CODECS)
  if (codec == AudioCodec::kAAC) {
    // TODO(dalecurtis): Just use the profile from the codec context if ffmpeg
    // ever starts supporting xHE-AAC.
    // FFmpeg provides the (defined_profile - 1) for AVCodecContext::profile
    if (codec_context->profile == AV_PROFILE_UNKNOWN ||
        codec_context->profile == mp4::AAC::kXHeAAcType - 1) {
      // Errors aren't fatal here, so just drop any MediaLog messages.
      NullMediaLog media_log;
      mp4::AAC aac_parser;
      if (aac_parser.Parse(extra_data, &media_log))
        config->set_profile(aac_parser.GetProfile());
    }
  }
#endif

  return true;
}

std::unique_ptr<AVCodecContext, ScopedPtrAVFreeContext>
AVStreamToAVCodecContext(const AVStream* stream) {
  std::unique_ptr<AVCodecContext, ScopedPtrAVFreeContext> codec_context(
      avcodec_alloc_context3(nullptr));
  if (avcodec_parameters_to_context(codec_context.get(), stream->codecpar) <
      0) {
    return nullptr;
  }

  ApplyCodecContextSecuritySettings(codec_context.get());
  return codec_context;
}

bool AVStreamToAudioDecoderConfig(const AVStream* stream,
                                  AudioDecoderConfig* config) {
  std::unique_ptr<AVCodecContext, ScopedPtrAVFreeContext> codec_context(
      AVStreamToAVCodecContext(stream));
  if (!codec_context)
    return false;

  return AVCodecContextToAudioDecoderConfig(
      codec_context.get(), GetEncryptionScheme(stream), config);
}

void AudioDecoderConfigToAVCodecContext(const AudioDecoderConfig& config,
                                        AVCodecContext* codec_context) {
  codec_context->codec_type = AVMEDIA_TYPE_AUDIO;
  codec_context->codec_id = AudioCodecToCodecID(config.codec(),
                                                config.sample_format());
  codec_context->sample_fmt = SampleFormatToAVSampleFormat(
      config.sample_format());

  // TODO(scherkus): should we set |channel_layout|? I'm not sure if FFmpeg uses
  // said information to decode.
  codec_context->ch_layout.nb_channels = config.channels();
  codec_context->sample_rate = config.samples_per_second();

  CopyBufferFromConfig(config, codec_context);
  ApplyCodecContextSecuritySettings(codec_context);
}

bool AVStreamToVideoDecoderConfig(const AVStream* stream,
                                  VideoDecoderConfig* config) {
  std::unique_ptr<AVCodecContext, ScopedPtrAVFreeContext> codec_context(
      AVStreamToAVCodecContext(stream));
  if (!codec_context)
    return false;

  // TODO(vrk): This assumes decoded frame data starts at (0, 0), which is true
  // for now, but may not always be true forever. Fix this in the future.
  gfx::Rect visible_rect(codec_context->width, codec_context->height);
  gfx::Size coded_size = visible_rect.size();
  gfx::HDRMetadata hdr_metadata;

  // In some cases a container may have a DAR but no PAR, but FFmpeg translates
  // everything to PAR. It is possible to get the render width and height, but I
  // didn't find a way to determine whether that should be preferred to the PAR.
  VideoAspectRatio aspect_ratio;
  if (stream->sample_aspect_ratio.num) {
    aspect_ratio = VideoAspectRatio::PAR(stream->sample_aspect_ratio.num,
                                         stream->sample_aspect_ratio.den);
  } else if (codec_context->sample_aspect_ratio.num) {
    aspect_ratio =
        VideoAspectRatio::PAR(codec_context->sample_aspect_ratio.num,
                              codec_context->sample_aspect_ratio.den);
  }

  // Used to guess color space and to create the config. The first use should
  // probably change to coded size, and the second should be removed as part of
  // crbug.com/1214061.
  gfx::Size natural_size = aspect_ratio.GetNaturalSize(visible_rect);

  VideoCodec codec = CodecIDToVideoCodec(codec_context->codec_id);

  // Without the ffmpeg decoder configured, libavformat is unable to get the
  // profile, format, or coded size. So choose sensible defaults and let
  // decoders fail later if the configuration is actually unsupported.
  //
  // TODO(chcunningham): We need real profiles for all of the codecs below to
  // actually handle capabilities requests correctly. http://crbug.com/784610
  VideoCodecProfile profile = VIDEO_CODEC_PROFILE_UNKNOWN;

  // Prefer the color space found by libavcodec if available
  VideoColorSpace color_space =
      VideoColorSpace(codec_context->color_primaries, codec_context->color_trc,
                      codec_context->colorspace,
                      codec_context->color_range == AVCOL_RANGE_JPEG
                          ? gfx::ColorSpace::RangeID::FULL
                          : gfx::ColorSpace::RangeID::LIMITED);
  VideoPixelFormat pixel_format =
      AVPixelFormatToVideoPixelFormat(codec_context->pix_fmt);
  VideoDecoderConfig::AlphaMode alpha_mode = GetAlphaMode(stream);
  VideoChromaSampling chroma_sampling =
      VideoPixelFormatToChromaSampling(pixel_format);

  // AVCodecContext occasionally has invalid extra data. See
  // http://crbug.com/517163
  if (codec_context->extradata != nullptr &&
      codec_context->extradata_size == 0) {
    DLOG(ERROR) << __func__ << " Non-Null extra data cannot have size of 0.";
    return false;
  }

  std::vector<uint8_t> extra_data;
  if (codec_context->extradata_size > 0) {
    extra_data.resize(codec_context->extradata_size);
    base::span(extra_data)
        .copy_from_nonoverlapping(
            AVCodecContextExtraDataToSpan(codec_context.get()));
  }

  switch (codec) {
#if BUILDFLAG(USE_PROPRIETARY_CODECS)
    case VideoCodec::kH264: {
      profile = ProfileIDToVideoCodecProfile(codec_context->profile);
      // if the profile is still unknown, try to extract it from
      // the extradata using the internal parser
      if (profile == VIDEO_CODEC_PROFILE_UNKNOWN && codec_context->extradata &&
          codec_context->extradata_size) {
        mp4::AVCDecoderConfigurationRecord avc_config;
        if (avc_config.Parse(
                AVCodecContextExtraDataToSpan(codec_context.get()))) {
          profile = ProfileIDToVideoCodecProfile(avc_config.profile_indication);
        }
      }
      // All the heuristics failed, let's assign a default profile
      if (profile == VIDEO_CODEC_PROFILE_UNKNOWN)
        profile = H264PROFILE_BASELINE;
      break;
    }
#if BUILDFLAG(ENABLE_PLATFORM_HEVC)
    case VideoCodec::kHEVC: {
      int hevc_profile = -1;
      // We need to parse extradata each time, because we won't add ffmpeg
      // hevc decoder & parser to chromium and codec_context->profile
      // should always be FF_PROFILE_UNKNOWN (-99) here
      if (codec_context->extradata && codec_context->extradata_size) {
        mp4::HEVCDecoderConfigurationRecord hevc_config;
        if (hevc_config.Parse(
                AVCodecContextExtraDataToSpan(codec_context.get()))) {
          hevc_profile = hevc_config.general_profile_idc;
#if BUILDFLAG(ENABLE_HEVC_PARSER_AND_HW_DECODER)
          if (!color_space.IsSpecified()) {
            // We should try to parsed color space from SPS if the
            // result from libavcodec is not specified in case
            // that some encoder not write extra colorspace info to
            // the container
            color_space = hevc_config.GetColorSpace();
          }
          hdr_metadata = hevc_config.GetHDRMetadata();
          alpha_mode = hevc_config.GetAlphaMode();
          chroma_sampling = hevc_config.GetChromaSampling();
#endif  // BUILDFLAG(ENABLE_HEVC_PARSER_AND_HW_DECODER)
        }
      }
      // The values of general_profile_idc are taken from the HEVC standard, see
      // the latest https://www.itu.int/rec/T-REC-H.265/en
      switch (hevc_profile) {
        case 1:
          profile = HEVCPROFILE_MAIN;
          break;
        case 2:
          profile = HEVCPROFILE_MAIN10;
          break;
        case 3:
          profile = HEVCPROFILE_MAIN_STILL_PICTURE;
          break;
        case 4:
          profile = HEVCPROFILE_REXT;
          break;
        case 5:
          profile = HEVCPROFILE_HIGH_THROUGHPUT;
          break;
        case 6:
          profile = HEVCPROFILE_MULTIVIEW_MAIN;
          break;
        case 7:
          profile = HEVCPROFILE_SCALABLE_MAIN;
          break;
        case 8:
          profile = HEVCPROFILE_3D_MAIN;
          break;
        case 9:
          profile = HEVCPROFILE_SCREEN_EXTENDED;
          break;
        case 10:
          profile = HEVCPROFILE_SCALABLE_REXT;
          break;
        case 11:
          profile = HEVCPROFILE_HIGH_THROUGHPUT_SCREEN_EXTENDED;
          break;
        default:
          // Always assign a default if all heuristics fail.
          profile = HEVCPROFILE_MAIN;
          break;
      }
      break;
    }
#endif  // BUILDFLAG(ENABLE_PLATFORM_HEVC)
#endif  // BUILDFLAG(USE_PROPRIETARY_CODECS)
    case VideoCodec::kVP8:
      profile = VP8PROFILE_ANY;
      break;
    case VideoCodec::kVP9:
      switch (codec_context->profile) {
        case AV_PROFILE_VP9_0:
          profile = VP9PROFILE_PROFILE0;
          break;
        case AV_PROFILE_VP9_1:
          profile = VP9PROFILE_PROFILE1;
          break;
        case AV_PROFILE_VP9_2:
          profile = VP9PROFILE_PROFILE2;
          break;
        case AV_PROFILE_VP9_3:
          profile = VP9PROFILE_PROFILE3;
          break;
        default:
          profile = VP9PROFILE_MIN;
          break;
      }
      break;
#if BUILDFLAG(ENABLE_AV1_DECODER)
    case VideoCodec::kAV1:
      profile = AV1PROFILE_PROFILE_MAIN;
      if (codec_context->extradata && codec_context->extradata_size) {
        mp4::AV1CodecConfigurationRecord av1_config;
        if (av1_config.Parse(
                AVCodecContextExtraDataToSpan(codec_context.get()))) {
          profile = av1_config.profile;
        } else {
          DLOG(WARNING) << "Failed to parse AV1 extra data for profile.";
        }
      }
      break;
#endif  // BUILDFLAG(ENABLE_AV1_DECODER)
#if BUILDFLAG(ENABLE_DAV2D_DECODER)
    case VideoCodec::kAV2: {
      profile = AV2PROFILE_MAIN_420_10_IP0;
      const base::span<const uint8_t> extradata_span =
          (codec_context->extradata && codec_context->extradata_size > 0)
              ? AVCodecContextExtraDataToSpan(codec_context.get())
              : base::span<const uint8_t>();
      const bool is_out_of_band_tag =
          codec_context->codec_tag == MKTAG('a', 'v', '2', 'E');
      const bool is_in_band_tag =
          codec_context->codec_tag == MKTAG('a', 'v', '2', 'e');

      mp4::AV2CodecConfigurationRecord av2_config;
      if (!is_in_band_tag && extradata_span.size() >= 4u &&
          av2_config.Parse(extradata_span)) {
        profile = av2_config.profile;
        extra_data = std::move(av2_config.config_obus);
        break;
      }
      if (is_out_of_band_tag) {
        DLOG(WARNING) << "Failed to parse AV2 out-of-band extra data.";
        return false;
      }
      if (!extradata_span.empty() || is_in_band_tag) {
        mp4::InBandAV2CodecConfigurationRecord inband_av2_config;
        if (extradata_span.size() == 2u &&
            inband_av2_config.Parse(extradata_span)) {
          profile = inband_av2_config.profile;
        } else {
          DLOG(WARNING) << "Failed to parse AV2 extra data.";
        }
        extra_data.clear();
      }
      break;
    }
#endif  // BUILDFLAG(ENABLE_DAV2D_DECODER)
    case VideoCodec::kTheora:
      profile = THEORAPROFILE_ANY;
      break;
    default:
      profile = ProfileIDToVideoCodecProfile(codec_context->profile);
  }

  if (!color_space.IsSpecified()) {
    // VP9 frames may have color information, but that information cannot
    // express new color spaces, like HDR. For that reason, color space
    // information from the container should take precedence over color space
    // information from the VP9 stream. However, if we infer the color space
    // based on resolution here, it looks as if it came from the container.
    // Since this inference causes color shifts and is slated to go away
    // we just skip it for VP9 and leave the color space undefined, which
    // will make the VP9 decoder behave correctly..
    // We also ignore the resolution for AV1, since it's new and it's easy
    // to make it behave correctly from the get-go.
    // TODO(hubbe): Skip this inference for all codecs.
    if (codec_context->codec_id != AV_CODEC_ID_VP9 &&
        codec_context->codec_id != AV_CODEC_ID_AV1 &&
        codec_context->codec_id != AV_CODEC_ID_AV2) {
      // Otherwise, assume that SD video is usually Rec.601, and HD is usually
      // Rec.709.
      color_space = (natural_size.height() < 720) ? VideoColorSpace::REC601()
                                                  : VideoColorSpace::REC709();
    }
  } else if ((codec_context->codec_id == AV_CODEC_ID_HEVC ||
              codec_context->codec_id == AV_CODEC_ID_H264) &&
             codec_context->colorspace == AVCOL_SPC_RGB &&
             chroma_sampling != VideoChromaSampling::k444) {
    // Some H.264/H.265 videos contain a VUI that specifies a color matrix of
    // GBR, when they are actually ordinary YUV. Default to BT.709 if the format
    // is not 4:4:4 as GBR is only reasonable for 4:4:4 content. See
    // crbug.com/40682932, crbug.com/341266991, crbug.com/342003180, and
    // crbug.com/343014700.
    color_space = VideoColorSpace::REC709();
  } else if (codec_context->codec_id == AV_CODEC_ID_HEVC &&
             !color_space.IsSpecified() &&
             AVPixelFormatToVideoPixelFormat(codec_context->pix_fmt) ==
                 PIXEL_FORMAT_I420) {
    // Some HEVC SDR content encoded by the Adobe Premiere HW HEVC encoder has
    // invalid primaries but valid transfer and matrix, and some HEVC SDR
    // content encoded by web camera has invalid primaries and transfer, this
    // will cause IsHevcProfileSupported return "false" and fail to playback.
    // make a guess can at least make these videos able to play. See
    // crbug.com/1374270.
    color_space = GetGuessedColorSpace(color_space);
  }

  VideoTransformation video_transformation = VideoTransformation();
  VideoSpatialFormat spatial_format;
  for (const auto& side_data :
       AVCodecParametersCodedSideToSpan(stream->codecpar)) {
    switch (side_data.type) {
      case AV_PKT_DATA_DISPLAYMATRIX: {
        constexpr size_t kNumElements = 3 * 3;
        CHECK_EQ(side_data.size, sizeof(int32_t) * kNumElements);
        // SAFETY: The FFmpeg API guarantees that `side_data.data` is a valid
        // pointer to `side_data.size` bytes of data. The size is checked to be
        // 3x3 matrix of int32_t.
        // See:
        // https://ffmpeg.org/doxygen/trunk/group__lavc__packet__side__data.html#gga9a80bfcacc586b483a973272800edb97aab8c149a1e6c67aad340733becec87e1
        video_transformation = VideoTransformation::FromFFmpegDisplayMatrix(
            UNSAFE_BUFFERS(base::span<const int32_t, kNumElements>(
                reinterpret_cast<const int32_t*>(side_data.data),
                kNumElements)));
        break;
      }
      case AV_PKT_DATA_MASTERING_DISPLAY_METADATA: {
        AVMasteringDisplayMetadata* mdcv =
            reinterpret_cast<AVMasteringDisplayMetadata*>(side_data.data);
        skhdr::MasteringDisplayColorVolume sk_mdcv;
        if (mdcv->has_primaries) {
          sk_mdcv.fDisplayPrimaries = {
              static_cast<float>(av_q2d(mdcv->display_primaries[0][0])),
              static_cast<float>(av_q2d(mdcv->display_primaries[0][1])),
              static_cast<float>(av_q2d(mdcv->display_primaries[1][0])),
              static_cast<float>(av_q2d(mdcv->display_primaries[1][1])),
              static_cast<float>(av_q2d(mdcv->display_primaries[2][0])),
              static_cast<float>(av_q2d(mdcv->display_primaries[2][1])),
              static_cast<float>(av_q2d(mdcv->white_point[0])),
              static_cast<float>(av_q2d(mdcv->white_point[1])),
          };
        }
        if (mdcv->has_luminance) {
          sk_mdcv.fMaximumDisplayMasteringLuminance =
              av_q2d(mdcv->max_luminance);
          sk_mdcv.fMinimumDisplayMasteringLuminance =
              av_q2d(mdcv->min_luminance);
        }

        // TODO(crbug.com/40268540): Consider rejecting metadata that
        // does not specify all values.
        if (mdcv->has_primaries || mdcv->has_luminance) {
          hdr_metadata.SetMDCV(sk_mdcv);
        }
        break;
      }
      case AV_PKT_DATA_CONTENT_LIGHT_LEVEL: {
        AVContentLightMetadata* clli =
            reinterpret_cast<AVContentLightMetadata*>(side_data.data);
        hdr_metadata.SetCLLI(skhdr::ContentLightLevelInformation::MakeUint16(
            /*maxCLL=*/clli->MaxCLL,
            /*maxFALL=*/clli->MaxFALL));
        break;
      }
#if BUILDFLAG(ENABLE_PLATFORM_DOLBY_VISION)
      case AV_PKT_DATA_DOVI_CONF: {
        AVDOVIDecoderConfigurationRecord* dovi =
            reinterpret_cast<AVDOVIDecoderConfigurationRecord*>(side_data.data);
        VideoType type;
        type.codec = VideoCodec::kDolbyVision;
        type.level = dovi->dv_level;
        type.color_space = color_space;
        type.hdr_metadata_type = gfx::HdrMetadataType::kNone;
        switch (dovi->dv_profile) {
          case 0:
            type.profile = VideoCodecProfile::DOLBYVISION_PROFILE0;
            break;
          case 5:
            type.profile = VideoCodecProfile::DOLBYVISION_PROFILE5;
            break;
          case 7:
            type.profile = VideoCodecProfile::DOLBYVISION_PROFILE7;
            break;
          case 8:
            type.profile = VideoCodecProfile::DOLBYVISION_PROFILE8;
            break;
          case 9:
            type.profile = VideoCodecProfile::DOLBYVISION_PROFILE9;
            break;
          default:
            type.profile = VideoCodecProfile::VIDEO_CODEC_PROFILE_UNKNOWN;
            break;
        }

        auto dv_color_space = mp4::ParseDolbyVisionColorSpace(
            type.profile, dovi->dv_bl_signal_compatibility_id);
        if (dv_color_space.IsSpecified()) {
          type.color_space = dv_color_space;
        }

        // Treat dolby vision contents as dolby vision codec only if the
        // device support clear DV decoding, otherwise use the original
        // HEVC or AVC codec and profile.
        if (media::IsDecoderSupportedVideoType(type)) {
          codec = type.codec;
          profile = type.profile;
          color_space = type.color_space;
        }
        break;
      }
#endif  // BUILDFLAG(ENABLE_PLATFORM_DOLBY_VISION)
      case AV_PKT_DATA_STEREO3D: {
        const AVStereo3D* stereo =
            reinterpret_cast<const AVStereo3D*>(side_data.data);
        // We do not support inverted stereoscopic layouts yet.
        if ((stereo->flags & AV_STEREO3D_FLAG_INVERT) != 0) {
          spatial_format.stereo_mode = VideoStereoMode::kMono;
          break;
        }
        switch (stereo->type) {
          case AV_STEREO3D_SIDEBYSIDE:
            spatial_format.stereo_mode = VideoStereoMode::kSideBySideLeftFirst;
            break;
          case AV_STEREO3D_TOPBOTTOM:
            spatial_format.stereo_mode = VideoStereoMode::kTopBottomLeftFirst;
            break;
          default:
            spatial_format.stereo_mode = VideoStereoMode::kMono;
            break;
        }
        break;
      }
      case AV_PKT_DATA_SPHERICAL: {
        const AVSphericalMapping* spherical =
            reinterpret_cast<const AVSphericalMapping*>(side_data.data);
        switch (spherical->projection) {
          case AV_SPHERICAL_EQUIRECTANGULAR:
            spatial_format.projection_type = VideoProjectionType::kEquirect360;
            break;
          case AV_SPHERICAL_HALF_EQUIRECTANGULAR:
            spatial_format.projection_type = VideoProjectionType::kEquirect180;
            break;
          case AV_SPHERICAL_EQUIRECTANGULAR_TILE: {
            const uint32_t kEquirect180Threshold = 0x30000000;
            if (spherical->bound_left >= kEquirect180Threshold &&
                spherical->bound_right >= kEquirect180Threshold) {
              spatial_format.projection_type =
                  VideoProjectionType::kEquirect180;
            } else {
              spatial_format.projection_type =
                  VideoProjectionType::kEquirect360;
            }
            break;
          }
          default:
            spatial_format.projection_type = VideoProjectionType::kNone;
            break;
        }
        break;
      }
      default:
        break;
    }
  }

  // TODO(tmathmeyer) ffmpeg can't provide us with an actual video rotation yet.
  config->Initialize(codec, profile, alpha_mode, color_space,
                     video_transformation, coded_size, visible_rect,
                     natural_size, extra_data, GetEncryptionScheme(stream));
  // Set the aspect ratio explicitly since our version hasn't been rounded.
  config->set_aspect_ratio(aspect_ratio);
  config->set_spatial_format(spatial_format);

  config->set_hdr_metadata(hdr_metadata);

  return true;
}

void VideoDecoderConfigToAVCodecContext(
    const VideoDecoderConfig& config,
    AVCodecContext* codec_context) {
  codec_context->codec_type = AVMEDIA_TYPE_VIDEO;
  codec_context->codec_id = VideoCodecToCodecID(config.codec());
  codec_context->profile = VideoCodecProfileToProfileID(config.profile());
  codec_context->coded_width = config.coded_size().width();
  codec_context->coded_height = config.coded_size().height();
  if (config.color_space_info().range() == gfx::ColorSpace::RangeID::FULL) {
    codec_context->color_range = AVCOL_RANGE_JPEG;
  }

  CopyBufferFromConfig(config, codec_context);
  ApplyCodecContextSecuritySettings(codec_context);
}

ChannelLayout ChannelLayoutToChromeChannelLayout(
    const AVChannelLayout& layout) {
  // We currently register 1st order ambisonics (which has 4 channels) to be
  // seen as a QUAD channel layout. While this is incorrect (and DISCRETE would
  // be more appropriate), we opt to preserve the historical behavior. Fixing
  // this behavior might require a substantial update, to prevent loss of
  // information in the case of downmixing (both from QUAD or DISCRETE).
  // However, UMAs have shown that the number of ambisonic playbacks is
  // practically zero, so we should only update this path if we receive actual
  // user complaints.

  switch (layout.u.mask) {
    case AV_CH_LAYOUT_MONO:
      return CHANNEL_LAYOUT_MONO;
    case AV_CH_LAYOUT_STEREO:
      return CHANNEL_LAYOUT_STEREO;
    case AV_CH_LAYOUT_2POINT1:
      return CHANNEL_LAYOUT_2POINT1;
    case AV_CH_LAYOUT_2_1:
      return CHANNEL_LAYOUT_2_1;
    case AV_CH_LAYOUT_SURROUND:
      return CHANNEL_LAYOUT_SURROUND;
    case AV_CH_LAYOUT_3POINT1:
      return CHANNEL_LAYOUT_3_1;
    case AV_CH_LAYOUT_4POINT0:
      return CHANNEL_LAYOUT_4_0;
    case AV_CH_LAYOUT_4POINT1:
      return CHANNEL_LAYOUT_4_1;
    case AV_CH_LAYOUT_2_2:
      return CHANNEL_LAYOUT_2_2;
    case AV_CH_LAYOUT_QUAD:
      return CHANNEL_LAYOUT_QUAD;
    case AV_CH_LAYOUT_5POINT0:
      return CHANNEL_LAYOUT_5_0;
    case AV_CH_LAYOUT_5POINT1:
      return CHANNEL_LAYOUT_5_1;
    case AV_CH_LAYOUT_5POINT0_BACK:
      return CHANNEL_LAYOUT_5_0_BACK;
    case AV_CH_LAYOUT_5POINT1_BACK:
      return CHANNEL_LAYOUT_5_1_BACK;
    case AV_CH_LAYOUT_6POINT0:
      return CHANNEL_LAYOUT_6_0;
    case AV_CH_LAYOUT_6POINT0_FRONT:
      return CHANNEL_LAYOUT_6_0_FRONT;
    case AV_CH_LAYOUT_HEXAGONAL:
      return CHANNEL_LAYOUT_HEXAGONAL;
    case AV_CH_LAYOUT_6POINT1:
      return CHANNEL_LAYOUT_6_1;
    case AV_CH_LAYOUT_6POINT1_BACK:
      return CHANNEL_LAYOUT_6_1_BACK;
    case AV_CH_LAYOUT_6POINT1_FRONT:
      return CHANNEL_LAYOUT_6_1_FRONT;
    case AV_CH_LAYOUT_7POINT0:
      return CHANNEL_LAYOUT_7_0;
    case AV_CH_LAYOUT_7POINT0_FRONT:
      return CHANNEL_LAYOUT_7_0_FRONT;
    case AV_CH_LAYOUT_7POINT1:
      return CHANNEL_LAYOUT_7_1;
    case AV_CH_LAYOUT_7POINT1_WIDE:
      return CHANNEL_LAYOUT_7_1_WIDE;
    case AV_CH_LAYOUT_7POINT1_WIDE_BACK:
      return CHANNEL_LAYOUT_7_1_WIDE_BACK;
    case AV_CH_LAYOUT_OCTAGONAL:
      return CHANNEL_LAYOUT_OCTAGONAL;
    case AV_CH_LAYOUT_STEREO_DOWNMIX:
      return CHANNEL_LAYOUT_STEREO_DOWNMIX;
    case AV_CH_FRONT_CENTER | AV_CH_LOW_FREQUENCY:
      return CHANNEL_LAYOUT_1_1;
    case AV_CH_FRONT_LEFT | AV_CH_FRONT_RIGHT | AV_CH_LOW_FREQUENCY |
        AV_CH_BACK_CENTER:
      return CHANNEL_LAYOUT_3_1_BACK;
    case AV_CH_LAYOUT_5POINT1POINT4_BACK:
      return CHANNEL_LAYOUT_5_1_4;
    case AV_CH_LAYOUT_7POINT1POINT4_BACK:
      return CHANNEL_LAYOUT_7_1_4;
    default:
      // FFmpeg channel_layout is 0 for .wav and .mp3.  Attempt to guess layout
      // based on the channel count.
      return GuessChannelLayout(layout.nb_channels);
  }
}

#if !defined(ARCH_CPU_LITTLE_ENDIAN)
#error The code below assumes little-endianness.
#endif

VideoPixelFormat AVPixelFormatToVideoPixelFormat(AVPixelFormat pixel_format) {
  // The YUVJ alternatives are FFmpeg's (deprecated, but still in use) way to
  // specify a pixel format and full range color combination.
  switch (pixel_format) {
    case AV_PIX_FMT_YUV444P:
    case AV_PIX_FMT_YUVJ444P:
    case AV_PIX_FMT_GBRP:
      return PIXEL_FORMAT_I444;

    case AV_PIX_FMT_YUV420P:
    case AV_PIX_FMT_YUVJ420P:
      return PIXEL_FORMAT_I420;

    case AV_PIX_FMT_YUV422P:
    case AV_PIX_FMT_YUVJ422P:
      return PIXEL_FORMAT_I422;

    case AV_PIX_FMT_YUVA420P:
      return PIXEL_FORMAT_I420A;

    // Default to 10-bit pixel formats for 9-bits since they are non-standard
    // and were never seen in the wild.
    case AV_PIX_FMT_YUV420P9LE:
    case AV_PIX_FMT_YUV420P10LE:
      return PIXEL_FORMAT_YUV420P10;
    case AV_PIX_FMT_YUV420P12LE:
      return PIXEL_FORMAT_YUV420P12;

    case AV_PIX_FMT_YUV422P9LE:
    case AV_PIX_FMT_YUV422P10LE:
      return PIXEL_FORMAT_YUV422P10;
    case AV_PIX_FMT_YUV422P12LE:
      return PIXEL_FORMAT_YUV422P12;

    case AV_PIX_FMT_YUV444P9LE:
    case AV_PIX_FMT_GBRP9LE:
    case AV_PIX_FMT_YUV444P10LE:
    case AV_PIX_FMT_GBRP10LE:
      return PIXEL_FORMAT_YUV444P10;
    case AV_PIX_FMT_YUV444P12LE:
    case AV_PIX_FMT_GBRP12LE:
      return PIXEL_FORMAT_YUV444P12;

    default:
      // FFmpeg knows more pixel formats than Chromium cares about.
      DVLOG(1) << "Unsupported pixel format: " << pixel_format;
      return PIXEL_FORMAT_UNKNOWN;
  }
}

std::string AVErrorToString(int errnum) {
  char errbuf[AV_ERROR_MAX_STRING_SIZE] = {};
  av_strerror(errnum, errbuf, AV_ERROR_MAX_STRING_SIZE);
  return std::string(errbuf);
}

std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForCodecName(
    std::string_view codec_name) {
  return crypto::obsolete::Sha1::Hash(codec_name);
}

int32_t HashCodecName(const char* codec_name) {
  // Use the first 32-bits from the SHA1 hash as the identifier.
  const std::array<uint8_t, crypto::obsolete::kSha1Size> digest =
      Sha1ForCodecName(codec_name);
  int32_t hash;
  base::byte_span_from_ref(hash).copy_from_nonoverlapping(
      base::span(digest).first<4>());
  return hash;
}

const char* GetAllowedAudioDecoders() {
  // Audio decoders that FFmpeg may open. FFmpeg checks this list (set as the
  // `codec_whitelist`) both when FFmpegAudioDecoder opens a decoder and when
  // FFmpegDemuxer probes streams in avformat_find_stream_info(), which opens a
  // decoder internally to fill in stream details such as the sample format.
  // The list only filters decoders that are compiled in, so beyond matching
  // the configured lists in //third_party/ffmpeg, it is the main guard for
  // builds that use a system FFmpeg (see //build/linux/unbundle/ffmpeg.gn).
  //
  // FLAC, MP3, PCM, and Vorbis are decoded by SymphoniaAudioDecoder and Opus
  // by OpusAudioDecoder, which leaves only AAC for FFmpeg.
#if BUILDFLAG(USE_PROPRIETARY_CODECS)
  return "aac";
#else
  return "";
#endif
}

base::TimeDelta ConvertStreamTimestamp(const AVRational& time_base,
                                       int64_t timestamp) {
  if (timestamp == kNoFFmpegTimestamp) {
    return kNoTimestamp;
  }

  return ConvertFromTimeBase(time_base, timestamp);
}

std::optional<DecoderBufferSideData::DiscardPadding>
GetDiscardPaddingFromAVPacket(const AVPacket* packet, int samples_per_second) {
  // Skip samples are only valid for audio packets.
  size_t skip_samples_size = 0;
  const uint8_t* skip_samples_ptr = av_packet_get_side_data(
      packet, AV_PKT_DATA_SKIP_SAMPLES, &skip_samples_size);

  if (skip_samples_ptr && skip_samples_size >= 8) {
    // SAFETY: av_packet_get_side_data returns a pointer to size bytes.
    auto byte_span = UNSAFE_BUFFERS(
        base::span<const uint8_t>(skip_samples_ptr, skip_samples_size));
    const uint32_t skip_start =
        base::U32FromLittleEndian(byte_span.subspan<0, 4>());
    const uint32_t skip_end =
        base::U32FromLittleEndian(byte_span.subspan<4, 4>());

    if (skip_start || skip_end) {
      const auto front_discard =
          AudioTimestampHelper::FramesToTime(skip_start, samples_per_second);
      return std::make_pair(front_discard, AudioTimestampHelper::FramesToTime(
                                               skip_end, samples_per_second));
    }
  }

  // If the packet is marked for complete discard and it doesn't already have
  // any discard padding set, mark the side data for complete discard. We don't
  // want to overwrite any existing discard padding since the discard padding
  // may refer to frames beyond this packet.
  if (packet->flags & AV_PKT_FLAG_DISCARD) {
    return std::make_pair(kInfiniteDuration, base::TimeDelta());
  }

  return std::nullopt;
}

}  // namespace media
