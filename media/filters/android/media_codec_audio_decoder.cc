// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/android/media_codec_audio_decoder.h"

#include <stddef.h>
#include <stdint.h>

#include <cmath>
#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/containers/span_rust.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/numerics/safe_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "media/base/android/media_codec_bridge_impl.h"
#include "media/base/android/media_codec_util.h"
#include "media/base/audio_discard_helper.h"
#include "media/base/audio_timestamp_helper.h"
#include "media/base/decoder_buffer_side_data.h"
#include "media/base/media_serializers.h"
#include "media/base/media_switches.h"
#include "media/base/status.h"
#include "media/base/timestamp_constants.h"
#include "media/formats/ac3/ac3_util.h"
#include "media/formats/dts/dts_util.h"
#include "media/media_buildflags.h"

namespace media {

namespace {

bool IsValidDiscardPadding(
    const DecoderBufferSideData::DiscardPadding& padding) {
  return !padding.first.is_negative() && !padding.second.is_negative() &&
         padding.second != kInfiniteDuration &&
         (padding.first != kInfiniteDuration || padding.second.is_zero());
}

bool IsUsacAudioSpecificConfig(base::span<const uint8_t> extra_data) {
  // ISO/IEC 14496-3 AudioSpecificConfig(): 5-bit escape (31) + 6-bit
  // audioObjectTypeExt (10) encodes AOT 42 (USAC / xHE-AAC).
  return extra_data.size() >= 2 && (extra_data[0] >> 3) == 31 &&
         (((extra_data[0] & 0x07) << 3) | (extra_data[1] >> 5)) == 10;
}

bool IsXheAacConfig(const AudioDecoderConfig& config) {
  return config.codec() == AudioCodec::kAAC &&
         (config.profile() == AudioCodecProfile::kXHE_AAC ||
          IsUsacAudioSpecificConfig(config.extra_data()));
}

}  // namespace

MediaCodecAudioDecoder::MediaCodecAudioDecoder(
    scoped_refptr<base::SequencedTaskRunner> task_runner)
    : task_runner_(task_runner),
      state_(STATE_UNINITIALIZED),
      is_passthrough_(false),
      sample_format_(kSampleFormatS16),
      channel_count_(0),
      channel_layout_(CHANNEL_LAYOUT_NONE),
      sample_rate_(0),
      media_crypto_context_(nullptr),
      pool_(base::MakeRefCounted<AudioBufferMemoryPool>()) {
  DVLOG(1) << __func__;
}

MediaCodecAudioDecoder::~MediaCodecAudioDecoder() {
  DVLOG(1) << __func__;

  codec_loop_.reset();

  // Cancel previously registered callback (if any).
  if (media_crypto_context_)
    media_crypto_context_->SetMediaCryptoReadyCB(base::NullCallback());

  ClearInputQueue(DecoderStatus::Codes::kAborted);
}

AudioDecoderType MediaCodecAudioDecoder::GetDecoderType() const {
  return AudioDecoderType::kMediaCodec;
}

void MediaCodecAudioDecoder::Initialize(const AudioDecoderConfig& config,
                                        CdmContext* cdm_context,
                                        InitCB init_cb,
                                        const OutputCB& output_cb,
                                        const WaitingCB& waiting_cb) {
  DVLOG(1) << __func__ << ": " << config.AsHumanReadableString();
  DCHECK(output_cb);
  DCHECK(waiting_cb);

  InitCB bound_init_cb = base::BindPostTaskToCurrentDefault(std::move(init_cb));

  // Reject overlapping Initialize() calls while waiting for MediaCrypto before
  // mutating decoder state or `config_` (crbug.com/601263752).
  if (state_ == STATE_WAITING_FOR_MEDIA_CRYPTO) {
    DVLOG(1) << "Decoder is already waiting for MediaCrypto.";
    std::move(bound_init_cb).Run(DecoderStatus::Codes::kFailedToCreateDecoder);
    return;
  }

  // Initialization and reinitialization should not be called during pending
  // decode.
  DCHECK(input_queue_.empty());
  ClearInputQueue(DecoderStatus::Codes::kAborted);
  codec_loop_.reset();
  usac_config_.reset();

  if (state_ == STATE_ERROR) {
    DVLOG(1) << "Decoder is in error state.";
    std::move(bound_init_cb).Run(DecoderStatus::Codes::kFailedToCreateDecoder);
    return;
  }

  SetState(STATE_UNINITIALIZED);

  // We can support only the codecs that MediaCodecBridge can decode.
  // TODO(xhwang): Get this list from MediaCodecBridge or just rely on
  // attempting to create one to determine whether the codec is supported.

  bool platform_codec_supported = false;
  bool is_passthrough = false;
  SampleFormat sample_format = config.target_output_sample_format();
  const bool allow_clear_fallback =
      !base::FeatureList::IsEnabled(kStrictMediaCodecAudioDecoderSupport);

  switch (config.codec()) {
    case AudioCodec::kAAC:
#if BUILDFLAG(USE_PROPRIETARY_CODECS)
      // Chrome doesn't bundle an xHE-AAC decoder, so we must use MediaCodec.
      platform_codec_supported =
          allow_clear_fallback || config.is_encrypted() ||
          config.profile() == AudioCodecProfile::kXHE_AAC;
#else
      // Chromium embedders may desire AAC support w/o it being built-in.
      platform_codec_supported = true;
#endif
      break;

    case AudioCodec::kVorbis:
    case AudioCodec::kFLAC:
    case AudioCodec::kOpus:
      // These codecs are only supported through MediaCodec when encrypted.
      platform_codec_supported = allow_clear_fallback || config.is_encrypted();
      break;

    case AudioCodec::kAC3:
    case AudioCodec::kEAC3:
      if (allow_clear_fallback || BUILDFLAG(ENABLE_PLATFORM_AC3_EAC3_AUDIO)) {
        is_passthrough = sample_format != kUnknownSampleFormat;
        platform_codec_supported = MediaCodecUtil::CanDecode(config.codec());
      }
      break;

    case AudioCodec::kDTS:
    case AudioCodec::kDTSXP2:
    case AudioCodec::kDTSE:
      if (allow_clear_fallback || BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)) {
        is_passthrough = sample_format != kUnknownSampleFormat;
        platform_codec_supported = MediaCodecUtil::CanDecode(config.codec());
      }
      break;

    case AudioCodec::kMpegHAudio:
      if (allow_clear_fallback || BUILDFLAG(ENABLE_PLATFORM_MPEG_H_AUDIO)) {
        is_passthrough = sample_format != kUnknownSampleFormat;
        platform_codec_supported = MediaCodecUtil::CanDecode(config.codec());
      }
      break;

    default:
      platform_codec_supported = false;
      break;
  }

