// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/symphonia_audio_decoder.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/audio_hash.h"
#include "media/base/channel_layout.h"
#include "media/base/decoder_buffer.h"
#include "media/base/decoder_status.h"
#include "media/base/limits.h"
#include "media/base/media_util.h"
#include "media/base/sample_format.h"
#include "media/base/test_data_util.h"
#include "media/ffmpeg/ffmpeg_common.h"
#include "media/ffmpeg/scoped_av_packet.h"
#include "media/filters/audio_file_reader.h"
#include "media/filters/in_memory_url_protocol.h"
#include "media/media_buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(ENABLE_FFMPEG_AUDIO_DECODERS)
#include "media/filters/ffmpeg_audio_decoder.h"
#endif

namespace media {

TEST(SymphoniaAudioDecoderTest, ToSymphoniaPacketNullTimestamp) {
  auto buffer = base::MakeRefCounted<DecoderBuffer>(10);
  buffer->set_timestamp(base::Microseconds(100));
  SymphoniaPacket packet =
      SymphoniaAudioDecoder::ToSymphoniaPacketForTesting(*buffer, std::nullopt);
  EXPECT_EQ(packet.timestamp_us, 0u);
}

TEST(SymphoniaAudioDecoderTest, DecodeTruncatedBufferDoesNotFail) {
  base::test::TaskEnvironment task_environment;

  NullMediaLog media_log;
  auto decoder = std::make_unique<SymphoniaAudioDecoder>(
      task_environment.GetMainThreadTaskRunner(), &media_log);

  AudioDecoderConfig config(AudioCodec::kMP3, kSampleFormatF32,
                            ChannelLayoutConfig::Stereo(), 48000,
                            EmptyExtraData(), EncryptionScheme::kUnencrypted);

  base::test::TestFuture<DecoderStatus> init_future;
  base::test::TestFuture<scoped_refptr<AudioBuffer>> output_future;
  decoder->Initialize(config, nullptr, init_future.GetCallback(),
                      output_future.GetRepeatingCallback(), base::DoNothing());
  EXPECT_TRUE(init_future.Get().is_ok());

  // Send a truncated MP3 buffer with a valid syncword but incomplete frame.
  const uint8_t truncated_mp3_data[] = {0xFF, 0xFB, 0x90, 0x00, 0x01, 0x02};
  auto buffer = DecoderBuffer::CopyFrom(truncated_mp3_data);
  buffer->set_timestamp(base::Microseconds(0));

  base::test::TestFuture<DecoderStatus> decode_future;
  decoder->Decode(std::move(buffer), decode_future.GetCallback());
  EXPECT_TRUE(decode_future.Get().is_ok());
  EXPECT_FALSE(output_future.IsReady());

  // An EOS buffer sent after a dropped truncated buffer should also succeed.
  base::test::TestFuture<DecoderStatus> eos_future;
  decoder->Decode(DecoderBuffer::CreateEOSBuffer(), eos_future.GetCallback());
  EXPECT_TRUE(eos_future.Get().is_ok());
}

// FFmpegDemuxer reports kSampleFormatPlanarF32 for PCM codecs it has no
// decoder for. Fixed-width PCM codecs must still initialize.
TEST(SymphoniaAudioDecoderTest, FixedWidthPcmIgnoresSampleFormat) {
  base::test::TaskEnvironment task_environment;
  NullMediaLog media_log;
  struct {
    AudioCodec codec;
    size_t coded_bytes_per_sample;
  } const kCases[] = {
      {AudioCodec::kPCM_S16BE, 2},
      {AudioCodec::kPCM_S24BE, 3},
      {AudioCodec::kPCM_ALAW, 1},
      {AudioCodec::kPCM_MULAW, 1},
  };
  constexpr int kFrames = 160;
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(GetCodecName(test_case.codec));
    SymphoniaAudioDecoder decoder(task_environment.GetMainThreadTaskRunner(),
                                  &media_log);
    AudioDecoderConfig config(test_case.codec, kSampleFormatPlanarF32,
                              ChannelLayoutConfig::Mono(), 8000,
                              EmptyExtraData(), EncryptionScheme::kUnencrypted);
    base::test::TestFuture<DecoderStatus> init_future;
    base::test::TestFuture<scoped_refptr<AudioBuffer>> output_future;
    decoder.Initialize(config, nullptr, init_future.GetCallback(),
                       output_future.GetRepeatingCallback(), base::DoNothing());
    ASSERT_TRUE(init_future.Get().is_ok());

    std::vector<uint8_t> data(kFrames * test_case.coded_bytes_per_sample);
    auto buffer = DecoderBuffer::CopyFrom(data);
    buffer->set_timestamp(base::TimeDelta());
    buffer->set_duration(base::Milliseconds(20));
    base::test::TestFuture<DecoderStatus> decode_future;
    decoder.Decode(std::move(buffer), decode_future.GetCallback());
    EXPECT_TRUE(decode_future.Get().is_ok());
    EXPECT_EQ(kFrames, output_future.Take()->frame_count());
  }
}

