// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/win/media_foundation_audio_decoder.h"

#include <mfapi.h>
#include <mferror.h>
#include <stdint.h>
#include <wmcodecdsp.h>

#include <optional>

#include "base/auto_reset.h"
#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/containers/span_rust.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/notreached.h"
#include "base/task/bind_post_task.h"
#include "base/win/scoped_co_mem.h"
#include "base/win/windows_version.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_discard_helper.h"
#include "media/base/audio_sample_types.h"
#include "media/base/limits.h"
#include "media/base/media_switches.h"
#include "media/base/status.h"
#include "media/base/timestamp_constants.h"
#include "media/base/win/hresults.h"
#include "media/base/win/mf_helpers.h"
#include "media/base/win/mf_initializer.h"

namespace media {

namespace {

bool CodecSupportsFloatOutput(AudioCodec codec) {
#if BUILDFLAG(ENABLE_PLATFORM_AC3_EAC3_AUDIO)
  if (codec == AudioCodec::kAC3 || codec == AudioCodec::kEAC3) {
    return true;
  }
#endif
#if BUILDFLAG(USE_PROPRIETARY_CODECS)
  if (codec == AudioCodec::kAAC) {
    return true;
  }
#endif
#if BUILDFLAG(ENABLE_PLATFORM_AC4_AUDIO)
  if (codec == AudioCodec::kAC4) {
    return true;
  }
#endif
  return false;
}

bool CodecSupportsFormat(const AudioDecoderConfig& config,
                         const WAVEFORMATEX& format) {
  if (config.channels() == format.nChannels &&
      config.samples_per_second() == static_cast<int>(format.nSamplesPerSec)) {
    return true;
  }

  // Sometimes HE-AAC configurations may be off by a factor of two, so allow
  // such cases -- they'll reconfigure upon first decoded frame.
  if (config.codec() == AudioCodec::kAAC &&
      2 * config.channels() == format.nChannels &&
      2 * config.samples_per_second() ==
          static_cast<int>(format.nSamplesPerSec)) {
    return true;
  }

  // For AC3/EAC3, we expect channel config changes, no need to compare channels
  // here.
  if ((config.codec() == AudioCodec::kAC3 ||
       config.codec() == AudioCodec::kEAC3) &&
      config.samples_per_second() == static_cast<int>(format.nSamplesPerSec)) {
    return true;
  }

  if (config.codec() == AudioCodec::kAC4) {
    return true;
  }

  return false;
}

std::optional<MFT_REGISTER_TYPE_INFO> GetTypeInfo(
    const AudioDecoderConfig& config) {
  switch (config.codec()) {
#if BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)
    case AudioCodec::kDTSXP2:
      return MFT_REGISTER_TYPE_INFO{MFMediaType_Audio, MFAudioFormat_DTS_UHD};
    case AudioCodec::kDTS:
    case AudioCodec::kDTSE:
      return MFT_REGISTER_TYPE_INFO{MFMediaType_Audio, MFAudioFormat_DTS_RAW};
#endif
#if BUILDFLAG(ENABLE_PLATFORM_AC3_EAC3_AUDIO)
    case AudioCodec::kAC3:
      return MFT_REGISTER_TYPE_INFO{MFMediaType_Audio, MFAudioFormat_Dolby_AC3};
    case AudioCodec::kEAC3:
      return MFT_REGISTER_TYPE_INFO{MFMediaType_Audio,
                                    MFAudioFormat_Dolby_DDPlus};
#endif
#if BUILDFLAG(USE_PROPRIETARY_CODECS)
    case AudioCodec::kAAC:
      if (config.profile() == AudioCodecProfile::kXHE_AAC &&
          base::win::GetVersion() >= base::win::Version::WIN11_22H2) {
        return MFT_REGISTER_TYPE_INFO{MFMediaType_Audio, MFAudioFormat_AAC};
      }
      [[fallthrough]];
#endif
#if BUILDFLAG(ENABLE_PLATFORM_AC4_AUDIO)
    case AudioCodec::kAC4:
      return MFT_REGISTER_TYPE_INFO{MFMediaType_Audio, MFAudioFormat_Dolby_AC4};
#endif  // BUILDFLAG(ENABLE_PLATFORM_AC4_AUDIO)
    default:
      return std::nullopt;
  }
}

bool PopulateInputSample(IMFSample* sample, const DecoderBuffer& input) {
  Microsoft::WRL::ComPtr<IMFMediaBuffer> buffer;
  HRESULT hr = sample->GetBufferByIndex(0, &buffer);
  RETURN_ON_HR_FAILURE(hr, "Failed to get buffer from sample", false);

  DWORD max_length = 0;
  DWORD current_length = 0;
  uint8_t* destination_ptr = nullptr;
  hr = buffer->Lock(&destination_ptr, &max_length, &current_length);
  RETURN_ON_HR_FAILURE(hr, "Failed to lock buffer", false);
  // SAFETY: IMFMediaBuffer::Lock returns a pointer that points to at least
  // `max_length` many bytes.
  // https://learn.microsoft.com/en-us/windows/win32/api/mfobjects/nf-mfobjects-imfmediabuffer-lock
  auto destination = UNSAFE_BUFFERS(base::span(destination_ptr, max_length));

  RETURN_ON_FAILURE(!current_length, "Input length is zero", false);
  RETURN_ON_FAILURE(input.size() <= max_length, "Input length is too long",
                    false);
  destination.copy_prefix_from(input);

  hr = buffer->SetCurrentLength(input.size());
  RETURN_ON_HR_FAILURE(hr, "Failed to set buffer length", false);

  hr = buffer->Unlock();
  RETURN_ON_HR_FAILURE(hr, "Failed to unlock buffer", false);

  RETURN_ON_HR_FAILURE(
      sample->SetSampleTime(input.timestamp().InNanoseconds() / 100),
      "Failed to set input timestamp", false);
  RETURN_ON_HR_FAILURE(
      sample->SetSampleDuration(input.duration().InNanoseconds() / 100),
      "Failed to set input duration", false);
  return true;
}

int GetBytesPerFrame(AudioCodec codec) {
  switch (codec) {
#if BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)
    // DTS Sound Unbound MFT v1.3 supports 24-bit PCM output only
    case AudioCodec::kDTS:
    case AudioCodec::kDTSE:
    case AudioCodec::kDTSXP2:
      return 3;
#endif  // BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)
    default:
      return 4;
  }
}

}  // namespace

// static
std::unique_ptr<MediaFoundationAudioDecoder>
MediaFoundationAudioDecoder::Create() {
  return InitializeMediaFoundation()
             ? std::make_unique<MediaFoundationAudioDecoder>()
             : nullptr;
}

MediaFoundationAudioDecoder::MediaFoundationAudioDecoder() = default;

MediaFoundationAudioDecoder::~MediaFoundationAudioDecoder() = default;

AudioDecoderType MediaFoundationAudioDecoder::GetDecoderType() const {
  return AudioDecoderType::kMediaFoundation;
}

void MediaFoundationAudioDecoder::Initialize(const AudioDecoderConfig& config,
                                             CdmContext* cdm_context,
                                             InitCB init_cb,
                                             const OutputCB& output_cb,
                                             const WaitingCB& waiting_cb) {
  if (config.is_encrypted()) {
    std::move(init_cb).Run(
        DecoderStatus(DecoderStatus::Codes::kUnsupportedEncryptionMode,
                      "MFT Codec does not support encrypted content"));
    return;
  }

  config_ = config;
  output_cb_ = output_cb;
  state_ = DecoderState::kUninitialized;

  HRESULT hr = CreateDecoder();
  if (FAILED(hr)) {
    decoder_.Reset();
    output_sample_.Reset();
    usac_config_.reset();
    base::BindPostTaskToCurrentDefault(std::move(init_cb))
        .Run(DecoderStatus(DecoderStatus::Codes::kUnsupportedCodec));
    return;
  }

  state_ = DecoderState::kNormal;
  base::BindPostTaskToCurrentDefault(std::move(init_cb)).Run(OkStatus());
}

void MediaFoundationAudioDecoder::Decode(scoped_refptr<DecoderBuffer> buffer,
                                         DecodeCB decode_cb) {
  CHECK_NE(state_, DecoderState::kUninitialized);
  DecodeCB decode_cb_bound =
      base::BindPostTaskToCurrentDefault(std::move(decode_cb));

  switch (state_) {
    case DecoderState::kUninitialized:
      NOTREACHED();
    case DecoderState::kError:
      std::move(decode_cb_bound).Run(DecoderStatus::Codes::kFailed);
      return;
    case DecoderState::kDecodeFinished:
      std::move(decode_cb_bound).Run(DecoderStatus::Codes::kOk);
      return;
    case DecoderState::kNormal:
      break;
  }

  CHECK(decoder_);

  if (buffer->end_of_stream()) {
    switch (decoder_->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0)) {
      case S_OK: {
        OutputStatus rc;
        do {
          rc = PumpOutput(PumpState::kNormal);
        } while (rc == OutputStatus::kSuccess);
        // Return kOk if more input is needed since this is end of stream
        if (rc == OutputStatus::kFailed) {
          TransitionToError();
          std::move(decode_cb_bound).Run(DecoderStatus::Codes::kFailed);
        } else {
          state_ = DecoderState::kDecodeFinished;
          decoder_.Reset();
          output_sample_.Reset();
          usac_config_.reset();
          std::move(decode_cb_bound).Run(DecoderStatus::Codes::kOk);
        }
        return;
      }
      case MF_E_TRANSFORM_TYPE_NOT_SET:
        TransitionToError();
        std::move(decode_cb_bound)
            .Run(DecoderStatus::Codes::kPlatformDecodeFailure);
        return;
      default:
        TransitionToError();
        std::move(decode_cb_bound).Run(DecoderStatus::Codes::kFailed);
        return;
    }
  }