  // sample_format is stream type for pass-through. Otherwise sample_format
  // should be set to kSampleFormatS16, which is what Android MediaCodec
  // supports for PCM decode.
  if (!is_passthrough) {
    sample_format = kSampleFormatS16;
  }

  const bool is_codec_supported = platform_codec_supported || is_passthrough;

  if (!is_codec_supported) {
    DVLOG(1) << "Unsupported codec " << GetCodecName(config.codec());
    std::move(bound_init_cb).Run(DecoderStatus::Codes::kUnsupportedCodec);
    return;
  }

  // TODO(crbug.com/595797848): Reject encrypted xHE-AAC while USAC bitstream
  // validation is enabled, because encrypted access units cannot be inspected
  // before passing them to Android's MediaCodec decoder.
  if (IsXheAacConfig(config) && config.is_encrypted() &&
      base::FeatureList::IsEnabled(kExtendedAudioBitstreamValidation)) {
    DVLOG(1) << "Encrypted xHE-AAC is not supported by MediaCodecAudioDecoder.";
    std::move(bound_init_cb)
        .Run(DecoderStatus::Codes::kUnsupportedEncryptionMode);
    return;
  }

  std::optional<mp4::UsacConfig> parsed_usac_config;
  if (!ValidateUsacConfig(config, parsed_usac_config)) {
    std::move(bound_init_cb).Run(DecoderStatus::Codes::kFailedToCreateDecoder);
    return;
  }