TEST(SymphoniaAudioDecoderTest, BackToBackDecodeErrorsFail) {
  base::test::TaskEnvironment task_environment;
  base::HistogramTester histogram_tester;

  NullMediaLog media_log;
  auto decoder = std::make_unique<SymphoniaAudioDecoder>(
      task_environment.GetMainThreadTaskRunner(), &media_log);

  AudioDecoderConfig config(AudioCodec::kMP3, kSampleFormatF32,
                            ChannelLayoutConfig::Stereo(), 48000,
                            EmptyExtraData(), EncryptionScheme::kUnencrypted);

  base::test::TestFuture<DecoderStatus> init_future;
  decoder->Initialize(config, nullptr, init_future.GetCallback(),
                      base::DoNothing(), base::DoNothing());
  EXPECT_TRUE(init_future.Get().is_ok());

  const uint8_t truncated_mp3_data[] = {0xFF, 0xFB, 0x90, 0x00, 0x01, 0x02};

  // First truncated buffer should be dropped gracefully (Ok).
  {
    auto buffer = DecoderBuffer::CopyFrom(truncated_mp3_data);
    buffer->set_timestamp(base::Microseconds(0));
    base::test::TestFuture<DecoderStatus> decode_future;
    decoder->Decode(std::move(buffer), decode_future.GetCallback());
    EXPECT_TRUE(decode_future.Get().is_ok());
  }

  histogram_tester.ExpectUniqueSample(
      "Media.Audio.Symphonia.DecodeError.Dropped.MP3",
      SymphoniaDecodeStatus::DecodeError, 1);
  histogram_tester.ExpectTotalCount(
      "Media.Audio.Symphonia.DecodeError.Fatal.MP3", 0);

  // Second consecutive truncated buffer (back-to-back) must be treated as
  // fatal.
  {
    auto buffer = DecoderBuffer::CopyFrom(truncated_mp3_data);
    buffer->set_timestamp(base::Microseconds(1000));
    base::test::TestFuture<DecoderStatus> decode_future;
    decoder->Decode(std::move(buffer), decode_future.GetCallback());
    EXPECT_FALSE(decode_future.Get().is_ok());
  }

  histogram_tester.ExpectUniqueSample("Media.Audio.Symphonia.DecodeError",
                                      SymphoniaDecodeStatus::DecodeError, 2);
  histogram_tester.ExpectUniqueSample(
      "Media.Audio.Symphonia.DecodeError.Dropped.MP3",
      SymphoniaDecodeStatus::DecodeError, 1);
  histogram_tester.ExpectUniqueSample(
      "Media.Audio.Symphonia.DecodeError.Fatal.MP3",
      SymphoniaDecodeStatus::DecodeError, 1);
}