  if (buffer->is_encrypted()) {
    DLOG(ERROR) << "Encrypted buffer not supported";
    TransitionToError();
    std::move(decode_cb_bound)
        .Run(DecoderStatus::Codes::kUnsupportedEncryptionMode);
    return;
  }

  if (buffer->timestamp() == kNoTimestamp) {
    DLOG(ERROR) << "Received a buffer without timestamps!";
    TransitionToError();
    std::move(decode_cb_bound).Run(DecoderStatus::Codes::kMissingTimestamp);
    return;
  }

  if (buffer->size() == 0) {
    discard_helper_->ProcessBuffers(
        AudioDiscardHelper::TimeInfo::FromBuffer(*buffer), nullptr);
    std::move(decode_cb_bound).Run(OkStatus());
    return;
  }

  // TODO(crbug.com/593622758): Remove USAC bitstream validation once the
  // Windows Media Foundation xHE-AAC decoder safely rejects malformed
  // configurations.
  if (usac_config_ && usac_config_->has_audio_preroll) {
    mp4::UsacConfig new_config;
    const mp4::UsacPreRollStatus status = mp4::check_usac_config_change(
        *usac_config_, base::SpanToRustSlice(base::span(*buffer)), new_config);
    if (status == mp4::UsacPreRollStatus::Invalid) {
      DLOG(ERROR) << "Failed to parse USAC AudioPreRoll header.";
      TransitionToError();
      std::move(decode_cb_bound)
          .Run(DecoderStatus::Codes::kPlatformDecodeFailure);
      return;
    }
    if (status == mp4::UsacPreRollStatus::ConfigChanged) {
      usac_config_ = std::move(new_config);
    }
  }