  is_passthrough_ = is_passthrough;
  sample_format_ = sample_format;
  config_ = config;
  usac_config_ = std::move(parsed_usac_config);

  // TODO(xhwang): Check whether base::BindPostTaskToCurrentDefault is needed
  // here.
  output_cb_ = base::BindPostTaskToCurrentDefault(output_cb);
  waiting_cb_ = base::BindPostTaskToCurrentDefault(waiting_cb);

  SetInitialConfiguration();

  if (config_.is_encrypted() && !media_crypto_) {
    if (!cdm_context) {
      LOG(ERROR) << "The stream is encrypted but there is no CdmContext";
      usac_config_.reset();
      SetState(STATE_ERROR);
      std::move(bound_init_cb).Run(DecoderStatus::Codes::kMissingCDM);
      return;
    }
    if (!cdm_context->GetMediaCryptoContext()) {
      LOG(ERROR)
          << "The stream is encrypted but MediaCryptoContext is not supported";
      usac_config_.reset();
      SetState(STATE_ERROR);
      std::move(bound_init_cb)
          .Run(DecoderStatus::Codes::kUnsupportedEncryptionMode);
      return;
    }

    // Postpone initialization after MediaCrypto is available.
    // SetCdm uses init_cb in a method that's already bound to the current loop.
    SetState(STATE_WAITING_FOR_MEDIA_CRYPTO);
    SetCdm(cdm_context, std::move(bound_init_cb));
    return;
  }

  if (!CreateMediaCodecLoop()) {
    usac_config_.reset();
    std::move(bound_init_cb).Run(DecoderStatus::Codes::kFailedToCreateDecoder);
    return;
  }

  SetState(STATE_READY);
  std::move(bound_init_cb).Run(DecoderStatus::Codes::kOk);
}

bool MediaCodecAudioDecoder::InitializeForTesting(
    const AudioDecoderConfig& config,
    const OutputCB& output_cb,
    const WaitingCB& waiting_cb,
    std::unique_ptr<MediaCodecBridge> bridge) {
  if (state_ == STATE_WAITING_FOR_MEDIA_CRYPTO) {
    return false;
  }

  CHECK(input_queue_.empty());
  time_info_queue_.Clear();
  codec_loop_.reset();
  usac_config_.reset();

  std::optional<mp4::UsacConfig> parsed_usac_config;
  if (!ValidateUsacConfig(config, parsed_usac_config)) {
    SetState(STATE_UNINITIALIZED);
    return false;
  }

  config_ = config;
  usac_config_ = std::move(parsed_usac_config);
  output_cb_ = base::BindPostTaskToCurrentDefault(output_cb);
  waiting_cb_ = base::BindPostTaskToCurrentDefault(waiting_cb);
  SetInitialConfiguration();

  codec_loop_ = std::make_unique<MediaCodecLoop>(this, std::move(bridge));
  SetState(STATE_READY);
  return true;
}