TEST(SymphoniaAudioDecoderTest, NonConsecutiveDecodeErrorsSucceed) {
  base::test::TaskEnvironment task_environment;
  base::HistogramTester histogram_tester;

  NullMediaLog media_log;
  auto decoder = std::make_unique<SymphoniaAudioDecoder>(
      task_environment.GetMainThreadTaskRunner(), &media_log);

  AudioDecoderConfig config(AudioCodec::kMP3, kSampleFormatF32,
                            ChannelLayoutConfig::Mono(), 48000,
                            EmptyExtraData(), EncryptionScheme::kUnencrypted);

  base::test::TestFuture<DecoderStatus> init_future;
  decoder->Initialize(config, nullptr, init_future.GetCallback(),
                      base::DoNothing(), base::DoNothing());
  ASSERT_TRUE(init_future.Get().is_ok());

  const uint8_t truncated_mp3_data[] = {0xFF, 0xFB, 0x90, 0x00, 0x01, 0x02};
  // Valid MP2 96kbps 48kHz Mono packet (288 bytes).
  std::vector<uint8_t> valid_packet(288, 0);
  valid_packet[0] = 0xFF;
  valid_packet[1] = 0xFD;
  valid_packet[2] = 0x64;
  valid_packet[3] = 0xD0;

  // First corrupt packet is dropped gracefully.
  {
    auto buffer = DecoderBuffer::CopyFrom(truncated_mp3_data);
    buffer->set_timestamp(base::Microseconds(0));
    base::test::TestFuture<DecoderStatus> decode_future;
    decoder->Decode(std::move(buffer), decode_future.GetCallback());
    EXPECT_TRUE(decode_future.Get().is_ok());
  }

  // Successful decode resets the consecutive error counter.
  {
    auto buffer = DecoderBuffer::CopyFrom(valid_packet);
    buffer->set_timestamp(base::Microseconds(1000));
    base::test::TestFuture<DecoderStatus> decode_future;
    decoder->Decode(std::move(buffer), decode_future.GetCallback());
    EXPECT_TRUE(decode_future.Get().is_ok());
  }

  // A second non-consecutive corrupt packet must also be dropped, not fatal.
  {
    auto buffer = DecoderBuffer::CopyFrom(truncated_mp3_data);
    buffer->set_timestamp(base::Microseconds(25000));
    base::test::TestFuture<DecoderStatus> decode_future;
    decoder->Decode(std::move(buffer), decode_future.GetCallback());
    EXPECT_TRUE(decode_future.Get().is_ok());
  }

  histogram_tester.ExpectUniqueSample(
      "Media.Audio.Symphonia.DecodeError.Dropped.MP3",
      SymphoniaDecodeStatus::DecodeError, 2);
  histogram_tester.ExpectTotalCount(
      "Media.Audio.Symphonia.DecodeError.Fatal.MP3", 0);
}

TEST(SymphoniaAudioDecoderTest, ReinitializeResetsConsecutiveErrorCount) {
  base::test::TaskEnvironment task_environment;
  base::HistogramTester histogram_tester;

  NullMediaLog media_log;
  auto decoder = std::make_unique<SymphoniaAudioDecoder>(
      task_environment.GetMainThreadTaskRunner(), &media_log);

  AudioDecoderConfig config(AudioCodec::kMP3, kSampleFormatF32,
                            ChannelLayoutConfig::Stereo(), 48000,
                            EmptyExtraData(), EncryptionScheme::kUnencrypted);

  {
    base::test::TestFuture<DecoderStatus> init_future;
    decoder->Initialize(config, nullptr, init_future.GetCallback(),
                        base::DoNothing(), base::DoNothing());
    ASSERT_TRUE(init_future.Get().is_ok());
  }

  const uint8_t truncated_mp3_data[] = {0xFF, 0xFB, 0x90, 0x00, 0x01, 0x02};
  {
    auto buffer = DecoderBuffer::CopyFrom(truncated_mp3_data);
    buffer->set_timestamp(base::Microseconds(0));
    base::test::TestFuture<DecoderStatus> decode_future;
    decoder->Decode(std::move(buffer), decode_future.GetCallback());
    EXPECT_TRUE(decode_future.Get().is_ok());
  }

  // Re-initialize without calling Reset().
  {
    base::test::TestFuture<DecoderStatus> init_future;
    decoder->Initialize(config, nullptr, init_future.GetCallback(),
                        base::DoNothing(), base::DoNothing());
    ASSERT_TRUE(init_future.Get().is_ok());
  }

  // A corrupt packet after re-initialization must be dropped, not fatal.
  {
    auto buffer = DecoderBuffer::CopyFrom(truncated_mp3_data);
    buffer->set_timestamp(base::Microseconds(1000));
    base::test::TestFuture<DecoderStatus> decode_future;
    decoder->Decode(std::move(buffer), decode_future.GetCallback());
    EXPECT_TRUE(decode_future.Get().is_ok());
  }

  histogram_tester.ExpectUniqueSample(
      "Media.Audio.Symphonia.DecodeError.Dropped.MP3",
      SymphoniaDecodeStatus::DecodeError, 2);
  histogram_tester.ExpectTotalCount(
      "Media.Audio.Symphonia.DecodeError.Fatal.MP3", 0);
}