  auto sample = CreateEmptySampleWithBuffer(buffer->size(), 0);
  if (!sample) {
    TransitionToError();
    std::move(decode_cb_bound).Run(DecoderStatus::Codes::kFailed);
    return;
  }

  if (!PopulateInputSample(sample.Get(), *buffer)) {
    TransitionToError();
    std::move(decode_cb_bound).Run(DecoderStatus::Codes::kFailed);
    return;
  }

  auto hr = decoder_->ProcessInput(0, sample.Get(), 0);
  if (hr != S_OK && hr != MF_E_NOTACCEPTING) {
    DecoderStatus::Codes rc;
    switch (hr) {
      case MF_E_NO_SAMPLE_DURATION:
        rc = DecoderStatus::Codes::kDecoderStreamInErrorState;
        break;
      case MF_E_TRANSFORM_TYPE_NOT_SET:
        rc = DecoderStatus::Codes::kPlatformDecodeFailure;
        break;
      case MF_E_NO_SAMPLE_TIMESTAMP:
        rc = DecoderStatus::Codes::kMissingTimestamp;
        break;
      default:
        rc = DecoderStatus::Codes::kFailed;
        break;
    }
    // Drop remaining samples on error, no need to call PumpOutput
    TransitionToError();
    std::move(decode_cb_bound).Run(rc);
    return;
  }