// static
bool MediaCodecAudioDecoder::ValidateUsacConfig(
    const AudioDecoderConfig& config,
    std::optional<mp4::UsacConfig>& out_usac_config) {
  out_usac_config.reset();
  if (config.codec() != AudioCodec::kAAC ||
      !base::FeatureList::IsEnabled(kExtendedAudioBitstreamValidation)) {
    return true;
  }

  // TODO(crbug.com/595797848): Remove USAC bitstream validation once the
  // Android MediaCodec xHE-AAC decoder safely rejects malformed
  // configurations.
  if (config.profile() != AudioCodecProfile::kXHE_AAC) {
    // Reject USAC (AOT 42) extradata signaled without kXHE_AAC, since
    // non-xHE-AAC configs are configured for ADTS framing and would bypass
    // USAC validation.
    if (IsUsacAudioSpecificConfig(config.extra_data())) {
      DLOG(ERROR) << "Rejecting USAC config without kXHE_AAC profile.";
      return false;
    }
    return true;
  }
  if (config.is_encrypted()) {
    DLOG(ERROR) << "Encrypted xHE-AAC is not supported.";
    return false;
  }

  mp4::UsacConfig parsed;
  if (!mp4::parse_usac_config(base::SpanToRustSlice(config.extra_data()),
                              parsed)) {
    DLOG(ERROR) << "Failed to parse USAC config.";
    return false;
  }
  out_usac_config = std::move(parsed);
  return true;
}

bool MediaCodecAudioDecoder::CreateMediaCodecLoop() {
  DVLOG(1) << __func__ << ": config:" << config_.AsHumanReadableString();

  codec_loop_.reset();
  std::unique_ptr<MediaCodecBridge> audio_codec_bridge(
      MediaCodecBridgeImpl::CreateAudioDecoder(
          config_, media_crypto_,
          base::BindPostTaskToCurrentDefault(
              base::BindRepeating(&MediaCodecAudioDecoder::PumpMediaCodecLoop,
                                  weak_factory_.GetWeakPtr()))));
  if (!audio_codec_bridge) {
    DLOG(ERROR) << __func__ << " failed: cannot create MediaCodecBridge";
    return false;
  }

  codec_loop_ =
      std::make_unique<MediaCodecLoop>(this, std::move(audio_codec_bridge));

  return true;
}

void MediaCodecAudioDecoder::Decode(scoped_refptr<DecoderBuffer> buffer,
                                    DecodeCB decode_cb) {
  CHECK(codec_loop_);

  DecodeCB bound_decode_cb =
      base::BindPostTaskToCurrentDefault(std::move(decode_cb));

  if (!DecoderBuffer::DoSubsamplesMatch(*buffer)) {
    std::move(bound_decode_cb).Run(DecoderStatus::Codes::kInvalidArgument);
    return;
  }

  if (!buffer->end_of_stream()) {
    if (buffer->timestamp().is_inf()) {
      DVLOG(2) << __func__ << " " << buffer->AsHumanReadableString()
               << ": invalid timestamp, skipping this buffer";
      std::move(bound_decode_cb).Run(DecoderStatus::Codes::kMissingTimestamp);
      return;
    }

    if (buffer->side_data() &&
        !IsValidDiscardPadding(buffer->side_data()->discard_padding)) {
      DVLOG(2) << __func__ << " " << buffer->AsHumanReadableString()
               << ": invalid discard padding";
      std::move(bound_decode_cb).Run(DecoderStatus::Codes::kInvalidArgument);
      return;
    }
  }

  // Note that we transition to STATE_ERROR if |codec_loop_| does.
  if (state_ == STATE_ERROR) {
    // We get here if an error happens in DequeueOutput() or Reset().
    DVLOG(2) << __func__ << " " << buffer->AsHumanReadableString()
             << ": Error state, returning decode error for all buffers";
    ClearInputQueue(DecoderStatus::Codes::kPlatformDecodeFailure);
    std::move(bound_decode_cb)
        .Run(DecoderStatus::Codes::kPlatformDecodeFailure);
    return;
  }

  if (!buffer->end_of_stream() && buffer->empty()) {
    std::move(bound_decode_cb).Run(DecoderStatus::Codes::kOk);
    return;
  }

  DVLOG(3) << __func__ << " " << buffer->AsHumanReadableString();

  DCHECK_EQ(state_, STATE_READY) << " unexpected state " << AsString(state_);

  // AudioDecoder requires that "Only one decode may be in flight at any given
  // time".
  DCHECK(input_queue_.empty());

  // TODO(crbug.com/595797848): Remove USAC bitstream validation once the
  // Android MediaCodec xHE-AAC decoder safely rejects malformed
  // configurations.
  if (!buffer->end_of_stream() && usac_config_) {
    if (buffer->is_encrypted()) {
      DLOG(ERROR) << "Encrypted xHE-AAC buffers are not supported.";
      SetState(STATE_ERROR);
      std::move(bound_decode_cb)
          .Run(DecoderStatus::Codes::kUnsupportedEncryptionMode);
      return;
    }
    if (usac_config_->has_audio_preroll) {
      mp4::UsacConfig new_config;
      const mp4::UsacPreRollStatus status = mp4::check_usac_config_change(
          *usac_config_, base::SpanToRustSlice(base::span(*buffer)),
          new_config);
      if (status == mp4::UsacPreRollStatus::Invalid) {
        DLOG(ERROR) << "Failed to parse USAC AudioPreRoll header.";
        SetState(STATE_ERROR);
        std::move(bound_decode_cb)
            .Run(DecoderStatus::Codes::kPlatformDecodeFailure);
        return;
      }
      if (status == mp4::UsacPreRollStatus::ConfigChanged) {
        usac_config_ = std::move(new_config);
      }
    }
  }

  input_queue_.push_back(
      std::make_pair(std::move(buffer), std::move(bound_decode_cb)));

  codec_loop_->ExpectWork();
}