TEST(SymphoniaAudioDecoderTest, RecordsDecodeErrorSplitByCodec) {
  base::test::TaskEnvironment task_environment;
  base::HistogramTester histogram_tester;

  NullMediaLog media_log;
  auto decoder = std::make_unique<SymphoniaAudioDecoder>(
      task_environment.GetMainThreadTaskRunner(), &media_log);

  // Valid 34-byte FLAC STREAMINFO: 4096 block size, 44.1 kHz, mono, 16-bit.
  std::vector<uint8_t> flac_streaminfo(34, 0);
  flac_streaminfo[0] = 0x10;
  flac_streaminfo[2] = 0x10;
  flac_streaminfo[10] = 0x0A;
  flac_streaminfo[11] = 0xC4;
  flac_streaminfo[12] = 0x40;
  flac_streaminfo[13] = 0xF0;

  AudioDecoderConfig config(AudioCodec::kFLAC, kSampleFormatS16,
                            ChannelLayoutConfig::Mono(), 44100, flac_streaminfo,
                            EncryptionScheme::kUnencrypted);

  base::test::TestFuture<DecoderStatus> init_future;
  decoder->Initialize(config, nullptr, init_future.GetCallback(),
                      base::DoNothing(), base::DoNothing());
  ASSERT_TRUE(init_future.Get().is_ok());

  const uint8_t corrupt_flac_frame[] = {0x00, 0x01, 0x02, 0x03};
  for (int i = 0; i < 2; ++i) {
    auto buffer = DecoderBuffer::CopyFrom(corrupt_flac_frame);
    buffer->set_timestamp(base::Milliseconds(i * 10));
    base::test::TestFuture<DecoderStatus> decode_future;
    decoder->Decode(std::move(buffer), decode_future.GetCallback());
    EXPECT_EQ(decode_future.Get().is_ok(), i == 0);
  }

  histogram_tester.ExpectUniqueSample(
      "Media.Audio.Symphonia.DecodeError.Dropped.FLAC",
      SymphoniaDecodeStatus::UnexpectedEndOfStream, 1);
  histogram_tester.ExpectUniqueSample(
      "Media.Audio.Symphonia.DecodeError.Fatal.FLAC",
      SymphoniaDecodeStatus::UnexpectedEndOfStream, 1);
  histogram_tester.ExpectTotalCount(
      "Media.Audio.Symphonia.DecodeError.Dropped.MP3", 0);
}

TEST(SymphoniaAudioDecoderTest, PlanarF32ZeroCopyAudioBusAlignment) {
  base::test::TaskEnvironment task_environment;

  NullMediaLog media_log;
  auto decoder = std::make_unique<SymphoniaAudioDecoder>(
      task_environment.GetMainThreadTaskRunner(), &media_log);

  AudioDecoderConfig config(AudioCodec::kPCM, kSampleFormatF32,
                            ChannelLayoutConfig::Stereo(), 48000,
                            EmptyExtraData(), EncryptionScheme::kUnencrypted);

  base::test::TestFuture<scoped_refptr<AudioBuffer>> output_future;
  base::test::TestFuture<DecoderStatus> init_future;
  decoder->Initialize(config, nullptr, init_future.GetCallback(),
                      output_future.GetRepeatingCallback(), base::DoNothing());
  EXPECT_TRUE(init_future.Get().is_ok());

  // 3 stereo frames of interleaved F32 PCM (3 frames * 4 bytes = 12 bytes per
  // plane, not 32-byte aligned).
  constexpr std::array<float, 6> kInputSamples = {0.1f,  -0.1f, 0.2f,
                                                  -0.2f, 0.3f,  -0.3f};
  auto buf = DecoderBuffer::CopyFrom(
      base::as_byte_span(base::allow_nonunique_obj, kInputSamples));
  buf->set_timestamp(base::TimeDelta());

  base::test::TestFuture<DecoderStatus> decode_future;
  decoder->Decode(std::move(buf), decode_future.GetCallback());
  EXPECT_TRUE(decode_future.Get().is_ok());

  scoped_refptr<AudioBuffer> decoded = output_future.Take();
  ASSERT_TRUE(decoded);
  EXPECT_EQ(decoded->sample_format(), kSampleFormatPlanarF32);
  EXPECT_EQ(decoded->frame_count(), 3);
  EXPECT_EQ(decoded->channel_count(), 2);

  // Verify that every channel plane pointer is 32-byte aligned despite the odd
  // frame count.
  for (int ch = 0; ch < decoded->channel_count(); ++ch) {
    EXPECT_TRUE(AudioBus::IsAligned(decoded->planar_channel_cast<float>(ch)));
  }

  // Verify that WrapOrCopyToAudioBus wraps zero-copy instead of falling back
  // to copying.
  std::unique_ptr<AudioBus> bus = AudioBuffer::WrapOrCopyToAudioBus(decoded);
  ASSERT_TRUE(bus);
  EXPECT_EQ(bus->channel(0).data(),
            decoded->planar_channel_cast<const float>(0).data());
  EXPECT_EQ(bus->channel(1).data(),
            decoded->planar_channel_cast<const float>(1).data());

  EXPECT_THAT(bus->channel(0), testing::ElementsAre(0.1f, 0.2f, 0.3f));
  EXPECT_THAT(bus->channel(1), testing::ElementsAre(-0.1f, -0.2f, -0.3f));
}