  current_buffer_time_info_ = AudioDiscardHelper::TimeInfo::FromBuffer(*buffer);

  bool decoded_frame_this_loop = false;
  OutputStatus rc;
  do {
    rc = PumpOutput(PumpState::kNormal);
    if (rc == OutputStatus::kNeedMoreInput)
      break;
    if (rc == OutputStatus::kFailed) {
      TransitionToError();
      std::move(decode_cb_bound).Run(DecoderStatus::Codes::kFailed);
      return;
    }
    decoded_frame_this_loop = true;
  } while (rc == OutputStatus::kSuccess);

  // Even if we didn't decode a frame this loop, we should still send the packet
  // to the discard helper for caching.
  if (!decoded_frame_this_loop) {
    const bool result =
        discard_helper_->ProcessBuffers(current_buffer_time_info_, nullptr);
    DCHECK(!result);
  }

  std::move(decode_cb_bound).Run(OkStatus());
}

void MediaFoundationAudioDecoder::Reset(base::OnceClosure reset_cb) {
  CHECK_NE(state_, DecoderState::kUninitialized);

  if (state_ == DecoderState::kNormal) {
    CHECK(decoder_);
    auto hr = decoder_->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
    if (hr == S_OK) {
      ResetTimestampState();
      base::BindPostTaskToCurrentDefault(std::move(reset_cb)).Run();
      return;
    }
    DLOG(ERROR) << "Reset failed with \"" << PrintHr(hr)
                << "\", recreating decoder";
  }

  // Recreate the decoder when resetting out of kDecodeFinished or kError (or if
  // MFT_MESSAGE_COMMAND_FLUSH failed) so a drained or failed MFT instance is
  // never reused.
  HRESULT hr = CreateDecoder();
  if (SUCCEEDED(hr)) {
    state_ = DecoderState::kNormal;
  } else {
    DLOG(ERROR) << "Failed to recreate decoder on Reset: \"" << PrintHr(hr)
                << "\"";
    TransitionToError();
  }

  base::BindPostTaskToCurrentDefault(std::move(reset_cb)).Run();
}

bool MediaFoundationAudioDecoder::NeedsBitstreamConversion() const {
  // DTS does not require any header/bit stream conversion
  return false;
}

bool MediaFoundationAudioDecoder::InitializeForTesting(
    const AudioDecoderConfig& config,
    const OutputCB& output_cb,
    Microsoft::WRL::ComPtr<IMFTransform> decoder) {
  config_ = config;
  output_cb_ = output_cb;
  decoder_ = std::move(decoder);
  output_sample_.Reset();
  usac_config_.reset();
  channel_count_ = 0u;
  channel_layout_ = CHANNEL_LAYOUT_UNSUPPORTED;
  sample_rate_ = 0u;
  if (!ValidateUsacConfig() || FAILED(ConfigureOutput())) {
    TransitionToError();
    return false;
  }
  state_ = DecoderState::kNormal;
  return true;
}

bool MediaFoundationAudioDecoder::ValidateUsacConfig() {
  usac_config_.reset();
  if (config_.codec() != AudioCodec::kAAC ||
      config_.profile() != AudioCodecProfile::kXHE_AAC ||
      !base::FeatureList::IsEnabled(kExtendedAudioBitstreamValidation)) {
    return true;
  }

  // TODO(crbug.com/593622758): Remove USAC bitstream validation once the
  // Windows Media Foundation xHE-AAC decoder safely rejects malformed
  // configurations.
  mp4::UsacConfig parsed;
  if (!mp4::parse_usac_config(base::SpanToRustSlice(config_.extra_data()),
                              parsed)) {
    DLOG(ERROR) << "Failed to parse USAC config.";
    return false;
  }
  usac_config_ = std::move(parsed);
  return true;
}