void MediaCodecAudioDecoder::Reset(base::OnceClosure closure) {
  DVLOG(2) << __func__;
  CHECK(codec_loop_);

  ClearInputQueue(DecoderStatus::Codes::kAborted);

  // Flush if we can, otherwise completely recreate and reconfigure the codec.
  bool success = codec_loop_->TryFlush();

  // If the flush failed, then we have to re-create the codec.
  if (!success)
    success = CreateMediaCodecLoop();

  ResetTimestampState(/*preserve_codec_delay=*/true);

  SetState(success ? STATE_READY : STATE_ERROR);

  task_runner_->PostTask(FROM_HERE, std::move(closure));
}

bool MediaCodecAudioDecoder::NeedsBitstreamConversion() const {
  // An AAC stream needs to be converted as ADTS stream.
  DCHECK_NE(config_.codec(), AudioCodec::kUnknown);
  return config_.codec() == AudioCodec::kAAC;
}

void MediaCodecAudioDecoder::SetCdm(CdmContext* cdm_context, InitCB init_cb) {
  DVLOG(1) << __func__;
  DCHECK(cdm_context) << "No CDM provided";
  DCHECK(cdm_context->GetMediaCryptoContext());

  media_crypto_context_ = cdm_context->GetMediaCryptoContext();

  // CdmContext will always post the registered callback back to this thread.
  event_cb_registration_ = cdm_context->RegisterEventCB(base::BindRepeating(
      &MediaCodecAudioDecoder::OnCdmContextEvent, weak_factory_.GetWeakPtr()));

  // The callback will be posted back to this thread via
  // base::BindPostTaskToCurrentDefault.
  media_crypto_context_->SetMediaCryptoReadyCB(
      base::BindPostTaskToCurrentDefault(
          base::BindOnce(&MediaCodecAudioDecoder::OnMediaCryptoReady,
                         weak_factory_.GetWeakPtr(), std::move(init_cb))));
}

void MediaCodecAudioDecoder::OnCdmContextEvent(CdmContext::Event event) {
  DVLOG(1) << __func__;

  if (event != CdmContext::Event::kHasAdditionalUsableKey)
    return;

  // We don't register |codec_loop_| directly with the DRM bridge, since it's
  // subject to replacement.
  if (codec_loop_)
    codec_loop_->OnKeyAdded();
}