TEST(SymphoniaAudioDecoderTest, DecodeMp3WithBlockTypeMismatchSucceeds) {
  base::test::TaskEnvironment task_environment;

  scoped_refptr<DecoderBuffer> data = ReadTestDataFile("repro-minimal.mp3");
  InMemoryUrlProtocol protocol(*data, false);
  AudioFileReader reader(&protocol);
  ASSERT_TRUE(reader.OpenDemuxerForTesting());

  NullMediaLog media_log;
  auto decoder = std::make_unique<SymphoniaAudioDecoder>(
      task_environment.GetMainThreadTaskRunner(), &media_log);

  AudioDecoderConfig config(AudioCodec::kMP3, kSampleFormatF32,
                            ChannelLayoutConfig::Stereo(), 44100,
                            EmptyExtraData(), EncryptionScheme::kUnencrypted);

  base::test::TestFuture<DecoderStatus> init_future;
  size_t output_buffer_count = 0;
  decoder->Initialize(
      config, nullptr, init_future.GetCallback(),
      base::BindRepeating(
          [](size_t* count, scoped_refptr<AudioBuffer> buffer) { (*count)++; },
          &output_buffer_count),
      base::DoNothing());
  EXPECT_TRUE(init_future.Get().is_ok());

  auto packet = ScopedAVPacket::Allocate();
  while (reader.ReadPacketForTesting(packet.get())) {
    auto buffer = DecoderBuffer::CopyFrom(AVPacketData(*packet));
    buffer->set_timestamp(ConvertStreamTimestamp(
        reader.GetAVStreamForTesting()->time_base, packet->pts));
    buffer->set_duration(ConvertStreamTimestamp(
        reader.GetAVStreamForTesting()->time_base, packet->duration));
    if (packet->flags & AV_PKT_FLAG_KEY) {
      buffer->set_is_key_frame(true);
    }
    av_packet_unref(packet.get());

    base::test::TestFuture<DecoderStatus> decode_future;
    decoder->Decode(std::move(buffer), decode_future.GetCallback());
    EXPECT_TRUE(decode_future.Get().is_ok());
  }

  base::test::TestFuture<DecoderStatus> eos_future;
  decoder->Decode(DecoderBuffer::CreateEOSBuffer(), eos_future.GetCallback());
  EXPECT_TRUE(eos_future.Get().is_ok());
  EXPECT_GT(output_buffer_count, 0u);
}

