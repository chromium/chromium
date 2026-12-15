// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/mac/audio_toolbox_audio_encoder.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "media/audio/simple_sources.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_encoder.h"
#include "media/media_buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(ENABLE_FFMPEG_AUDIO_DECODERS)
#include "base/functional/callback_helpers.h"
#include "base/task/sequenced_task_runner.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_decoder.h"
#include "media/base/audio_timestamp_helper.h"
#include "media/base/channel_layout.h"
#include "media/base/decoder_buffer.h"
#include "media/base/decoder_status.h"
#include "media/base/mock_media_log.h"
#include "media/filters/ffmpeg_audio_decoder.h"
#endif

namespace media {

namespace {

constexpr int kAacFramesPerBuffer = 1024;

}  // namespace

// Regression test for crbug.com/596906688: AudioConverter may retain pointers
// into the input buffer across AudioConverterFillComplexBuffer() calls until
// ProvideInputCallback() is invoked again. At low bitrates on mono AAC-LC,
// AudioToolbox leaves an unconsumed tail in each 1024-frame input buffer and
// reads it on the next encode or flush call. Encoding >0.5s of audio in a
// single Encode() call overflows ConvertingAudioFifo's output pool so
// PopOutput() destroys buses immediately after DoEncode(), triggering a
// heap-use-after-free under ASAN unless AudioToolbox points into an
// encoder-owned staging buffer.
TEST(AudioToolboxAudioEncoderTest, LargeInputAtLowBitrate) {
  base::test::TaskEnvironment task_environment;
  AudioToolboxAudioEncoder encoder;

  AudioEncoder::Options options;
  options.codec = AudioCodec::kAAC;
  options.channels = 1;
  options.sample_rate = 48000;
  options.bitrate = 32000;

  int output_count = 0;
  base::test::TestFuture<EncoderStatus> status_future;
  encoder.Initialize(options,
                     base::BindLambdaForTesting(
                         [&](EncodedAudioBuffer output,
                             std::optional<AudioEncoder::CodecDescription>) {
                           ++output_count;
                           EXPECT_FALSE(output.encoded_data.empty());
                         }),
                     status_future.GetCallback());
  ASSERT_TRUE(status_future.Take().is_ok());

  // 2 seconds (96,000 frames) produces ~93 output buses from
  // ConvertingAudioFifo, exceeding its 0.5s output pool capacity so PopOutput()
  // frees buses immediately after each DoEncode() call.
  constexpr int kLargeInputFrames = 48000 * 2;
  SineWaveAudioSource audio_source(options.channels, /*freq=*/440,
                                   options.sample_rate);
  auto large_bus = AudioBus::Create(options.channels, kLargeInputFrames);
  audio_source.OnMoreData(base::TimeDelta(), base::TimeTicks(), {},
                          large_bus.get());

  encoder.Encode(std::move(large_bus), base::TimeTicks(),
                 status_future.GetCallback());
  EXPECT_TRUE(status_future.Take().is_ok());

  // Follow up with another Encode() and Flush() so AudioToolbox reads any
  // unconsumed tail across both Encode() and EOS Flush() boundaries.
  auto follow_up_bus = AudioBus::Create(options.channels, kAacFramesPerBuffer);
  audio_source.OnMoreData(base::TimeDelta(),
                          base::TimeTicks() + base::Seconds(2), {},
                          follow_up_bus.get());
  encoder.Encode(std::move(follow_up_bus), base::TimeTicks() + base::Seconds(2),
                 status_future.GetCallback());
  EXPECT_TRUE(status_future.Take().is_ok());

  encoder.Flush(status_future.GetCallback());
  EXPECT_TRUE(status_future.Take().is_ok());
  EXPECT_GT(output_count, kLargeInputFrames / kAacFramesPerBuffer);
}

#if BUILDFLAG(ENABLE_FFMPEG_AUDIO_DECODERS)
// Verifies that consecutive single-frame Encode() calls at low bitrate do not
// overwrite unconsumed input samples when ConvertingAudioFifo recycles its
// pooled output AudioBus before AudioConverter finishes reading it. This
// catches buffer-lifetime regressions even without ASAN.
TEST(AudioToolboxAudioEncoderTest, LowBitratePreservesInputAcrossPoolReuse) {
  base::test::TaskEnvironment task_environment;
  AudioToolboxAudioEncoder encoder;

  AudioEncoder::Options options;
  options.codec = AudioCodec::kAAC;
  options.channels = 1;
  options.sample_rate = 48000;
  options.bitrate = 32000;

  std::vector<EncodedAudioBuffer> encoded_buffers;
  AudioEncoder::CodecDescription codec_desc;
  base::test::TestFuture<EncoderStatus> status_future;
  encoder.Initialize(
      options,
      base::BindLambdaForTesting(
          [&](EncodedAudioBuffer output,
              std::optional<AudioEncoder::CodecDescription> desc) {
            if (desc) {
              codec_desc = std::move(*desc);
            }
            encoded_buffers.push_back(std::move(output));
          }),
      status_future.GetCallback());
  ASSERT_TRUE(status_future.Take().is_ok());

  SineWaveAudioSource audio_source(options.channels, /*freq=*/440,
                                   options.sample_rate);
  base::TimeTicks timestamp;
  const base::TimeDelta frame_duration = AudioTimestampHelper::FramesToTime(
      kAacFramesPerBuffer, options.sample_rate);

  auto encode_bus = [&](std::unique_ptr<AudioBus> bus) {
    encoder.Encode(std::move(bus), timestamp, status_future.GetCallback());
    EXPECT_TRUE(status_future.Take().is_ok());
    timestamp += frame_duration;
  };

  auto encode_silence = [&]() {
    auto bus = AudioBus::Create(options.channels, kAacFramesPerBuffer);
    bus->Zero();
    encode_bus(std::move(bus));
  };

  double input_energy = 0.0;
  auto encode_tone = [&]() {
    auto bus = AudioBus::Create(options.channels, kAacFramesPerBuffer);
    audio_source.OnMoreData(base::TimeDelta(), timestamp, {}, bus.get());
    bus->Scale(0.5f);
    for (float sample : bus->channel(0)) {
      input_energy += static_cast<double>(sample) * sample;
    }
    encode_bus(std::move(bus));
  };

  // Prime with silence, then alternate tone and silence buffers one AAC frame
  // at a time so ConvertingAudioFifo's LIFO output pool recycles and overwrites
  // each bus on the very next Encode() call.
  for (int i = 0; i < 4; ++i) {
    encode_silence();
  }
  for (int i = 0; i < 4; ++i) {
    encode_tone();
    encode_silence();
  }
  for (int i = 0; i < 4; ++i) {
    encode_silence();
  }

  encoder.Flush(status_future.GetCallback());
  ASSERT_TRUE(status_future.Take().is_ok());
  ASSERT_FALSE(encoded_buffers.empty());
  ASSERT_FALSE(codec_desc.empty());

  MockMediaLog media_log;
  FFmpegAudioDecoder decoder(base::SequencedTaskRunner::GetCurrentDefault(),
                             &media_log);
  AudioDecoderConfig config(AudioCodec::kAAC, SampleFormat::kSampleFormatS16,
                            ChannelLayoutConfig::Mono(), options.sample_rate,
                            codec_desc, EncryptionScheme::kUnencrypted);

  double decoded_energy = 0.0;
  base::test::TestFuture<DecoderStatus> decode_future;
  decoder.Initialize(
      config, /*cdm_context=*/nullptr, decode_future.GetCallback(),
      base::BindLambdaForTesting([&](scoped_refptr<AudioBuffer> decoded) {
        ASSERT_GT(decoded->frame_count(), 0);
        auto bus =
            AudioBus::Create(decoded->channel_count(), decoded->frame_count());
        decoded->ReadFrames(decoded->frame_count(), 0, 0, bus.get());
        for (float sample : bus->channel(0)) {
          decoded_energy += static_cast<double>(sample) * sample;
        }
      }),
      /*waiting_cb=*/base::DoNothing());
  ASSERT_TRUE(decode_future.Take().is_ok());

  for (auto& encoded : encoded_buffers) {
    auto decoder_buffer =
        DecoderBuffer::FromArray(std::move(encoded.encoded_data));
    decoder_buffer->set_timestamp(encoded.timestamp - base::TimeTicks());
    decoder.Decode(decoder_buffer, decode_future.GetCallback());
    EXPECT_EQ(decode_future.Take(), DecoderStatus::Codes::kOk);
  }
  decoder.Decode(DecoderBuffer::CreateEOSBuffer(), decode_future.GetCallback());
  EXPECT_EQ(decode_future.Take(), DecoderStatus::Codes::kOk);

  // Without a staging buffer, each subsequent silence buffer overwrites the
  // ~991 unconsumed samples of the preceding tone buffer, dropping ~97% of the
  // tone energy.
  EXPECT_GT(decoded_energy, input_energy * 0.5);
}
#endif  // BUILDFLAG(ENABLE_FFMPEG_AUDIO_DECODERS)

}  // namespace media