void MediaCodecAudioDecoder::OnMediaCryptoReady(
    InitCB init_cb,
    jni_zero::ScopedJavaGlobalRef<JMediaCrypto> media_crypto,
    bool /*requires_secure_video_codec*/) {
  DVLOG(1) << __func__;

  if (state_ != STATE_WAITING_FOR_MEDIA_CRYPTO) {
    std::move(init_cb).Run(DecoderStatus::Codes::kFailedToCreateDecoder);
    return;
  }

  if (!media_crypto) {
    LOG(ERROR) << "MediaCrypto is not available, can't play encrypted stream.";
    usac_config_.reset();
    SetState(STATE_UNINITIALIZED);
    std::move(init_cb).Run(DecoderStatus::Codes::kUnsupportedEncryptionMode);
    return;
  }

  media_crypto_ = std::move(media_crypto);

  // We assume this is a part of the initialization process, thus MediaCodec
  // is not created yet.
  DCHECK(!codec_loop_);

  // After receiving |media_crypto_| we can configure MediaCodec.
  if (!CreateMediaCodecLoop()) {
    usac_config_.reset();
    SetState(STATE_UNINITIALIZED);
    std::move(init_cb).Run(DecoderStatus::Codes::kFailedToCreateDecoder);
    return;
  }

  SetState(STATE_READY);
  std::move(init_cb).Run(DecoderStatus::Codes::kOk);
}

bool MediaCodecAudioDecoder::IsAnyInputPending() const {
  if (state_ != STATE_READY)
    return false;

  return !input_queue_.empty();
}

scoped_refptr<DecoderBuffer> MediaCodecAudioDecoder::ProvideInputData() {
  DVLOG(3) << __func__;
  return input_queue_.front().first;
}

void MediaCodecAudioDecoder::OnInputDataQueued(bool success) {
  // If this is an EOS buffer, then wait to call back until we are notified that
  // it has been processed via OnDecodedEos().  If the EOS was not queued
  // successfully, then we do want to signal error now since there is no queued
  // EOS to process later.
  if (input_queue_.front().first->end_of_stream() && success)
    return;

  if (success && !is_passthrough_) {
    time_info_queue_.Push(
        AudioDiscardHelper::TimeInfo::FromBuffer(*input_queue_.front().first));
  }

  std::move(input_queue_.front().second)
      .Run(success ? DecoderStatus::Codes::kOk
                   : DecoderStatus::Codes::kPlatformDecodeFailure);
  input_queue_.pop_front();
}

void MediaCodecAudioDecoder::ClearInputQueue(DecoderStatus decode_status) {
  DVLOG(2) << __func__;

  for (auto& entry : input_queue_)
    std::move(entry.second).Run(decode_status);

  input_queue_.clear();
  time_info_queue_.Clear();
}

void MediaCodecAudioDecoder::SetState(State new_state) {
  DVLOG(3) << __func__ << ": " << AsString(state_) << "->"
           << AsString(new_state);
  state_ = new_state;
}

void MediaCodecAudioDecoder::OnCodecLoopError() {
  // If the codec transitions into the error state, then so should we.
  SetState(STATE_ERROR);
  ClearInputQueue(DecoderStatus::Codes::kPlatformDecodeFailure);
}

bool MediaCodecAudioDecoder::OnDecodedEos(
    const MediaCodecLoop::OutputBuffer& out) {
  DVLOG(2) << __func__ << " pts:" << out.pts;

  // Rarely, we seem to get multiple EOSes or, possibly, unsolicited ones from
  // MediaCodec.  Just transition to the error state.
  // https://crbug.com/818866
  if (!input_queue_.size() || !input_queue_.front().first->end_of_stream()) {
    LOG(WARNING) << "MCAD received unexpected eos";
    return false;
  }

  // If we've transitioned into the error state, then we don't really know what
  // to do.  If we transitioned because of OnCodecError, then all of our
  // buffers have been returned anyway.  Otherwise, it's unclear.  Note that
  // MCL does not call us back after OnCodecError(), since it stops decoding.
  // So, we shouldn't be in that state.  So, just DCHECK here.
  DCHECK_NE(state_, STATE_ERROR);

  std::move(input_queue_.front()).second.Run(DecoderStatus::Codes::kOk);
  input_queue_.pop_front();
  time_info_queue_.Clear();

  return true;
}