HRESULT MediaFoundationAudioDecoder::CreateDecoder() {
  decoder_.Reset();
  output_sample_.Reset();
  usac_config_.reset();
  channel_count_ = 0u;
  channel_layout_ = CHANNEL_LAYOUT_UNSUPPORTED;
  sample_rate_ = 0u;

  auto type_info = GetTypeInfo(config_);
  if (!type_info) {
    return E_NOTIMPL;
  }

  if (!ValidateUsacConfig()) {
    return MF_E_INVALIDMEDIATYPE;
  }

  // This shouldn't be possible outside of tests since production code will use
  // the MediaFoundationAudioDecoder::Create() which enforces this.
  if (!InitializeMediaFoundation()) {
    return kErrorInitializeMediaFoundation;
  }

  // Find the decoder factory.
  //
  // Note: It'd be nice if there was an asynchronous MFT (to avoid the need
  // for a codec pump), but alas MFT_ENUM_FLAG_ASYNC_MFT returns no matches :(
  base::win::ScopedCoMem<IMFActivate*> acts;
  UINT32 acts_num = 0;
  RETURN_IF_FAILED(MFTEnumEx(MFT_CATEGORY_AUDIO_DECODER,
                             MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT |
                                 MFT_ENUM_FLAG_SORTANDFILTER,
                             &type_info.value(), nullptr, &acts, &acts_num));

  if (acts_num < 1) {
    return MF_E_TOPO_CODEC_NOT_FOUND;
  }

  // Create the decoder from the factory. Activate the first MFT object. We need
  // to release acts regardless of success/failure here.
  HRESULT hr = acts[0]->ActivateObject(IID_PPV_ARGS(&decoder_));

  // SAFETY:
  // https://learn.microsoft.com/en-us/windows/win32/api/mfapi/nf-mfapi-mftenumex
  // The documentation states that `acts` points to a pointer array and
  // `acts_num` returns the number of elements in the array.
  for (auto* curr_act : UNSAFE_BUFFERS(base::span(acts.get(), acts_num))) {
    curr_act->Release();
  }
  RETURN_IF_FAILED(hr);

  Microsoft::WRL::ComPtr<IMFMediaType> input_type;
  if (config_.codec() == AudioCodec::kAAC) {
#if BUILDFLAG(USE_PROPRIETARY_CODECS)
    RETURN_IF_FAILED(GetAacAudioType(config_, &input_type));
#else
    return E_NOTIMPL;
#endif
  } else {
    RETURN_IF_FAILED(GetDefaultAudioType(config_, &input_type));
  }

  RETURN_IF_FAILED(decoder_->SetInputType(0, input_type.Get(), 0));
  return ConfigureOutput();
}