namespace {

struct DecodedFlac {
  SampleFormat sample_format = kUnknownSampleFormat;
  int frames = 0;
  std::string hash;
};

// Decodes `filename` with SymphoniaAudioDecoder. If `sample_format` is set, it
// replaces the demuxer's sample format in the config.
DecodedFlac DecodeFlacFile(const char* filename,
                           std::optional<SampleFormat> sample_format) {
  base::test::TaskEnvironment task_environment;
  DecodedFlac result;

  scoped_refptr<DecoderBuffer> data = ReadTestDataFile(filename);
  InMemoryUrlProtocol protocol(*data, false);
  AudioFileReader reader(&protocol);
  EXPECT_TRUE(reader.OpenDemuxerForTesting());

  AudioDecoderConfig demuxer_config;
  EXPECT_TRUE(AVStreamToAudioDecoderConfig(reader.GetAVStreamForTesting(),
                                           &demuxer_config));
  EXPECT_EQ(AudioCodec::kFLAC, demuxer_config.codec());
  AudioDecoderConfig config(
      demuxer_config.codec(),
      sample_format.value_or(demuxer_config.sample_format()),
      demuxer_config.channel_layout_config(),
      demuxer_config.samples_per_second(), demuxer_config.extra_data(),
      EncryptionScheme::kUnencrypted);

  NullMediaLog media_log;
  SymphoniaAudioDecoder decoder(task_environment.GetMainThreadTaskRunner(),
                                &media_log);
  AudioHash hash;
  base::test::TestFuture<DecoderStatus> init_future;
  decoder.Initialize(
      config, nullptr, init_future.GetCallback(),
      base::BindLambdaForTesting([&](scoped_refptr<AudioBuffer> buffer) {
        if (result.sample_format == kUnknownSampleFormat) {
          result.sample_format = buffer->sample_format();
        }
        auto bus =
            AudioBus::Create(buffer->channel_count(), buffer->frame_count());
        buffer->ReadFrames(buffer->frame_count(), 0, 0, bus.get());
        hash.Update(bus.get(), bus->frames());
        result.frames += buffer->frame_count();
      }),
      base::DoNothing());
  EXPECT_TRUE(init_future.Get().is_ok());

  auto packet = ScopedAVPacket::Allocate();
  while (reader.ReadPacketForTesting(packet.get())) {
    auto buffer = DecoderBuffer::CopyFrom(AVPacketData(*packet));
    buffer->set_timestamp(ConvertStreamTimestamp(
        reader.GetAVStreamForTesting()->time_base, packet->pts));
    av_packet_unref(packet.get());

    base::test::TestFuture<DecoderStatus> decode_future;
    decoder.Decode(std::move(buffer), decode_future.GetCallback());
    EXPECT_TRUE(decode_future.Get().is_ok());
  }
  base::test::TestFuture<DecoderStatus> eos_future;
  decoder.Decode(DecoderBuffer::CreateEOSBuffer(), eos_future.GetCallback());
  EXPECT_TRUE(eos_future.Get().is_ok());

  result.hash = hash.ToString();
  return result;
}

}  // namespace

// WebCodecs can't know a FLAC stream's bit depth, so it always configures
// planar float. The decoder should take the output width from STREAMINFO and
// produce the same audio as with the demuxer's sample format.
TEST(SymphoniaAudioDecoderTest, FlacIgnoresConfigSampleFormat) {
  struct {
    const char* filename;
    SampleFormat expected_sample_format;
  } const kTestCases[] = {
      {"bear.flac", kSampleFormatS16},  // 16-bit.
      {"sfx.flac", kSampleFormatS32},   // 24-bit.
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.filename);
    const DecodedFlac expected =
        DecodeFlacFile(test_case.filename, std::nullopt);
    const DecodedFlac webcodecs =
        DecodeFlacFile(test_case.filename, kSampleFormatPlanarF32);

    EXPECT_EQ(test_case.expected_sample_format, expected.sample_format);
    EXPECT_EQ(test_case.expected_sample_format, webcodecs.sample_format);
    EXPECT_GT(expected.frames, 0);
    EXPECT_EQ(expected.frames, webcodecs.frames);
    EXPECT_EQ(expected.hash, webcodecs.hash);
  }
}

