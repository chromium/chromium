// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/services/devtools_media_encoding_service/devtools_media_encoding_service_impl.h"

#include <ranges>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "media/audio/audio_opus_encoder.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_bus.h"
#include "media/base/decoder_buffer.h"
#include "media/base/offloading_audio_encoder.h"
#include "media/base/video_frame.h"
#include "media/media_buildflags.h"
#include "media/mojo/common/media_type_converters.h"
#include "media/muxers/live_webm_muxer_delegate.h"
#include "media/muxers/mp4_muxer.h"
#include "media/muxers/mp4_muxer_delegate.h"
#include "media/muxers/muxer.h"
#include "media/muxers/muxer_timestamp_adapter.h"
#include "media/muxers/webm_muxer.h"
#include "media/video/offloading_video_encoder.h"
#if BUILDFLAG(ENABLE_LIBAOM)
#include "media/video/av1_video_encoder.h"
#endif
#if BUILDFLAG(ENABLE_LIBVPX)
#include "media/video/vpx_video_encoder.h"
#endif

namespace content {

namespace {

using devtools_media_encoding_service::mojom::Output;

// Whether this build has the video encoder that `output` needs.
bool IsOutputSupported(Output output) {
  switch (output) {
    case Output::kWebm:
      return BUILDFLAG(ENABLE_LIBVPX);
    case Output::kMp4:
    case Output::kEncodedFrames:
      return BUILDFLAG(ENABLE_LIBAOM);
  }
  NOTREACHED();
}

}  // namespace

DevToolsMediaEncodingServiceImpl::DevToolsMediaEncodingServiceImpl(
    mojo::PendingReceiver<
        devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
        receiver)
    : receiver_(this, std::move(receiver)) {}

DevToolsMediaEncodingServiceImpl::~DevToolsMediaEncodingServiceImpl() {
  StopRecording();
  screencast_muxer_.reset();
}

void DevToolsMediaEncodingServiceImpl::StartRecording(
    mojo::PendingRemote<devtools_media_encoding_service::mojom::
                            DevToolsMediaEncodingServiceClient> client,
    devtools_media_encoding_service::mojom::RecordingOptionsPtr options) {
  // The browser checks the support before it starts the service.
  if (!IsOutputSupported(options->output)) {
    receiver_.ReportBadMessage("Video encoding is not supported");
    return;
  }
  if (client_.is_bound()) {
    receiver_.ReportBadMessage("Recording is already active");
    return;
  }
  if (options->output == Output::kEncodedFrames && options->record_audio) {
    receiver_.ReportBadMessage("Audio is not supported with kEncodedFrames");
    return;
  }

  output_ = options->output;
  switch (output_) {
    case Output::kWebm:
      video_codec_ = media::VideoCodec::kVP9;
      video_profile_ = media::VP9PROFILE_PROFILE0;
      break;
    case Output::kMp4:
    case Output::kEncodedFrames:
      video_codec_ = media::VideoCodec::kAV1;
      video_profile_ = media::AV1PROFILE_PROFILE_MAIN;
      break;
  }
  latency_mode_ = options->latency_mode;
  screencast_frame_rate_ = options->frame_rate != 0
                               ? options->frame_rate
                               : (IsMuxedOutput() ? 30 : 60);
  record_audio_ = options->record_audio;
  keyframe_interval_ =
      options->keyframe_interval != 0
          ? options->keyframe_interval
          : (IsMuxedOutput() ? screencast_frame_rate_ * 2 : 60);

  client_.Bind(std::move(client));
  stopping_ = false;
  wait_for_queues_to_finish_ = false;
  last_video_frame_ = nullptr;
  video_encoder_initializing_ = false;
  video_encoder_flushing_ = false;
  last_surface_size_ = gfx::Size();
  screencast_muxer_.reset();
  screencast_video_encoder_.reset();

  if (IsMuxedOutput()) {
    screencast_muxer_ = CreateMuxer();
  }
}

bool DevToolsMediaEncodingServiceImpl::IsMuxedOutput() const {
  switch (output_) {
    case Output::kMp4:
    case Output::kWebm:
      return true;
    case Output::kEncodedFrames:
      return false;
  }
  NOTREACHED();
}

std::unique_ptr<media::MuxerTimestampAdapter>
DevToolsMediaEncodingServiceImpl::CreateMuxer() {
  CHECK(IsMuxedOutput());
  media::Muxer::WriteDataCB write_data = base::BindRepeating(
      [](base::WeakPtr<DevToolsMediaEncodingServiceImpl> self,
         base::span<const uint8_t> data) {
        if (self && self->client_.is_bound()) {
          self->client_->OnData(std::vector<uint8_t>(std::from_range, data));
        }
      },
      weak_factory_.GetWeakPtr());

  std::unique_ptr<media::Muxer> muxer;
  switch (output_) {
    case Output::kWebm:
      // The data goes to the client as a stream that cannot be rewritten. Thus
      // the muxer writes a live WebM, without a duration and without cues in
      // the header.
      muxer = std::make_unique<media::WebmMuxer>(
          media::AudioCodec::kOpus, true, record_audio_,
          std::make_unique<media::LiveWebmMuxerDelegate>(std::move(write_data)),
          std::nullopt);
      break;
    case Output::kMp4:
      muxer = std::make_unique<media::Mp4Muxer>(
          media::AudioCodec::kOpus, true, record_audio_,
          std::make_unique<media::Mp4MuxerDelegate>(
              media::AudioCodec::kOpus, video_codec_, video_profile_,
              media::kNoVideoCodecLevel, false, std::move(write_data)),
          std::nullopt);
      break;
    case Output::kEncodedFrames:
      NOTREACHED();
  }
  return std::make_unique<media::MuxerTimestampAdapter>(std::move(muxer), true,
                                                        record_audio_);
}

std::unique_ptr<media::VideoEncoder>
DevToolsMediaEncodingServiceImpl::CreateVideoEncoder() {
  std::unique_ptr<media::VideoEncoder> encoder;
  if (video_codec_ == media::VideoCodec::kVP9) {
#if BUILDFLAG(ENABLE_LIBVPX)
    encoder = std::make_unique<media::VpxVideoEncoder>();
#endif
  } else {
#if BUILDFLAG(ENABLE_LIBAOM)
    encoder = std::make_unique<media::Av1VideoEncoder>();
#endif
  }
  if (!encoder) {
    return nullptr;
  }
  return std::make_unique<media::OffloadingVideoEncoder>(std::move(encoder));
}

void DevToolsMediaEncodingServiceImpl::InitializeVideoEncoder() {
  screencast_video_encoder_ = CreateVideoEncoder();
  if (!screencast_video_encoder_) {
    return;
  }
  video_encoder_initializing_ = true;

  media::VideoEncoder::Options options;
  options.frame_size = last_surface_size_;
  options.framerate = screencast_frame_rate_;
  options.keyframe_interval = keyframe_interval_;
  options.latency_mode =
      latency_mode_ ==
              devtools_media_encoding_service::mojom::LatencyMode::kQuality
          ? media::VideoEncoder::LatencyMode::Quality
          : media::VideoEncoder::LatencyMode::Realtime;
  options.content_hint = media::VideoEncoder::ContentHint::Screen;

  screencast_video_encoder_->Initialize(
      video_profile_, options, base::DoNothing(),
      base::BindRepeating(
          &DevToolsMediaEncodingServiceImpl::OnScreencastEncodedFrame,
          weak_factory_.GetWeakPtr()),
      base::BindOnce(
          [](base::WeakPtr<DevToolsMediaEncodingServiceImpl> self,
             media::EncoderStatus status) {
            if (!self) {
              return;
            }
            self->video_encoder_initializing_ = false;
            if (!self->client_.is_bound() || self->stopping_) {
              return;
            }
            if (!status.is_ok()) {
              self->wait_for_queues_to_finish_ = false;
              self->last_video_frame_ = nullptr;
              self->video_frame_queue_.clear();
              self->StopRecording();
              return;
            }
            self->ProcessVideoFrameQueue();
          },
          weak_factory_.GetWeakPtr()));
}

void DevToolsMediaEncodingServiceImpl::RecordVideoFrame(
    const scoped_refptr<media::VideoFrame>& frame) {
  if (!client_.is_bound() || stopping_ || wait_for_queues_to_finish_ ||
      !frame) {
    return;
  }
  last_video_frame_ = frame;
  last_video_frame_receive_time_ = base::TimeTicks::Now();
  video_frame_queue_.push_back(frame);
  ProcessVideoFrameQueue();
}

void DevToolsMediaEncodingServiceImpl::ProcessVideoFrameQueue() {
  if (!client_.is_bound() || stopping_) {
    return;
  }

  while (!video_frame_queue_.empty()) {
    if (stopping_ || video_encoder_flushing_ || video_encoder_initializing_) {
      break;
    }
    auto frame = video_frame_queue_.front();
    const gfx::Size surface_size = frame->visible_rect().size();
    if (!screencast_video_encoder_) {
      last_surface_size_ = surface_size;
      InitializeVideoEncoder();
      return;
    }
    if (surface_size != last_surface_size_) {
      last_surface_size_ = surface_size;
      video_encoder_flushing_ = true;

      screencast_video_encoder_->Flush(base::BindOnce(
          &DevToolsMediaEncodingServiceImpl::OnVideoEncoderFlushedAndRecreate,
          weak_factory_.GetWeakPtr()));
      return;
    }

    video_frame_queue_.pop_front();
    screencast_video_encoder_->Encode(
        frame, media::VideoEncoder::EncodeOptions(false),
        base::BindOnce(
            [](base::WeakPtr<DevToolsMediaEncodingServiceImpl> self,
               media::EncoderStatus status) {
              if (self) {
                if (!status.is_ok()) {
                  self->wait_for_queues_to_finish_ = false;
                  self->last_video_frame_ = nullptr;
                  self->video_frame_queue_.clear();
                  self->StopRecording();
                } else {
                  self->TryFlushEncoders();
                }
              }
            },
            weak_factory_.GetWeakPtr()));
  }

  TryFlushEncoders();
}

void DevToolsMediaEncodingServiceImpl::OnVideoEncoderFlushedAndRecreate(
    media::EncoderStatus status) {
  video_encoder_flushing_ = false;
  if (stopping_) {
    OnEncoderFlushed(status);
    return;
  }

  if (!status.is_ok()) {
    wait_for_queues_to_finish_ = false;
    last_video_frame_ = nullptr;
    video_frame_queue_.clear();
    screencast_video_encoder_.reset();
    StopRecording();
    return;
  }

  InitializeVideoEncoder();
}

void DevToolsMediaEncodingServiceImpl::RecordAudioBuffer(
    media::mojom::AudioBufferPtr buffer) {
  if (!screencast_muxer_ || stopping_ || wait_for_queues_to_finish_ ||
      !buffer || !record_audio_) {
    return;
  }

  auto audio_buffer =
      mojo::ConvertTo<scoped_refptr<media::AudioBuffer>>(std::move(buffer));
  if (!audio_buffer) {
    return;
  }

  const int sample_rate = audio_buffer->sample_rate();
  base::TimeTicks capture_time = base::TimeTicks() + audio_buffer->timestamp();
  auto audio_bus =
      media::AudioBuffer::WrapOrCopyToAudioBus(std::move(audio_buffer));
  if (!audio_bus) {
    return;
  }
  EncodeAudio(std::move(audio_bus), sample_rate, capture_time);
}

void DevToolsMediaEncodingServiceImpl::EncodeAudio(
    std::unique_ptr<media::AudioBus> audio_bus,
    int sample_rate,
    base::TimeTicks capture_time) {
  if (!screencast_audio_encoder_) {
    screencast_audio_encoder_ = std::make_unique<media::OffloadingAudioEncoder>(
        std::make_unique<media::AudioOpusEncoder>());
    media::AudioEncoder::Options audio_options;
    audio_options.codec = media::AudioCodec::kOpus;
    audio_options.sample_rate = sample_rate;
    audio_options.channels = audio_bus->channels();
    audio_options.bitrate = 128000;

    screencast_audio_encoder_->Initialize(
        audio_options,
        base::BindRepeating(
            &DevToolsMediaEncodingServiceImpl::OnScreencastEncodedAudio,
            weak_factory_.GetWeakPtr()),
        base::DoNothing());
  }

  screencast_audio_encoder_->Encode(
      std::move(audio_bus), capture_time,
      base::BindOnce(
          [](base::WeakPtr<DevToolsMediaEncodingServiceImpl> self,
             media::EncoderStatus status) {
            if (self) {
              if (!status.is_ok()) {
                self->wait_for_queues_to_finish_ = false;
                self->last_video_frame_ = nullptr;
                self->video_frame_queue_.clear();
                self->StopRecording();
              } else {
                self->TryFlushEncoders();
              }
            }
          },
          weak_factory_.GetWeakPtr()));
  TryFlushEncoders();
}

void DevToolsMediaEncodingServiceImpl::EncodeSilenceIfNoAudio() {
  if (output_ != Output::kWebm || !record_audio_ || !screencast_muxer_ ||
      screencast_audio_encoder_ || !last_video_frame_) {
    return;
  }
  constexpr int kSampleRate = 48000;
  constexpr int kChannels = 2;
  // 20 ms, one Opus frame.
  constexpr int kFrames = kSampleRate / 50;
  auto audio_bus = media::AudioBus::Create(kChannels, kFrames);
  audio_bus->Zero();
  EncodeAudio(std::move(audio_bus), kSampleRate,
              base::TimeTicks() + last_video_frame_->timestamp());
}

void DevToolsMediaEncodingServiceImpl::TryFlushEncoders() {
  if (!wait_for_queues_to_finish_) {
    return;
  }
  if (!video_frame_queue_.empty() || video_encoder_flushing_ ||
      video_encoder_initializing_) {
    return;
  }

  wait_for_queues_to_finish_ = false;
  stopping_ = true;

  auto* video_encoder = screencast_video_encoder_.get();
  auto* audio_encoder = screencast_audio_encoder_.get();

  int expected_flushes = 0;
  if (video_encoder) {
    expected_flushes++;
  }
  if (audio_encoder) {
    expected_flushes++;
  }

  encoders_flushing_ = expected_flushes;

  if (video_encoder && !video_encoder_flushing_) {
    video_encoder->Flush(
        base::BindOnce(&DevToolsMediaEncodingServiceImpl::OnEncoderFlushed,
                       weak_factory_.GetWeakPtr()));
  }
  if (audio_encoder) {
    audio_encoder->Flush(
        base::BindOnce(&DevToolsMediaEncodingServiceImpl::OnEncoderFlushed,
                       weak_factory_.GetWeakPtr()));
  }

  if (expected_flushes == 0) {
    screencast_muxer_.reset();
    screencast_video_encoder_.reset();
    screencast_audio_encoder_.reset();
    if (client_.is_bound()) {
      client_->OnClosed();
      client_.reset();
    }
    stopping_ = false;
  }
}

void DevToolsMediaEncodingServiceImpl::StopRecording() {
  if (!client_.is_bound() || stopping_ || wait_for_queues_to_finish_) {
    return;
  }

  // WebmMuxer writes no frames until each of its tracks has one, and drops the
  // frames that it holds when it is flushed. Thus without this a WebM
  // recording with audio would be empty if no audio arrived, for example when
  // the recording stops early or the audio capture fails.
  EncodeSilenceIfNoAudio();

  if (IsMuxedOutput() && last_video_frame_) {
    base::TimeDelta delay =
        base::TimeTicks::Now() - last_video_frame_receive_time_;
    if (delay.is_positive()) {
      auto tail_frame = media::VideoFrame::WrapVideoFrame(
          last_video_frame_, last_video_frame_->format(),
          last_video_frame_->visible_rect(), last_video_frame_->natural_size());
      if (tail_frame) {
        tail_frame->set_timestamp(last_video_frame_->timestamp() + delay);
        video_frame_queue_.push_back(std::move(tail_frame));
      }
    }
  }

  wait_for_queues_to_finish_ = true;
  ProcessVideoFrameQueue();
  TryFlushEncoders();
}

void DevToolsMediaEncodingServiceImpl::OnEncoderFlushed(
    media::EncoderStatus status) {
  encoders_flushing_--;
  if (encoders_flushing_ <= 0) {
    encoders_flushing_ = 0;
    screencast_muxer_.reset();
    screencast_video_encoder_.reset();
    screencast_audio_encoder_.reset();
    if (client_.is_bound()) {
      client_->OnClosed();
      client_.reset();
    }
    stopping_ = false;
  }
}

void DevToolsMediaEncodingServiceImpl::OnScreencastEncodedAudio(
    media::EncodedAudioBuffer encoded_audio,
    std::optional<media::AudioEncoder::CodecDescription> description) {
  if (!screencast_muxer_ || encoded_audio.encoded_data.empty()) {
    return;
  }

  bool is_key_frame = true;
  base::TimeDelta timestamp = encoded_audio.timestamp - base::TimeTicks();

  auto decoder_buffer =
      media::DecoderBuffer::FromArray(std::move(encoded_audio.encoded_data));
  decoder_buffer->set_timestamp(timestamp);
  decoder_buffer->set_duration(encoded_audio.duration);
  decoder_buffer->set_is_key_frame(is_key_frame);

  screencast_muxer_->OnEncodedAudio(
      encoded_audio.params, std::move(decoder_buffer), std::move(description),
      encoded_audio.timestamp);
}

void DevToolsMediaEncodingServiceImpl::OnScreencastEncodedFrame(
    media::VideoEncoderOutput output,
    std::optional<media::VideoEncoder::CodecDescription> description) {
  if (!client_.is_bound() || output.data.empty()) {
    return;
  }

  if (!IsMuxedOutput()) {
    client_->OnEncodedVideoFrame(
        std::vector<uint8_t>(std::from_range, output.data), output.key_frame,
        output.timestamp);
    return;
  }
  if (!screencast_muxer_) {
    return;
  }

  bool is_key_frame = output.key_frame;
  base::TimeDelta timestamp = output.timestamp;

  auto decoder_buffer = media::DecoderBuffer::FromArray(std::move(output.data));
  decoder_buffer->set_timestamp(timestamp);
  decoder_buffer->set_is_key_frame(is_key_frame);

  media::Muxer::VideoParameters params(
      output.encoded_size.value_or(last_surface_size_), screencast_frame_rate_,
      video_codec_, output.color_space, std::nullopt);

  screencast_muxer_->OnEncodedVideo(params, std::move(decoder_buffer),
                                    std::move(description),
                                    base::TimeTicks() + timestamp);
}

}  // namespace content