HRESULT MediaFoundationAudioDecoder::ConfigureOutput() {
  // Reset sample staging buffer before configure output, in case stream
  // configuration changed.
  output_sample_.Reset();
  Microsoft::WRL::ComPtr<IMFMediaType> output_type;
  for (uint32_t i = 0;; ++i) {
    RETURN_IF_FAILED(decoder_->GetOutputAvailableType(0, i, &output_type));

    GUID out_type;
    RETURN_IF_FAILED(output_type->GetGUID(MF_MT_MAJOR_TYPE, &out_type));
    GUID out_subtype;
    RETURN_IF_FAILED(output_type->GetGUID(MF_MT_SUBTYPE, &out_subtype));

#if BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)
    // Configuration specific to DTS Sound Unbound MFT v1.3.0
    // DTS-CA 5.1 (6 channels)
    constexpr uint32_t DTS_5_1 = 2;
    // DTS:X P2 5.1 (6 channels) or 5.1.4 (downmix to 6 channels)
    constexpr uint32_t DTSX_5_1_DOWNMIX = 3;

    if ((out_subtype == MFAudioFormat_PCM) &&
        ((config_.codec() == AudioCodec::kDTS && i == DTS_5_1) ||
         (config_.codec() == AudioCodec::kDTSE && i == DTS_5_1) ||
         (config_.codec() == AudioCodec::kDTSXP2 && i == DTSX_5_1_DOWNMIX))) {
      RETURN_IF_FAILED(decoder_->SetOutputType(0, output_type.Get(), 0));

      RETURN_IF_FAILED(
          output_type->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channel_count_));

      MFT_OUTPUT_STREAM_INFO info = {0};
      RETURN_IF_FAILED(decoder_->GetOutputStreamInfo(0, &info));

      if (channel_count_ == 6) {
        output_sample_ =
            CreateEmptySampleWithBuffer(info.cbSize, info.cbAlignment);
        RETURN_ON_FAILURE(!!output_sample_, "Failed to create staging sample",
                          E_OUTOFMEMORY);
      }
    }
#endif  // BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)

    if (CodecSupportsFloatOutput(config_.codec()) &&
        out_subtype == MFAudioFormat_Float) {
      base::win::ScopedCoMem<WAVEFORMATEX> wave_format;
      UINT32 wave_format_size;
      RETURN_IF_FAILED(MFCreateWaveFormatExFromMFMediaType(
          output_type.Get(), &wave_format, &wave_format_size));
      if (CodecSupportsFormat(config_, *wave_format)) {
        RETURN_IF_FAILED(decoder_->SetOutputType(0, output_type.Get(), 0));

        MFT_OUTPUT_STREAM_INFO info = {0};
        RETURN_IF_FAILED(decoder_->GetOutputStreamInfo(0, &info));

        output_sample_ =
            CreateEmptySampleWithBuffer(info.cbSize, info.cbAlignment);
        RETURN_ON_FAILURE(!!output_sample_, "Failed to create staging sample",
                          E_OUTOFMEMORY);

        channel_count_ = wave_format->nChannels;
      }
    }

    if (!output_sample_) {
      output_type.Reset();
      continue;
    }

    // Check the optional channel mask argument.
    ChannelConfig mask = 0u;
    HRESULT hr = output_type->GetUINT32(MF_MT_AUDIO_CHANNEL_MASK, &mask);
    if (hr == MF_E_ATTRIBUTENOTFOUND) {
      channel_layout_ = GuessChannelLayout(channel_count_);
    } else {
      RETURN_IF_FAILED(hr);
      channel_layout_ = ChannelConfigToChannelLayout(mask);

      RETURN_ON_FAILURE(
          static_cast<uint32_t>(ChannelLayoutToChannelCount(channel_layout_)) ==
                  channel_count_ ||
              channel_layout_ == CHANNEL_LAYOUT_DISCRETE,
          "Channel layout and channel count don't match", E_UNEXPECTED);
    }

    const auto current_sample_rate = sample_rate_;
    RETURN_IF_FAILED(
        output_type->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sample_rate_));

    RETURN_ON_FAILURE(
        channel_count_ > 0 && channel_count_ <= limits::kMaxChannels,
        "Channel count is not supported", E_UNEXPECTED);

    RETURN_ON_FAILURE(sample_rate_ >= limits::kMinSampleRate &&
                          sample_rate_ <= limits::kMaxSampleRate,
                      "Sample rate is not supported", E_UNEXPECTED);

    if (current_sample_rate != sample_rate_) {
      ResetTimestampState();
    }
    RETURN_IF_FAILED(
        decoder_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0));
    return S_OK;
  }

  NOTREACHED();
}