TEST(SymphoniaAudioDecoderTest, MidstreamSampleRateAndChannelChange) {
  base::test::TaskEnvironment task_environment;

  NullMediaLog media_log;
  auto decoder = std::make_unique<SymphoniaAudioDecoder>(
      task_environment.GetMainThreadTaskRunner(), &media_log);

  AudioDecoderConfig config(AudioCodec::kMP3, kSampleFormatF32,
                            ChannelLayoutConfig::Mono(), 48000,
                            EmptyExtraData(), EncryptionScheme::kUnencrypted);

  base::test::TestFuture<DecoderStatus> init_future;
  base::test::TestFuture<scoped_refptr<AudioBuffer>> output_future;
  decoder->Initialize(config, nullptr, init_future.GetCallback(),
                      output_future.GetRepeatingCallback(), base::DoNothing());
  EXPECT_TRUE(init_future.Get().is_ok());

  // Packet 1: MP2 96kbps 48kHz Mono (288 bytes).
  std::vector<uint8_t> mp2_mono_48k(288, 0);
  mp2_mono_48k[0] = 0xFF;
  mp2_mono_48k[1] = 0xFD;
  mp2_mono_48k[2] = 0x64;
  mp2_mono_48k[3] = 0xD0;
  auto buf1 = DecoderBuffer::CopyFrom(mp2_mono_48k);
  buf1->set_timestamp(base::Microseconds(0));

  base::test::TestFuture<DecoderStatus> decode_future1;
  decoder->Decode(std::move(buf1), decode_future1.GetCallback());
  EXPECT_TRUE(decode_future1.Get().is_ok());
  scoped_refptr<AudioBuffer> out1 = output_future.Take();
  ASSERT_TRUE(out1);
  EXPECT_EQ(out1->sample_rate(), 48000);
  EXPECT_EQ(out1->channel_count(), 1);
  EXPECT_EQ(out1->channel_layout(), CHANNEL_LAYOUT_MONO);

  // Packet 2: Midstream change to MP2 96kbps 44.1kHz Stereo (313 bytes).
  std::vector<uint8_t> mp2_stereo_44k1(313, 0);
  mp2_stereo_44k1[0] = 0xFF;
  mp2_stereo_44k1[1] = 0xFD;
  mp2_stereo_44k1[2] = 0x60;
  mp2_stereo_44k1[3] = 0x10;
  auto buf2 = DecoderBuffer::CopyFrom(mp2_stereo_44k1);
  buf2->set_timestamp(base::Microseconds(24000));

  base::test::TestFuture<DecoderStatus> decode_future2;
  decoder->Decode(std::move(buf2), decode_future2.GetCallback());
  EXPECT_TRUE(decode_future2.Get().is_ok());
  scoped_refptr<AudioBuffer> out2 = output_future.Take();
  ASSERT_TRUE(out2);
  EXPECT_EQ(out2->sample_rate(), 44100);
  EXPECT_EQ(out2->channel_count(), 2);
  EXPECT_EQ(out2->channel_layout(), CHANNEL_LAYOUT_STEREO);
}

TEST(SymphoniaAudioDecoderTest, RejectsInvalidDecodedParameters) {
  base::test::TaskEnvironment task_environment;

  NullMediaLog media_log;
  auto decoder = std::make_unique<SymphoniaAudioDecoder>(
      task_environment.GetMainThreadTaskRunner(), &media_log);

  AudioDecoderConfig config(AudioCodec::kMP3, kSampleFormatF32,
                            ChannelLayoutConfig::Stereo(), 48000,
                            EmptyExtraData(), EncryptionScheme::kUnencrypted);

  base::test::TestFuture<DecoderStatus> init_future;
  base::test::TestFuture<scoped_refptr<AudioBuffer>> output_future;
  decoder->Initialize(config, nullptr, init_future.GetCallback(),
                      output_future.GetRepeatingCallback(), base::DoNothing());
  EXPECT_TRUE(init_future.Get().is_ok());

  // Corrupted frame with invalid header.
  const uint8_t corrupted_data[] = {0xFF, 0x00, 0x00, 0x00, 0x00, 0x00};
  auto buf = DecoderBuffer::CopyFrom(corrupted_data);
  buf->set_timestamp(base::Microseconds(0));

  base::test::TestFuture<DecoderStatus> decode_future;
  decoder->Decode(std::move(buf), decode_future.GetCallback());
  // First corrupted buffer is dropped gracefully.
  EXPECT_TRUE(decode_future.Get().is_ok());
  EXPECT_FALSE(output_future.IsReady());
}

