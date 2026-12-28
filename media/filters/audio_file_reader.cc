// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/audio_file_reader.h"

#include <stddef.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numeric>
#include <vector>

#include "base/auto_reset.h"
#include "base/compiler_specific.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/numerics/safe_math.h"
#include "base/time/time.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_sample_types.h"
#include "media/base/decoder_buffer.h"
#include "media/base/media_switches.h"
#include "media/ffmpeg/ffmpeg_common.h"
#include "media/ffmpeg/scoped_av_packet.h"
#include "media/filters/opus_audio_decoder.h"
#include "media/formats/mpeg/mpeg1_audio_stream_parser.h"
#include "media/media_buildflags.h"

#if BUILDFLAG(ENABLE_FFMPEG_AUDIO_DECODERS)
#include "media/filters/ffmpeg_audio_decoder.h"
#endif

#if BUILDFLAG(ENABLE_SYMPHONIA)
#include "media/filters/symphonia_audio_decoder.h"
#endif

namespace media {

namespace {

// AAC(M4A) decoding specific constants.
static const int kAACPrimingFrameCount = 2112;
static const int kAACRemainderFrameCount = 519;

}  // namespace

AudioFileReader::AudioFileReader(FFmpegURLProtocol* protocol)
    : protocol_(protocol) {}

AudioFileReader::~AudioFileReader() {
  Close();
}

bool AudioFileReader::Open() {
  return OpenDemuxer() && OpenDecoder();
}

bool AudioFileReader::OpenDecoder() {
  config_.reset();
  AudioDecoderConfig config;
  if (!AVCodecContextToAudioDecoderConfig(
          codec_context_.get(), EncryptionScheme::kUnencrypted, &config)) {
    return false;
  }

  if (!config.IsValidConfig()) {
    return false;
  }

  // Verify the channel layout is supported by Chrome.  Acts as a sanity check
  // against invalid files.  See http://crbug.com/171962
  if (ChannelLayoutToChromeChannelLayout(codec_context_->ch_layout) ==
      CHANNEL_LAYOUT_UNSUPPORTED) {
    return false;
  }

  config_ = std::move(config);

  // Under a very specific set of circumstances, we can use the
  // SymphoniaAudioDecoder.
#if BUILDFLAG(ENABLE_SYMPHONIA)
  if (SymphoniaAudioDecoder::IsCodecSupported(config_->codec())) {
    decoder_ = std::make_unique<SymphoniaAudioDecoder>(
        nullptr, &media_log_,
        SymphoniaAudioDecoder::ExecutionMode::kSynchronous);
  }
#endif

  if (!decoder_ && config_->codec() == AudioCodec::kOpus) {
    decoder_ = std::make_unique<OpusAudioDecoder>(
        nullptr, OpusAudioDecoder::ExecutionMode::kSynchronous);
  }

  // FFmpegAudioDecoder handles the remaining codecs (AAC).
#if BUILDFLAG(ENABLE_FFMPEG_AUDIO_DECODERS)
  if (!decoder_) {
    decoder_ = std::make_unique<FFmpegAudioDecoder>(
        nullptr, &media_log_, FFmpegAudioDecoder::ExecutionMode::kSynchronous);
  }
#endif

  if (!decoder_) {
    DLOG(WARNING) << "No audio decoder for codec " << config_->codec();
    return false;
  }

  // When demuxing opus from an Ogg container, ffmpeg somehow ends up generating
  // the skip information twice. Once as discard adding and once as internally
  // handled pre-skip. Setting the flag below forces FFmpegAudioDecoder to tell
  // ffmpeg to disable any manual trimming of the stream. Trimming is instead
  // handled by the AudioDiscardHelper within FFmpegAudioDecoder.
  if (config_->codec() == AudioCodec::kOpus &&
      glue_->container() ==
          container_names::MediaContainerName::kContainerOgg) {
    config_->disable_discard_decoder_delay();
  }

  std::optional<bool> initialize_status;
  decoder_->Initialize(
      *config_, nullptr,
      base::BindOnce([](std::optional<bool>* status_out,
                        DecoderStatus s) { *status_out = s.is_ok(); },
                     &initialize_status),
      base::BindRepeating(&AudioFileReader::OnOutput, base::Unretained(this)),
      base::DoNothing());
  return initialize_status.value();
}

bool AudioFileReader::OpenDemuxer() {
  glue_ = std::make_unique<FFmpegGlue>(protocol_);
  AVFormatContext* format_context = glue_->format_context();

  // Open FFmpeg AVFormatContext.
  if (!glue_->OpenContext()) {
    DLOG(WARNING) << "AudioFileReader::Open() : error in avformat_open_input()";
    return false;
  }

  const int result = avformat_find_stream_info(format_context, nullptr);
  if (result < 0) {
    DLOG(WARNING)
        << "AudioFileReader::Open() : error in avformat_find_stream_info()";
    return false;
  }

  // Calling avformat_find_stream_info can uncover new streams. We wait till now
  // to find the first audio stream, if any.
  codec_context_.reset();
  const auto streams = AVFormatContextToSpan(format_context);
  auto stream_result =
      std::ranges::find_if(streams, [](const AVStream* stream) {
        return stream->codecpar->codec_type == AVMEDIA_TYPE_AUDIO;
      });
  if (stream_result == streams.end()) {
    return false;
  }
  stream_index_ = std::distance(streams.begin(), stream_result);

  // Get the codec context.
  codec_context_ = AVStreamToAVCodecContext(stream());
  if (!codec_context_) {
    return false;
  }

  return true;
}

bool AudioFileReader::HasKnownDuration() const {
  return glue_->format_context()->duration != AV_NOPTS_VALUE;
}

void AudioFileReader::Close() {
  decoder_.reset();
  codec_context_.reset();
  glue_.reset();
}

size_t AudioFileReader::Read(
    std::vector<std::unique_ptr<AudioBus>>* decoded_audio_packets,
    int packets_to_read) {
  DCHECK(glue_ && decoder_)
      << "AudioFileReader::Read() : reader is not opened!";

  base::AutoReset packet_reset(&decoded_audio_packets_, decoded_audio_packets);
  num_frames_emitted_ = 0;

  bool decode_success = true;
  auto packet = ScopedAVPacket::Allocate();
  int packets_read = 0;
  while (packets_read++ < packets_to_read && ReadPacket(packet.get())) {
    decode_success = DecodePacket(packet) && !on_output_error_;
    av_packet_unref(packet.get());
    if (!decode_success) {
      break;
    }
  }

  if (decode_success) {
    std::optional<DecoderStatus> flush_status;
    // Flush the decoder.
    decoder_->Decode(
        DecoderBuffer::CreateEOSBuffer(),
        base::BindOnce([](std::optional<DecoderStatus>& flush_status,
                          DecoderStatus status) { flush_status = status; },
                       std::ref(flush_status)));

    // TODO(crbug.com/438286679): add more robust error checking to this method.
    // Currently, we just ensure that the decode callback is ran, and not its
    // success.
    CHECK(flush_status.has_value());
  }

  if (pending_output_buffer_) {
    FinalizeDecodedBuffer(
        std::move(pending_output_buffer_),
        /*is_final_output=*/decode_success && !on_output_error_);
  }

  // Note: On decoding failures or midstream configuration changes, we return
  // whatever audio has been decoded up to this point rather than failing the
  // entire read operation (which would reject WebAudio's decodeAudioData
  // promise). Some web clients rely on this best-effort behavior for partially
  // corrupt files.
  return std::accumulate(
      decoded_audio_packets->begin(), decoded_audio_packets->end(), 0,
      [](size_t total, const auto& bus) { return total + bus->frames(); });
}

void AudioFileReader::FinalizeDecodedBuffer(scoped_refptr<AudioBuffer> buffer,
                                            bool is_final_output) {
  // Drop buffers that are entirely before the zero start time.
  if (buffer->timestamp() + buffer->duration() < base::TimeDelta()) {
    return;
  }

  // Trim buffers that start before the zero start time.
  if (buffer->timestamp() < base::TimeDelta()) {
    const base::TimeDelta trim_time = base::TimeDelta() - buffer->timestamp();
    const int frames_to_trim =
        AudioTimestampHelper::TimeToFrames(trim_time, buffer->sample_rate());
    buffer->TrimStart(frames_to_trim);
    buffer->set_timestamp(base::TimeDelta());
  }

  // If the entire buffer was trimmed, drop it.
  if (!buffer->frame_count()) {
    return;
  }

  if (is_final_output) {
    MaybeTrimAacFinalBuffer(buffer.get());
  }

  if (!buffer->frame_count()) {
    return;
  }

  num_frames_emitted_ += buffer->frame_count();

  if (decoded_audio_packets_) {
    decoded_audio_packets_->push_back(
        AudioBuffer::WrapOrCopyToAudioBus(std::move(buffer)));
  }
}

void AudioFileReader::MaybeTrimAacFinalBuffer(AudioBuffer* buffer) {
  if (config_->codec() != AudioCodec::kAAC) {
    return;
  }

  // AAC encoders introduce padding (priming and remainder samples) to fill
  // fixed-size transform blocks. We need to trim these padding samples from
  // the end of the stream to ensure gapless playback.
  //
  // We attempt two methods:
  // 1. Packet-duration based trim (precise, uses sample table metadata).
  // 2. Container-duration based trim (fallback, uses overall track duration).

  // Method 1: Try to trim based on the last packet's duration reported by the
  // demuxer (usually derived from the `stts` sample table). This is preferred
  // because it uses the stream's native timescale and is sample-accurate.
  if (last_packet_duration_ > base::TimeDelta()) {
    int frames_read = buffer->frame_count();
    const base::TimeDelta frame_duration =
        AudioTimestampHelper::FramesToTime(frames_read, sample_rate());

    if (last_packet_duration_ < frame_duration) {
      const int new_frames_read = base::ClampFloor(
          frames_read * (last_packet_duration_ / frame_duration));
      DVLOG(2) << "Shrinking AAC frame from " << frames_read << " to "
               << new_frames_read << " based on packet duration.";
      frames_read = new_frames_read;

      // Trim the empty frames at the end.
      buffer->TrimEnd(buffer->frame_count() - frames_read);
      return;
    }
  }

  // Method 2: If the demuxer did not report a shortened duration for the last
  // packet (common for encoders like Apple's `afconvert` that rely solely on
  // the edit list `elst` to specify track duration), we fall back to trimming
  // based on the overall container duration.
  //
  // This is a fallback because container duration (often in milliseconds or
  // movie timescale) can suffer from minor precision loss when converted back
  // to sample frames.
  //
  // We exclude raw AAC streams (ADTS) because they lack container headers and
  // their duration is only an estimate, which is not reliable for trimming.
  if (HasKnownDuration() &&
      glue_->container() !=
          container_names::MediaContainerName::kContainerAAC) {
    const base::TimeDelta raw_duration = ConvertFromTimeBase(
        {1, AV_TIME_BASE}, glue_->format_context()->duration);
    const int expected_total_frames =
        AudioTimestampHelper::TimeToFrames(raw_duration, sample_rate());
    const int max_remaining_frames =
        std::max(0, expected_total_frames - num_frames_emitted_);
    if (buffer->frame_count() > max_remaining_frames) {
      DVLOG(2) << "Shrinking AAC frame from " << buffer->frame_count() << " to "
               << max_remaining_frames << " based on container duration.";
      buffer->TrimEnd(buffer->frame_count() - max_remaining_frames);
    }
  }
}

void AudioFileReader::OnOutput(scoped_refptr<AudioBuffer> buffer) {
  if (on_output_error_) {
    return;
  }

  // Ensure that there are no unsupported midstream configuration changes.
  // We allow channel layout changes as long as the channel count remains the
  // same, to handle cases where FFmpeg refines the layout during decoding.
  if (buffer->sample_rate() != config_->samples_per_second() ||
      buffer->channel_count() != config_->channels()) {
    DLOG(ERROR) << "Unsupported midstream configuration change! sample_rate="
                << buffer->sample_rate() << " (expected "
                << config_->samples_per_second()
                << "), channels=" << buffer->channel_count() << " (expected "
                << config_->channels() << "\")";

    // This is an unrecoverable error, so bail out.  We'll return
    // whatever we've decoded up to this point.
    on_output_error_ = true;
    return;
  }

  if (pending_output_buffer_) {
    FinalizeDecodedBuffer(std::move(pending_output_buffer_),
                          /*is_final_output=*/false);
  }

  pending_output_buffer_ = std::move(buffer);
}

base::TimeDelta AudioFileReader::GetDuration() const {
  const AVRational av_time_base = {1, AV_TIME_BASE};

  DCHECK_NE(glue_->format_context()->duration, AV_NOPTS_VALUE);
  base::CheckedNumeric<int64_t> estimated_duration_us =
      glue_->format_context()->duration;

  if (config_->codec() == AudioCodec::kAAC) {
    // For certain AAC-encoded files, FFMPEG's estimated frame count might not
    // be sufficient to capture the entire audio content that we want. This is
    // especially noticeable for short files (< 10ms) resulting in silence
    // throughout the decoded buffer. Thus we add the priming frames and the
    // remainder frames to the estimation.
    // (See: crbug.com/513178)
    estimated_duration_us += ceil(
        1000000.0 *
        static_cast<double>(kAACPrimingFrameCount + kAACRemainderFrameCount) /
        sample_rate());
  } else {
    // Add one microsecond to avoid rounding-down errors which can occur when
    // |duration| has been calculated from an exact number of sample-frames.
    // One microsecond is much less than the time of a single sample-frame
    // at any real-world sample-rate.
    estimated_duration_us += 1;
  }

  return ConvertFromTimeBase(av_time_base, estimated_duration_us.ValueOrDie());
}

int AudioFileReader::GetNumberOfFrames() const {
  return base::ClampCeil(GetDuration().InSecondsF() * sample_rate());
}

bool AudioFileReader::OpenDemuxerForTesting() {
  return OpenDemuxer();
}

bool AudioFileReader::ReadPacketForTesting(AVPacket* output_packet) {
  return ReadPacket(output_packet);
}

bool AudioFileReader::ReadPacket(AVPacket* output_packet) {
  while (av_read_frame(glue_->format_context(), output_packet) >= 0) {
    // Skip packets from other streams.
    if (output_packet->stream_index != *stream_index_) {
      av_packet_unref(output_packet);
      continue;
    }

    if (!IsMp3File()) {
      return true;
    }

    // FFmpeg may return garbage packets for MP3 stream containers, so we need
    // to drop these to avoid decoder errors. The ffmpeg team maintains that
    // this behavior isn't ideal, but have asked for a significant refactoring
    // of the AVParser infrastructure to fix this, which is overkill for now.
    // See http://crbug.com/794782.
    base::span<const uint8_t> packet_data = AVPacketData(*output_packet);

    // MP3 packets may be zero-padded according to ffmpeg, so trim until we
    // have the packet.
    const auto first_valid = std::ranges::find_if(packet_data, std::identity{});
    const size_t trim_count = std::distance(packet_data.begin(), first_valid);
    packet_data = packet_data.subspan(trim_count);

    if (packet_data.size() < MPEG1AudioStreamParser::kHeaderSize ||
        !MPEG1AudioStreamParser::ParseHeader(packet_data)) {
      av_packet_unref(output_packet);
      continue;
    }

    return true;
  }
  return false;
}

bool AudioFileReader::DecodePacket(const ScopedAVPacket& packet) {
  auto buffer = DecoderBuffer::CopyFrom(AVPacketData(*packet));

  buffer->set_timestamp(ComputePacketTimestamp(*packet));

  // Malformed files can make FFmpeg report packet durations that overflow to
  // kInfiniteDuration (or are negative). Treat those as zero, which is how
  // FFmpeg reports an unknown packet duration. Using zero instead of
  // kNoTimestamp keeps `last_packet_duration_` usable as the first packet
  // sentinel below and keeps AudioDiscardHelper's frame math non-negative.
  base::TimeDelta duration =
      ConvertStreamTimestamp(stream()->time_base, packet->duration);
  if (duration.is_negative() || duration == kInfiniteDuration) {
    duration = base::TimeDelta();
  }
  buffer->set_duration(duration);

  auto discard_padding = GetDiscardPaddingFromAVPacket(
      packet.get(), config_->samples_per_second());
  if (discard_padding) {
    // We only allow front discard padding on the first packet.
    if (last_packet_duration_ != kNoTimestamp &&
        discard_padding->first != kInfiniteDuration) {
      discard_padding->first = base::TimeDelta();
    }
    buffer->set_discard_padding(*discard_padding);
  }

  if (packet->flags & AV_PKT_FLAG_KEY) {
    buffer->set_is_key_frame(true);
  }

  last_packet_duration_ = buffer->duration();
  last_packet_timestamp_ = buffer->timestamp();

  std::optional<DecoderStatus> decode_status;
  decoder_->Decode(
      buffer,
      base::BindOnce([](std::optional<DecoderStatus>& decode_status,
                        DecoderStatus status) { decode_status = status; },
                     std::ref(decode_status)));
  return decode_status->is_ok();
}

base::TimeDelta AudioFileReader::ComputePacketTimestamp(
    const AVPacket& packet) {
  base::TimeDelta stream_timestamp =
      ConvertStreamTimestamp(stream()->time_base, packet.pts);
  if (stream_timestamp == kNoTimestamp ||
      stream_timestamp == kInfiniteDuration) {
    return last_packet_timestamp_;
  }

  const bool is_first_packet = last_packet_duration_ == kNoTimestamp;
  const bool is_webm =
      glue_->container() == container_names::MediaContainerName::kContainerWEBM;
  if (is_first_packet && is_webm && config_->codec_delay() > 0 &&
      stream_timestamp.is_negative()) {
    timestamp_offset_ = stream_timestamp;
  }

  stream_timestamp -= timestamp_offset_;
  if (stream_timestamp == kInfiniteDuration) {
    return last_packet_timestamp_;
  }

  return stream_timestamp;
}

bool AudioFileReader::IsMp3File() {
  return glue_->container() ==
         container_names::MediaContainerName::kContainerMP3;
}

const AVStream* AudioFileReader::stream() const {
  return AVFormatContextToSpan(glue_->format_context())[*stream_index_];
}

}  // namespace media