MediaFoundationAudioDecoder::OutputStatus
MediaFoundationAudioDecoder::PumpOutput(PumpState pump_state) {
  // Unlike video, the audio MFT requires that we provide the output sample
  // instead of allocating it for us.
  MFT_OUTPUT_DATA_BUFFER output_data_buffer = {0};
  output_data_buffer.pSample = output_sample_.Get();

  DWORD status = 0;
  auto hr = decoder_->ProcessOutput(0, 1, &output_data_buffer, &status);
  if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
    DVLOG(3) << __func__ << "More input needed to decode outputs.";
    return OutputStatus::kNeedMoreInput;
  }

  if (hr == MF_E_TRANSFORM_STREAM_CHANGE &&
      pump_state != PumpState::kStreamChange) {
    if (FAILED(ConfigureOutput())) {
      return OutputStatus::kFailed;
    }

    DVLOG(1) << "New config: ch=" << channel_count_ << ", sr=" << sample_rate_
             << " (" << config_.AsHumanReadableString() << ")";
    return PumpOutput(PumpState::kStreamChange);
  }

  RETURN_ON_HR_FAILURE(hr, "Failed to process output", OutputStatus::kFailed);

  // Unused, but must be released.
  IMFCollection* events = output_data_buffer.pEvents;
  if (events)
    events->Release();

  Microsoft::WRL::ComPtr<IMFMediaBuffer> output_buffer;
  RETURN_ON_HR_FAILURE(
      output_sample_->ConvertToContiguousBuffer(&output_buffer),
      "Failed to map sample into a contiguous output buffer",
      OutputStatus::kFailed);

  DWORD current_length = 0;
  uint8_t* destination_ptr = nullptr;
  RETURN_ON_HR_FAILURE(
      output_buffer->Lock(&destination_ptr, nullptr, &current_length),
      "Failed to lock output buffer", OutputStatus::kFailed);
  // SAFETY: IMFMediaBuffer::Lock returns a pointer that points to at least
  // `current_length` many bytes (and up to a larger max, which we discard).
  // https://learn.microsoft.com/en-us/windows/win32/api/mfobjects/nf-mfobjects-imfmediabuffer-lock
  auto destination =
      UNSAFE_BUFFERS(base::span(destination_ptr, current_length));

  // Output is always configured to be interleaved float.
  int sample_byte_len = GetBytesPerFrame(config_.codec());
  size_t frames = (current_length / sample_byte_len / channel_count_);
  RETURN_ON_FAILURE(frames > 0u, "Invalid output buffer size",
                    OutputStatus::kFailed);

  if (!pool_)
    pool_ = base::MakeRefCounted<AudioBufferMemoryPool>();

  scoped_refptr<AudioBuffer> audio_buffer;

#if BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)
  // DTS Sound Unbound MFT v1.3.0 outputs 24-bit PCM samples, and will
  // be converted to 32-bit float
  if (config_.codec() == AudioCodec::kDTS ||
      config_.codec() == AudioCodec::kDTSE ||
      config_.codec() == AudioCodec::kDTSXP2) {
    audio_buffer =
        AudioBuffer::CreateBuffer(kSampleFormatF32, channel_layout_,
                                  channel_count_, sample_rate_, frames, pool_);
    auto dts_source = destination;
    for (float& sample : audio_buffer->interleaved_data_cast<float>()) {
      auto dts_bytes = dts_source.take_first<3u>();
      auto a = static_cast<int8_t>(dts_bytes[0u]);
      auto b = static_cast<int8_t>(dts_bytes[1u]);
      auto c = static_cast<int8_t>(dts_bytes[2u]);
      int32_t pcmi = (int32_t{a} << 8) & 0xff00;
      pcmi |= (int32_t{b} << 16) & 0xff0000;
      pcmi |= (int32_t{c} << 24) & 0xff000000;
      sample = SignedInt32SampleTypeTraits::ToFloat(pcmi);
    }
  }
#endif  // BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)

  if (CodecSupportsFloatOutput(config_.codec())) {
    const size_t data_size = frames * channel_count_ * sizeof(float);
    const base::span<const uint8_t> destination_span[] = {
        destination.first(data_size)};
    audio_buffer = AudioBuffer::CopyFrom(
        kSampleFormatF32, channel_layout_, channel_count_, sample_rate_, frames,
        // Sample format `kSampleFormatF32` is interleaved, so AudioBuffer reads
        // only the first span. It contains all channels for `frames`.
        destination_span, base::TimeDelta(), pool_);
  }

  RETURN_ON_FAILURE(!!audio_buffer, "Failed to create output buffer",
                    OutputStatus::kFailed);

  // Important to reset length to 0 since we reuse a same output buffer
  output_buffer->SetCurrentLength(0);
  output_buffer->Unlock();

  if (discard_helper_->ProcessBuffers(current_buffer_time_info_,
                                      audio_buffer.get())) {
    base::BindPostTaskToCurrentDefault(output_cb_).Run(std::move(audio_buffer));
  }

  return OutputStatus::kSuccess;
}

void MediaFoundationAudioDecoder::ResetTimestampState() {
  discard_helper_ =
      std::make_unique<AudioDiscardHelper>(sample_rate_, config_.codec_delay(),
                                           /*delayed_discard=*/true);
  discard_helper_->Reset(config_.codec_delay());
}

void MediaFoundationAudioDecoder::TransitionToError() {
  state_ = DecoderState::kError;
  decoder_.Reset();
  output_sample_.Reset();
  usac_config_.reset();
}

}  // namespace media
