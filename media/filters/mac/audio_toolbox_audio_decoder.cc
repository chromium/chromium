// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/mac/audio_toolbox_audio_decoder.h"

#include <algorithm>
#include <optional>
#include <vector>

#include "base/apple/osstatus_logging.h"
#include "base/auto_reset.h"
#include "base/containers/span.h"
#include "base/containers/span_rust.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/task/bind_post_task.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_codecs.h"
#include "media/base/audio_discard_helper.h"
#include "media/base/channel_layout.h"
#include "media/base/limiting_audio_queue.h"
#include "media/base/limits.h"
#include "media/base/mac/channel_layout_util_mac.h"
#include "media/base/media_log.h"
#include "media/base/media_switches.h"
#include "media/base/status.h"
#include "media/base/timestamp_constants.h"
#include "media/formats/mp4/es_descriptor.h"
#include "media/formats/mp4/usac.rs.h"
#include "media/media_buildflags.h"

namespace media {

namespace {

bool CanUseAudioToolbox(const AudioDecoderConfig& config) {
#if BUILDFLAG(ENABLE_PLATFORM_AC3_EAC3_AUDIO)
  // AC3 is available on macOS 10.2 or later, and E-AC3 is available on
  // macOS 10.11 or later, so this is always true.
  if (config.codec() == AudioCodec::kEAC3 ||
      config.codec() == AudioCodec::kAC3) {
    return true;
  }
#endif
  // We use AudioToolbox for decoding xHE-AAC content and that's available on
  // macOS 10.15 or higher.
  return config.profile() == AudioCodecProfile::kXHE_AAC;
}

struct InputData {
  raw_ptr<DecoderBuffer> buffer = nullptr;
  AudioStreamPacketDescription packet = {};
};

// Special error code we use to differentiate real errors from end of buffer.
constexpr OSStatus kNoMoreDataError = -12345;

// Maximum output frame size for MPEG-D USAC (4:1 SBR with 1024-sample core).
constexpr int kMaxUsacFramesPerPacket = 4096;

// Builds a float-planar Linear PCM output format matching `input_format`'s
// sample rate and channel count (no resampling or remixing).
AudioStreamBasicDescription CreateOutputFormat(
    const AudioStreamBasicDescription& input_format) {
  AudioStreamBasicDescription output_format = {};
  output_format.mFormatID = kAudioFormatLinearPCM;
  output_format.mFormatFlags =
      kLinearPCMFormatFlagIsFloat | kLinearPCMFormatFlagIsNonInterleaved;
  output_format.mFramesPerPacket = 1;
  output_format.mBitsPerChannel = 32;
  output_format.mSampleRate = input_format.mSampleRate;
  output_format.mChannelsPerFrame = input_format.mChannelsPerFrame;
  // Planar (non-interleaved), so bytes per frame is per channel rather than
  // multiplied by channel count.
  output_format.mBytesPerPacket = output_format.mBytesPerFrame =
      output_format.mBitsPerChannel / 8;
  return output_format;
}

// Callback used to provide input data to the AudioConverter.
OSStatus ProvideInputCallback(AudioConverterRef decoder,
                              UInt32* num_packets,
                              AudioBufferList* buffer_list,
                              AudioStreamPacketDescription** packets,
                              void* user_data) {
  auto* input_data = reinterpret_cast<InputData*>(user_data);
  if (!input_data->buffer || input_data->buffer->end_of_stream()) {
    *num_packets = 0;
    return kNoMoreDataError;
  }

  *num_packets = buffer_list->mNumberBuffers = 1;
  buffer_list->mBuffers[0].mNumberChannels = 0;
  buffer_list->mBuffers[0].mDataByteSize = input_data->buffer->size();

  // No const version of this API unfortunately, so we need const_cast().
  buffer_list->mBuffers[0].mData =
      const_cast<uint8_t*>(base::span(*input_data->buffer).data());

  if (packets) {
    *packets = &input_data->packet;
  }

  // This ensures that if this callback is called again, we'll exit via the
  // kNoMoreDataError path above.
  input_data->buffer = nullptr;
  return noErr;
}

}  // namespace

// static
AudioConverterRef
AudioToolboxAudioDecoder::ScopedAudioConverterRefTraits::Retain(
    AudioConverterRef converter) {
  NOTREACHED() << "Only compatible with ASSUME policy";
}

// static
void AudioToolboxAudioDecoder::ScopedAudioConverterRefTraits::Release(
    AudioConverterRef converter) {
  const auto result = AudioConverterDispose(converter);
  OSSTATUS_DLOG_IF(WARNING, result != noErr, result)
      << "AudioConverterDispose() failed";
}

AudioToolboxAudioDecoder::AudioToolboxAudioDecoder(
    std::unique_ptr<MediaLog> media_log)
    : media_log_(std::move(media_log)) {}

AudioToolboxAudioDecoder::~AudioToolboxAudioDecoder() = default;

AudioDecoderType AudioToolboxAudioDecoder::GetDecoderType() const {
  return AudioDecoderType::kAudioToolbox;
}

void AudioToolboxAudioDecoder::Initialize(const AudioDecoderConfig& config,
                                          CdmContext* cdm_context,
                                          InitCB init_cb,
                                          const OutputCB& output_cb,
                                          const WaitingCB& waiting_cb) {
  if (!CanUseAudioToolbox(config)) {
    DLOG(WARNING)
        << "Only xHE-AAC/AC3/E-AC3 decoding is supported by this decoder.";
    std::move(init_cb).Run(DecoderStatus::Codes::kUnsupportedCodec);
    return;
  }

  if (config.is_encrypted()) {
    DLOG(WARNING) << "Encrypted decoding not supported by platform decoder.";
    std::move(init_cb).Run(DecoderStatus::Codes::kUnsupportedEncryptionMode);
    return;
  }

  // This decoder supports re-initialization.
  decoder_.reset();
  initial_usac_config_.reset();
  usac_config_.reset();
  usac_config_changed_ = false;

  output_cb_ = output_cb;
  const bool success = CreateDecoder(config);
  if (!success) {
    decoder_.reset();
  }
  base::BindPostTaskToCurrentDefault(std::move(init_cb))
      .Run(success ? DecoderStatus::Codes::kOk
                   : DecoderStatus::Codes::kFailedToCreateDecoder);
}

void AudioToolboxAudioDecoder::Decode(scoped_refptr<DecoderBuffer> buffer,
                                      DecodeCB decode_cb) {
  CHECK(decoder_);
  DecodeCB decode_cb_bound =
      base::BindPostTaskToCurrentDefault(std::move(decode_cb));

  // Make sure we are notified if https://crbug.com/49709 returns. Issue also
  // occurs with some damaged files.
  if (!buffer->end_of_stream() && buffer->timestamp() == kNoTimestamp) {
    DLOG(ERROR) << "Received a buffer without timestamps!";
    std::move(decode_cb_bound).Run(DecoderStatus::Codes::kMissingTimestamp);
    return;
  }

  if (!buffer->end_of_stream() && buffer->is_encrypted()) {
    DLOG(ERROR) << "Encrypted buffer not supported";
    std::move(decode_cb_bound)
        .Run(DecoderStatus::Codes::kUnsupportedEncryptionMode);
    return;
  }

  InputData input_data;
  input_data.buffer = buffer.get();

  if (!buffer->end_of_stream()) {
    if (buffer->size() == 0) {
      OnOutputReady(AudioDiscardHelper::TimeInfo::FromBuffer(*buffer), nullptr);
      std::move(decode_cb_bound).Run(OkStatus());
      return;
    }
    last_input_timestamp_ = buffer->timestamp();
    input_data.packet.mDataByteSize = buffer->size();

    // TODO(crbug.com/594097835): Remove this workaround (along with
    // `usac_config_`, `RecreateUsacDecoder()`, and `media/formats/mp4/usac.rs`
    // if unused elsewhere) once macOS AudioToolbox handles in-band USAC
    // AudioPreRoll configuration updates without requiring converter recreation
    // (see also crbug.com/596877252).
    if (usac_config_ && usac_config_->has_audio_preroll) {
      mp4::UsacConfig new_config;
      const mp4::UsacPreRollStatus status = mp4::check_usac_config_change(
          *usac_config_, base::SpanToRustSlice(base::span(*buffer)),
          new_config);
      if (status == mp4::UsacPreRollStatus::Invalid) {
        MEDIA_LOG(ERROR, media_log_)
            << "Failed to parse USAC AudioPreRoll header.";
        std::move(decode_cb_bound)
            .Run(DecoderStatus::Codes::kPlatformDecodeFailure);
        return;
      }
      if (status == mp4::UsacPreRollStatus::ConfigChanged) {
        if (!RecreateUsacDecoder(new_config)) {
          MEDIA_LOG(ERROR, media_log_)
              << "Failed to apply in-band USAC configuration update.";
          std::move(decode_cb_bound)
              .Run(DecoderStatus::Codes::kPlatformDecodeFailure);
          return;
        }
        usac_config_changed_ = true;
      }
    }
  }

  // Must be filled in each time in case AudioConverterFillComplexBuffer()
  // modified it during a previous call.
  output_buffer_list_->mNumberBuffers = output_bus_->channels();

  // SAFETY: In `CreateDecoder` , we allocate memory for `output_buffer_list_`
  // of `sizeof(AudioBufferList) + output_bus_->channels() *
  // sizeof(AudioBuffer)`.
  //
  // From
  // https://developer.apple.com/documentation/coreaudiotypes/audiobufferlist we
  // learn that the structure of `AudioBufferList` is:
  //
  // ```
  // struct AudioBufferList {
  //   UInt32 mNumberBuffers;
  //   AudioBuffer mBuffers[1];  // this is a variable length array of
  //                             // mNumberBuffers elements
  // };
  // ```
  //
  // So the size of `output_buffer_list_` is sufficient.
  auto buffer_span = UNSAFE_BUFFERS(base::span(
      output_buffer_list_->mBuffers, output_buffer_list_->mNumberBuffers));
  for (int i = 0; i < output_bus_->channels(); ++i) {
    buffer_span[i].mNumberChannels = 1;
    buffer_span[i].mDataByteSize = output_bus_->frames() * sizeof(float);
    buffer_span[i].mData = output_bus_->channel(i).data();
  }

  // Decodes |num_frames| of encoded data into |output_bus_| by calling the
  // ProvideInputCallback to fill an AudioBufferList that points into
  // |input_data|. See media::AudioConverter for a similar mechanism.
  UInt32 num_frames = output_bus_->frames();
  auto result = AudioConverterFillComplexBuffer(
      decoder_.get(), ProvideInputCallback, &input_data, &num_frames,
      output_buffer_list_.get(), nullptr);

  if (result == kNoMoreDataError && !num_frames) {
    if (buffer->end_of_stream()) {
      limiter_queue_->Flush();
    }

    std::move(decode_cb_bound).Run(OkStatus());
    return;
  }

  if (result != noErr && result != kNoMoreDataError) {
    OSSTATUS_MEDIA_LOG(ERROR, result, media_log_)
        << "AudioConverterFillComplexBuffer() failed";
    std::move(decode_cb_bound)
        .Run(DecoderStatus::Codes::kPlatformDecodeFailure);
    return;
  }

  base::TimeDelta timestamp;
  AudioDiscardHelper::TimeInfo time_info;
  if (buffer->end_of_stream()) {
    timestamp = last_input_timestamp_ == kNoTimestamp ? base::TimeDelta()
                                                      : last_input_timestamp_;
    time_info = AudioDiscardHelper::TimeInfo{timestamp, base::TimeDelta(),
                                             std::nullopt};
  } else {
    timestamp = buffer->timestamp();
    time_info = AudioDiscardHelper::TimeInfo::FromBuffer(*buffer);
  }

  limiter_queue_->Push(*output_bus_, num_frames, timestamp,
                       base::BindOnce(&AudioToolboxAudioDecoder::OnOutputReady,
                                      base::Unretained(this), time_info));

  std::move(decode_cb_bound).Run(OkStatus());
}

void AudioToolboxAudioDecoder::Reset(base::OnceClosure reset_cb) {
  CHECK(decoder_);
  bool restored = false;
  if (usac_config_changed_) {
    CHECK(initial_usac_config_);
    if (RecreateUsacDecoder(*initial_usac_config_)) {
      usac_config_changed_ = false;
      restored = true;
    } else {
      DLOG(WARNING) << "Failed to restore initial USAC configuration on reset.";
    }
  }
  if (!restored) {
    // This could fail, but ResetCB has no error reporting mechanism, so just
    // let a subsequent decode call fail.
    const OSStatus result = AudioConverterReset(decoder_.get());
    OSSTATUS_DLOG_IF(WARNING, result != noErr, result)
        << "AudioConverterReset() failed";
  }
  discard_helper_->Reset(discard_helper_->decoder_delay());
  limiter_queue_->Clear();
  last_input_timestamp_ = kNoTimestamp;
  base::BindPostTaskToCurrentDefault(std::move(reset_cb)).Run();
}

bool AudioToolboxAudioDecoder::NeedsBitstreamConversion() const {
  // AAC shouldn't have an ADTS header for xHE-AAC since the AOT for xHE-AAC
  // doesn't fit within the ADTS header limitations.
  return false;
}

bool AudioToolboxAudioDecoder::CreateDecoder(const AudioDecoderConfig& config) {
  AudioStreamBasicDescription input_format = {};
  std::vector<uint8_t> magic_cookie;
  std::optional<mp4::UsacConfig> usac_config;

  switch (config.codec()) {
    case AudioCodec::kAAC: {
      // Input is xHE-AAC / USAC.
      CHECK_EQ(config.profile(), AudioCodecProfile::kXHE_AAC);
      if (base::FeatureList::IsEnabled(kExtendedAudioBitstreamValidation) &&
          !mp4::parse_usac_config(base::SpanToRustSlice(config.extra_data()),
                                  usac_config.emplace())) {
        MEDIA_LOG(ERROR, media_log_) << "Failed to parse USAC config.";
        return false;
      }
      input_format.mFormatID = kAudioFormatMPEGD_USAC;
      magic_cookie = mp4::ESDescriptor::CreateEsds(config.extra_data());

      // Have macOS fill in the rest of the input_format for us.
      UInt32 format_size = sizeof(input_format);
      auto status = AudioFormatGetProperty(
          kAudioFormatProperty_FormatInfo, magic_cookie.size(),
          magic_cookie.data(), &format_size, &input_format);
      if (status != noErr) {
        OSSTATUS_MEDIA_LOG(ERROR, status, media_log_)
            << "AudioFormatGetProperty() failed";
        return false;
      }
      break;
    }
#if BUILDFLAG(ENABLE_PLATFORM_AC3_EAC3_AUDIO)
    case AudioCodec::kAC3:
    case AudioCodec::kEAC3:
      // Input is AC3/E-AC3.
      input_format.mFormatID = config.codec() == AudioCodec::kAC3
                                   ? kAudioFormatAC3
                                   : kAudioFormatEnhancedAC3;

      // AC3/E-AC3 doesn't have an extra_data, so fill input format manually.
      input_format.mBytesPerPacket = 0;
      input_format.mSampleRate = config.samples_per_second();
      input_format.mChannelsPerFrame = config.channels();
      // This is a fixed value of 6 * 256 for AC3, and can be {1,2,3,6} * 256
      // for E-AC3. For now, set this value to 6 * 256 works for both codec
      // since we get frame count from AudioConverterFillComplexBuffer and trim
      // audio buffer each time during decoding.
      input_format.mFramesPerPacket = 6 * 256;
      break;
#endif
    default:
      NOTREACHED() << "Unsupported codec: " << config.codec();
  }

  // Output is float planar. The output format has some peculiarities in how
  // `mFramesPerPacket` is calculated, so scope it to AudioConverterNew().
  {
    const AudioStreamBasicDescription output_format =
        CreateOutputFormat(input_format);
    const OSStatus result = AudioConverterNew(&input_format, &output_format,
                                              decoder_.InitializeInto());
    if (result != noErr) {
      OSSTATUS_MEDIA_LOG(ERROR, result, media_log_)
          << "AudioConverterNew() failed";
      return false;
    }
  }

  const int sample_rate = base::checked_cast<int>(input_format.mSampleRate);
  const int channels = base::checked_cast<int>(input_format.mChannelsPerFrame);
  const int frames_per_packet =
      base::checked_cast<int>(input_format.mFramesPerPacket);

  auto channel_layout = CHANNEL_LAYOUT_UNSUPPORTED;
  if (channels > kMaxConcurrentChannels) {
    channel_layout = CHANNEL_LAYOUT_DISCRETE;
  } else {
    // Get the decoder's output channel layout.
    UInt32 size;
    auto result = AudioConverterGetPropertyInfo(
        decoder_.get(), kAudioConverterOutputChannelLayout, &size, nullptr);
    if (result != noErr) {
      OSSTATUS_MEDIA_LOG(ERROR, result, media_log_)
          << "AudioConverterGetPropertyInfo() failed";
      return false;
    }

    ScopedAudioChannelLayout output_layout(size);
    result = AudioConverterGetProperty(decoder_.get(),
                                       kAudioConverterOutputChannelLayout,
                                       &size, output_layout.layout());
    if (result != noErr) {
      OSSTATUS_MEDIA_LOG(ERROR, result, media_log_)
          << "AudioConverterGetProperty() failed";
      return false;
    }

    // First, try to find a channel layout that matches the layout from decoder.
    // NOTE: We should retrieve layout from decoder, instead of using
    // channel layout from audio decoder config. Test result shows that if audio
    // converter thinks the audio is a 7.1_WIDE one, and we set output layout
    // to 7.1, this always lead to a loss of left and right channels.
    if (!AudioChannelLayoutToChannelLayout(*output_layout.layout(),
                                           &channel_layout)) {
      // If we couldn't find a matched layout, use the guess result and hope
      // for the best.
      channel_layout = GuessChannelLayout(channels);
    }

    // Testing shows channel count mismatches between the magic cookie and the
    // `input_format` throw an error during AudioConverter creation, but enforce
    // this invariant here to be sure we don't create the wrong output bus.
    //
    // Even if the channel count was less than `kMaxConcurrentChannels`, the
    // layout may be set to discrete by GuessChannelLayout() above.
    if (channel_layout != CHANNEL_LAYOUT_DISCRETE) {
      CHECK_EQ(ChannelLayoutToChannelCount(channel_layout), channels);
    }
  }

  if (channel_layout != config.channel_layout()) {
    MEDIA_LOG(INFO, media_log_)
        << "Audio config updated: channels: " << channels
        << ", channel layout: " << ChannelLayoutToString(channel_layout);
  }

  // Next, convert back this layout to an audio channel layout with the same
  // channel order description. This let decoder output correct orders.
  if (!SetOutputChannelLayout(decoder_.get(), channel_layout, channels)) {
    return false;
  }

  if (config.codec() == AudioCodec::kAAC &&
      !ConfigureUsacConverter(decoder_.get(), magic_cookie)) {
    return false;
  }

  channel_layout_ = channel_layout;
  sample_rate_ = sample_rate;
  channels_ = channels;
  initial_usac_config_ = usac_config;
  usac_config_ = std::move(usac_config);

  discard_helper_ = std::make_unique<AudioDiscardHelper>(
      sample_rate_, config.codec_delay(), false);
  discard_helper_->Reset(config.codec_delay());

  // Create staging structures we'll give to macOS for writing data into.
  output_bus_ = AudioBus::Create(channels_, frames_per_packet);

  const int max_limiter_frames =
      (usac_config_ && usac_config_->has_audio_preroll)
          ? std::max<int>(frames_per_packet, kMaxUsacFramesPerPacket)
          : frames_per_packet;
  limiter_queue_ = std::make_unique<LimitingAudioQueue>(
      channel_layout_, sample_rate_, channels_, max_limiter_frames);

  // AudioBufferList is a strange variable length structure that by default only
  // includes one buffer slot, so we need to construct our own multichannel one.
  //
  // NOTE: While we can allocate the AudioBufferList once, we need to fill it in
  // each time since the call to AudioConverterFillComplexBuffer() may modify
  // the values within the structure (particularly upon underflow).
  output_buffer_list_.reset(reinterpret_cast<AudioBufferList*>(
      calloc(1, sizeof(AudioBufferList) +
                    output_bus_->channels() * sizeof(AudioBuffer))));
  return true;
}

bool AudioToolboxAudioDecoder::SetOutputChannelLayout(
    AudioConverterRef converter,
    ChannelLayout channel_layout,
    int channels) {
  const std::unique_ptr<ScopedAudioChannelLayout> ordered_layout =
      ChannelLayoutToAudioChannelLayout(
          ChannelLayoutConfig(channel_layout, channels));
  if (!ordered_layout) {
    MEDIA_LOG(ERROR, media_log_) << "Failed to create audio channel layout.";
    return false;
  }

  const OSStatus result = AudioConverterSetProperty(
      converter, kAudioConverterOutputChannelLayout,
      ordered_layout->layout_size(), ordered_layout->layout());
  if (result != noErr) {
    OSSTATUS_MEDIA_LOG(ERROR, result, media_log_)
        << "AudioConverterSetProperty() failed";
    return false;
  }
  return true;
}

bool AudioToolboxAudioDecoder::ConfigureUsacConverter(
    AudioConverterRef converter,
    const std::vector<uint8_t>& magic_cookie) {
  // Instill the magic!
  OSStatus result = AudioConverterSetProperty(
      converter, kAudioConverterDecompressionMagicCookie, magic_cookie.size(),
      magic_cookie.data());
  if (result != noErr) {
    OSSTATUS_MEDIA_LOG(ERROR, result, media_log_)
        << "AudioConverterSetProperty() failed";
    return false;
  }

  // macOS doesn't provide a default target loudness. Use the value
  // recommended by Fraunhofer. AC3/E-AC3 doesn't support set this,
  // so limit this to xHE-AAC only.
  constexpr Float32 kDefaultLoudness = -16.0;
  result = AudioConverterSetProperty(
      converter, kAudioCodecPropertyProgramTargetLevel,
      sizeof(kDefaultLoudness), &kDefaultLoudness);
  if (result != noErr) {
    OSSTATUS_MEDIA_LOG(ERROR, result, media_log_)
        << "AudioConverterSetProperty() failed to set loudness.";
    return false;
  }

  // Likewise set the effect type recommended by Fraunhofer. There doesn't
  // appear to be a key name available for this yet.
  // Values: 0=none, night=1, noisy=2, limited=3
  constexpr UInt32 kDefaultEffectType = 3;
  result = AudioConverterSetProperty(converter, 0x64726370 /* "drcp" */,
                                     sizeof(kDefaultEffectType),
                                     &kDefaultEffectType);
  if (result != noErr) {
    OSSTATUS_MEDIA_LOG(ERROR, result, media_log_)
        << "AudioConverterSetProperty() failed to set DRC effect type.";
    return false;
  }
  return true;
}

bool AudioToolboxAudioDecoder::RecreateUsacDecoder(
    const mp4::UsacConfig& new_config) {
  const std::vector<uint8_t> magic_cookie = mp4::ESDescriptor::CreateEsds(
      std::vector<uint8_t>(new_config.asc.begin(), new_config.asc.end()));

  AudioStreamBasicDescription input_format = {};
  input_format.mFormatID = kAudioFormatMPEGD_USAC;
  UInt32 format_size = sizeof(input_format);
  const OSStatus status = AudioFormatGetProperty(
      kAudioFormatProperty_FormatInfo, magic_cookie.size(), magic_cookie.data(),
      &format_size, &input_format);
  if (status != noErr) {
    OSSTATUS_MEDIA_LOG(ERROR, status, media_log_)
        << "AudioFormatGetProperty() failed";
    return false;
  }

  if (input_format.mSampleRate != sample_rate_ ||
      input_format.mChannelsPerFrame != base::checked_cast<UInt32>(channels_) ||
      input_format.mFramesPerPacket == 0 ||
      input_format.mFramesPerPacket >
          base::checked_cast<UInt32>(kMaxUsacFramesPerPacket)) {
    MEDIA_LOG(ERROR, media_log_)
        << "In-band USAC format mismatch: rate=" << input_format.mSampleRate
        << ", channels=" << input_format.mChannelsPerFrame
        << ", frames=" << input_format.mFramesPerPacket;
    return false;
  }

  const AudioStreamBasicDescription output_format =
      CreateOutputFormat(input_format);
  ScopedAudioConverterRef new_decoder;
  const OSStatus result = AudioConverterNew(&input_format, &output_format,
                                            new_decoder.InitializeInto());
  if (result != noErr) {
    OSSTATUS_MEDIA_LOG(ERROR, result, media_log_)
        << "AudioConverterNew() failed";
    return false;
  }

  if (!SetOutputChannelLayout(new_decoder.get(), channel_layout_, channels_) ||
      !ConfigureUsacConverter(new_decoder.get(), magic_cookie)) {
    return false;
  }

  decoder_ = std::move(new_decoder);
  usac_config_ = new_config;
  const int frames_per_packet =
      base::checked_cast<int>(input_format.mFramesPerPacket);
  if (frames_per_packet != output_bus_->frames()) {
    output_bus_ = AudioBus::Create(channels_, frames_per_packet);
  }
  return true;
}

void AudioToolboxAudioDecoder::OnOutputReady(
    AudioDiscardHelper::TimeInfo time_info,
    scoped_refptr<AudioBuffer> output_buffer) {
  if (discard_helper_->ProcessBuffers(time_info, output_buffer.get())) {
    base::BindPostTaskToCurrentDefault(output_cb_)
        .Run(std::move(output_buffer));
  }
}

}  // namespace media