bool MediaCodecAudioDecoder::OnDecodedFrame(
    const MediaCodecLoop::OutputBuffer& out) {
  DVLOG(3) << __func__ << " pts:" << out.pts;

  DCHECK_NE(out.size, 0U);
  DCHECK_NE(out.index, MediaCodecLoop::kInvalidBufferIndex);
  DCHECK(codec_loop_);
  MediaCodecBridge* media_codec = codec_loop_->GetCodec();
  DCHECK(media_codec);

  // For proper |frame_count| calculation we need to use the actual number
  // of channels which can be different from |config_| value.
  DCHECK_GT(channel_count_, 0);

  size_t frame_count = 1;
  scoped_refptr<AudioBuffer> audio_buffer;

  if (is_passthrough_) {
    audio_buffer = AudioBuffer::CreateBitstreamBuffer(
        sample_format_, channel_layout_, channel_count_, sample_rate_,
        frame_count, out.size, pool_);

    const base::span<uint8_t> bitstream_data = audio_buffer->bitstream_data();
    MediaCodecResult result = media_codec->CopyFromOutputBuffer(
        out.index, out.offset, bitstream_data);

    if (!result.is_ok()) {
      media_codec->ReleaseOutputBuffer(out.index, false);
      return false;
    }

    if (config_.codec() == AudioCodec::kAC3) {
      frame_count = Ac3Util::ParseTotalAc3SampleCount(bitstream_data);
    } else if (config_.codec() == AudioCodec::kEAC3) {
      frame_count = Ac3Util::ParseTotalEac3SampleCount(bitstream_data);
#if BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)
    } else if (config_.codec() == AudioCodec::kDTS) {
      frame_count =
          media::dts::ParseTotalSampleCount(bitstream_data, AudioCodec::kDTS);
      DVLOG(2) << ": DTS Frame Count = " << frame_count;
#endif  // BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)
    } else {
      NOTREACHED() << "Unsupported passthrough format.";
    }

    // Create AudioOutput buffer based on current parameters.
    audio_buffer = AudioBuffer::CreateBitstreamBuffer(
        sample_format_, channel_layout_, channel_count_, sample_rate_,
        frame_count, out.size, pool_);
  } else {
    // Android MediaCodec can only output 16bit PCM audio.
    const int bytes_per_frame = sizeof(uint16_t) * channel_count_;
    frame_count = out.size / bytes_per_frame;

    // Create AudioOutput buffer based on current parameters.
    audio_buffer = AudioBuffer::CreateBuffer(sample_format_, channel_layout_,
                                             channel_count_, sample_rate_,
                                             frame_count, pool_);
  }

  // Copy data into AudioBuffer.
  CHECK_LE(out.size, audio_buffer->data_size());

  const base::span<uint8_t> dest = is_passthrough_
                                       ? audio_buffer->bitstream_data()
                                       : audio_buffer->interleaved_data();
  MediaCodecResult result =
      media_codec->CopyFromOutputBuffer(out.index, out.offset, dest);

  // Release MediaCodec output buffer.
  media_codec->ReleaseOutputBuffer(out.index, false);

  if (!result.is_ok()) {
    return false;
  }

  if (is_passthrough_) {
    // Calculate and set buffer timestamp.
    if (!timestamp_helper_->base_timestamp()) {
      // Clamp the base timestamp to zero.
      timestamp_helper_->SetBaseTimestamp(std::max(base::TimeDelta(), out.pts));
    }

    audio_buffer->set_timestamp(timestamp_helper_->GetTimestamp());
    timestamp_helper_->AddFrames(frame_count);
    output_cb_.Run(audio_buffer);
    return true;
  }

  const AudioDiscardHelper::TimeInfo time_info =
      time_info_queue_.Take(out.pts, audio_buffer->duration());
  if (discard_helper_->ProcessBuffers(time_info, audio_buffer.get())) {
    output_cb_.Run(audio_buffer);
  }

  return true;
}