TEST(SymphoniaAudioDecoderTest, IsValidDecodedParametersValidation) {
  constexpr size_t kChannels = 2;
  constexpr uint32_t kSampleRate = 48000;
  constexpr size_t kNumFrames = 1024;
  constexpr SampleFormat kSampleFormat = SampleFormat::kSampleFormatF32;

  // Valid parameters.
  EXPECT_TRUE(SymphoniaAudioDecoder::IsValidDecodedParametersForTesting(
      kChannels, kSampleRate, kNumFrames, kSampleFormat));

  // Overflowing sample rates (> INT_MAX).
  EXPECT_FALSE(SymphoniaAudioDecoder::IsValidDecodedParametersForTesting(
      kChannels, 4294934084u, kNumFrames, kSampleFormat));
  EXPECT_FALSE(SymphoniaAudioDecoder::IsValidDecodedParametersForTesting(
      kChannels, UINT32_MAX, kNumFrames, kSampleFormat));

  // Sample rates outside [kMinSampleRate, kMaxSampleRate].
  EXPECT_FALSE(SymphoniaAudioDecoder::IsValidDecodedParametersForTesting(
      kChannels, 0, kNumFrames, kSampleFormat));
  EXPECT_FALSE(SymphoniaAudioDecoder::IsValidDecodedParametersForTesting(
      kChannels, static_cast<uint32_t>(limits::kMinSampleRate - 1), kNumFrames,
      kSampleFormat));
  EXPECT_FALSE(SymphoniaAudioDecoder::IsValidDecodedParametersForTesting(
      kChannels, static_cast<uint32_t>(limits::kMaxSampleRate + 1), kNumFrames,
      kSampleFormat));

  // Invalid channel counts.
  EXPECT_FALSE(SymphoniaAudioDecoder::IsValidDecodedParametersForTesting(
      0, kSampleRate, kNumFrames, kSampleFormat));
  EXPECT_FALSE(SymphoniaAudioDecoder::IsValidDecodedParametersForTesting(
      static_cast<size_t>(limits::kMaxChannels + 1), kSampleRate, kNumFrames,
      kSampleFormat));
  EXPECT_FALSE(SymphoniaAudioDecoder::IsValidDecodedParametersForTesting(
      SIZE_MAX, kSampleRate, kNumFrames, kSampleFormat));

  // Invalid num_frames.
  EXPECT_FALSE(SymphoniaAudioDecoder::IsValidDecodedParametersForTesting(
      kChannels, kSampleRate, 0, kSampleFormat));
  EXPECT_FALSE(SymphoniaAudioDecoder::IsValidDecodedParametersForTesting(
      kChannels, kSampleRate,
      static_cast<size_t>(limits::kMaxSamplesPerPacket + 1), kSampleFormat));
  EXPECT_FALSE(SymphoniaAudioDecoder::IsValidDecodedParametersForTesting(
      kChannels, kSampleRate, SIZE_MAX, kSampleFormat));

  // Unknown sample format.
  EXPECT_FALSE(SymphoniaAudioDecoder::IsValidDecodedParametersForTesting(
      kChannels, kSampleRate, kNumFrames, kUnknownSampleFormat));
}

#if BUILDFLAG(ENABLE_FFMPEG_AUDIO_DECODERS)
TEST(SymphoniaAudioDecoderTest, FFmpegAudioDecoderRejectsSymphoniaCodecs) {
  base::test::TaskEnvironment task_environment;
  NullMediaLog media_log;
  FFmpegAudioDecoder ffmpeg_decoder(task_environment.GetMainThreadTaskRunner(),
                                    &media_log);

  for (AudioCodec codec :
       {AudioCodec::kFLAC, AudioCodec::kMP3, AudioCodec::kPCM,
        AudioCodec::kPCM_S16BE, AudioCodec::kPCM_S24BE, AudioCodec::kPCM_ALAW,
        AudioCodec::kPCM_MULAW, AudioCodec::kVorbis}) {
    EXPECT_TRUE(SymphoniaAudioDecoder::IsCodecSupported(codec));
    AudioDecoderConfig config(codec, kSampleFormatS16,
                              ChannelLayoutConfig::Stereo(), 48000,
                              EmptyExtraData(), EncryptionScheme::kUnencrypted);
    base::test::TestFuture<DecoderStatus> init_future;
    ffmpeg_decoder.Initialize(config, nullptr, init_future.GetCallback(),
                              base::DoNothing(), base::DoNothing());
    EXPECT_EQ(init_future.Get().code(),
              DecoderStatus::Codes::kUnsupportedCodec);
  }

  AudioDecoderConfig opus_config(
      AudioCodec::kOpus, kSampleFormatF32, ChannelLayoutConfig::Stereo(), 48000,
      EmptyExtraData(), EncryptionScheme::kUnencrypted);
  base::test::TestFuture<DecoderStatus> opus_init_future;
  ffmpeg_decoder.Initialize(opus_config, nullptr,
                            opus_init_future.GetCallback(), base::DoNothing(),
                            base::DoNothing());
  EXPECT_EQ(opus_init_future.Get().code(),
            DecoderStatus::Codes::kUnsupportedCodec);
}
#endif  // BUILDFLAG(ENABLE_FFMPEG_AUDIO_DECODERS)

}  // namespace media