void MediaCodecAudioDecoder::OnWaiting(WaitingReason reason) {
  DVLOG(2) << __func__;
  waiting_cb_.Run(reason);
}

bool MediaCodecAudioDecoder::OnOutputFormatChanged() {
  DVLOG(2) << __func__;
  MediaCodecBridge* media_codec = codec_loop_->GetCodec();

  // Note that if we return false to transition |codec_loop_| to the error
  // state, then we'll also transition to the error state when it notifies us.

  int new_sampling_rate = 0;
  MediaCodecResult result =
      media_codec->GetOutputSamplingRate(&new_sampling_rate);
  if (!result.is_ok()) {
    DLOG(ERROR) << "GetOutputSamplingRate failed, result: " << result.message();
    return false;
  }
  if (new_sampling_rate != sample_rate_) {
    DVLOG(1) << __func__ << ": detected sample rate change: " << sample_rate_
             << " -> " << new_sampling_rate;

    sample_rate_ = new_sampling_rate;

    if (is_passthrough_) {
      std::optional<base::TimeDelta> base_timestamp;
      if (timestamp_helper_->base_timestamp()) {
        base_timestamp = timestamp_helper_->GetTimestamp();
      }
      timestamp_helper_ = std::make_unique<AudioTimestampHelper>(sample_rate_);
      if (base_timestamp) {
        timestamp_helper_->SetBaseTimestamp(*base_timestamp);
      }
    } else {
      ResetTimestampState(
          /*preserve_codec_delay=*/!discard_helper_->initialized());
    }
  }

  int new_channel_count = 0;
  result = media_codec->GetOutputChannelCount(&new_channel_count);
  if (!result.is_ok() || !new_channel_count) {
    DLOG(ERROR) << "GetOutputChannelCount failed, result: " << result.message();
    return false;
  }

  if (new_channel_count != channel_count_) {
    DVLOG(1) << __func__
             << ": detected channel count change: " << channel_count_ << " -> "
             << new_channel_count;
    channel_count_ = new_channel_count;
    channel_layout_ = GuessChannelLayout(channel_count_);
  }

  return true;
}

void MediaCodecAudioDecoder::SetInitialConfiguration() {
  channel_layout_ = config_.channel_layout();
  channel_count_ = config_.channels();

  sample_rate_ = config_.samples_per_second();
  ResetTimestampState(/*preserve_codec_delay=*/true);
}

void MediaCodecAudioDecoder::ResetTimestampState(bool preserve_codec_delay) {
  if (is_passthrough_) {
    timestamp_helper_ = std::make_unique<AudioTimestampHelper>(sample_rate_);
    discard_helper_.reset();
    return;
  }

  timestamp_helper_.reset();
  // MediaCodecBridgeImpl passes Opus codec delay via csd-1, and
  // AVCodecContextToAudioDecoderConfig already zeroes codec_delay for AAC.
  const size_t codec_delay =
      (preserve_codec_delay && config_.codec() != AudioCodec::kOpus)
          ? base::checked_cast<size_t>(config_.codec_delay())
          : 0;
  discard_helper_ = std::make_unique<AudioDiscardHelper>(
      sample_rate_, codec_delay, /*delayed_discard=*/false);
  discard_helper_->Reset(codec_delay);
}

void MediaCodecAudioDecoder::PumpMediaCodecLoop() {
  codec_loop_->ExpectWork();
}

#undef RETURN_STRING
#define RETURN_STRING(x) \
  case x:                \
    return #x;

// static
const char* MediaCodecAudioDecoder::AsString(State state) {
  switch (state) {
    RETURN_STRING(STATE_UNINITIALIZED);
    RETURN_STRING(STATE_WAITING_FOR_MEDIA_CRYPTO);
    RETURN_STRING(STATE_READY);
    RETURN_STRING(STATE_ERROR);
  }
  NOTREACHED() << "Unknown state " << state;
}

#undef RETURN_STRING

}  // namespace media
