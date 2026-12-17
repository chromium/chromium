// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/renderer/media/audio_decoder.h"

#include <stdint.h>

#include <algorithm>
#include <array>
#include <memory>
#include <vector>

#include "base/containers/span.h"
#include "base/numerics/byte_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "media/base/audio_codecs.h"
#include "media/base/decoder_buffer.h"
#include "media/base/limits.h"
#include "media/base/test_data_util.h"
#include "media/media_buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_audio_bus.h"

namespace content {

#if BUILDFLAG(ENABLE_FFMPEG)
namespace {

// Builds an in-memory 16-bit little-endian PCM WAV file.
// Writes `sample_fn(channel, frame)` for each sample.
template <typename SampleFn>
std::vector<char> CreateTestWav(uint32_t sample_rate,
                                uint16_t channels,
                                uint32_t num_frames,
                                SampleFn sample_fn) {
  constexpr uint16_t kBitsPerSample = 16;
  const uint16_t block_align = channels * (kBitsPerSample / 8);
  const uint32_t byte_rate = sample_rate * block_align;
  const uint32_t data_size = num_frames * block_align;
  const uint32_t riff_size = 36 + data_size;

  std::vector<uint8_t> wav;
  wav.reserve(44 + data_size);
  auto append_bytes = [&](base::span<const uint8_t> bytes) {
    wav.insert(wav.end(), bytes.begin(), bytes.end());
  };
  auto append_fourcc = [&](const char (&id)[5]) {
    append_bytes(base::as_byte_span(id).first<4>());
  };

  append_fourcc("RIFF");
  append_bytes(base::U32ToLittleEndian(riff_size));
  append_fourcc("WAVE");
  append_fourcc("fmt ");
  append_bytes(base::U32ToLittleEndian(16));
  append_bytes(base::U16ToLittleEndian(1));  // PCM
  append_bytes(base::U16ToLittleEndian(channels));
  append_bytes(base::U32ToLittleEndian(sample_rate));
  append_bytes(base::U32ToLittleEndian(byte_rate));
  append_bytes(base::U16ToLittleEndian(block_align));
  append_bytes(base::U16ToLittleEndian(kBitsPerSample));
  append_fourcc("data");
  append_bytes(base::U32ToLittleEndian(data_size));

  for (uint32_t frame = 0; frame < num_frames; ++frame) {
    for (uint16_t ch = 0; ch < channels; ++ch) {
      append_bytes(base::I16ToLittleEndian(sample_fn(ch, frame)));
    }
  }

  std::vector<char> result(wav.size());
  base::as_writable_byte_span(result).copy_from(wav);
  return result;
}

std::vector<char> CreateSilentTestWav(uint32_t sample_rate,
                                      uint16_t channels,
                                      uint32_t num_frames) {
  return CreateTestWav(sample_rate, channels, num_frames,
                       [](uint16_t, uint32_t) -> int16_t { return 0; });
}

constexpr float kPcmTolerance = 1e-4f;

}  // namespace

TEST(AudioDecoderTest, DecodesMonoWavAndRecordsMetrics) {
  base::HistogramTester histogram_tester;
  constexpr std::array<int16_t, 4> kPattern = {0, 16384, -16384, 8192};
  constexpr std::array<float, 4> kExpected = {0.0f, 0.5f, -0.5f, 0.25f};
  const std::vector<char> wav = CreateTestWav(
      /*sample_rate=*/44100, /*channels=*/1, /*num_frames=*/44100,
      [&](uint16_t, uint32_t frame) { return kPattern[frame % 4]; });

  std::unique_ptr<blink::WebAudioBus> bus = DecodeAudioFileData(wav);
  ASSERT_NE(bus, nullptr);
  EXPECT_EQ(bus->NumberOfChannels(), 1u);
  EXPECT_EQ(bus->length(), 44100u);
  EXPECT_EQ(bus->SampleRate(), 44100.0);

  base::span<float> channel = bus->ChannelData(0);
  ASSERT_EQ(channel.size(), 44100u);
  for (size_t i = 0; i < channel.size(); ++i) {
    ASSERT_NEAR(channel[i], kExpected[i % 4], kPcmTolerance) << "frame " << i;
  }

  histogram_tester.ExpectUniqueSample(
      "Media.ContentAudioDecoder.CreateReaderSuccess", true, 1);
  histogram_tester.ExpectUniqueSample("Media.ContentAudioDecoder.AudioCodec",
                                      media::AudioCodec::kPCM, 1);
  histogram_tester.ExpectUniqueTimeSample("Media.ContentAudioDecoder.Duration",
                                          base::Seconds(1), 1);
  if (base::TimeTicks::IsHighResolution()) {
    histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.DecodeSpeed",
                                      1);
  }
}

TEST(AudioDecoderTest, DecodesMultichannelWavAcrossMultiplePackets) {
  // 4 channels * 4096 frames * 2 bytes = 32 KiB, spanning multiple demuxer
  // packets so multi-packet channel accumulation is exercised.
  constexpr uint16_t kChannels = 4;
  constexpr uint32_t kNumFrames = 4096;
  constexpr std::array<int16_t, kChannels> kChannelBase = {16384, -16384, 8192,
                                                           -8192};
  auto expected_int16 = [&](uint16_t ch, uint32_t frame) -> int16_t {
    return (frame % 2 == 0) ? kChannelBase[ch]
                            : static_cast<int16_t>(kChannelBase[ch] / 2);
  };

  const std::vector<char> wav = CreateTestWav(
      /*sample_rate=*/48000, kChannels, kNumFrames, expected_int16);

  std::unique_ptr<blink::WebAudioBus> bus = DecodeAudioFileData(wav);
  ASSERT_NE(bus, nullptr);
  EXPECT_EQ(bus->NumberOfChannels(), kChannels);
  EXPECT_EQ(bus->length(), kNumFrames);
  EXPECT_EQ(bus->SampleRate(), 48000.0);

  for (uint16_t ch = 0; ch < kChannels; ++ch) {
    base::span<float> samples = bus->ChannelData(ch);
    ASSERT_EQ(samples.size(), kNumFrames);
    for (uint32_t frame = 0; frame < kNumFrames; ++frame) {
      const float expected =
          static_cast<float>(expected_int16(ch, frame)) / 32768.0f;
      ASSERT_NEAR(samples[frame], expected, kPcmTolerance)
          << "ch " << ch << " frame " << frame;
    }
  }
}

TEST(AudioDecoderTest, DecodesCompressedAudioFormats) {
  struct FormatCase {
    const char* filename;
    unsigned expected_channels;
    double expected_sample_rate;
    media::AudioCodec expected_codec;
  };
  std::vector<FormatCase> cases = {
      {"sfx.flac", 1u, 44100.0, media::AudioCodec::kFLAC},
      {"sfx.mp3", 1u, 44100.0, media::AudioCodec::kMP3},
      {"sfx.ogg", 1u, 44100.0, media::AudioCodec::kVorbis},
      {"bear-opus.ogg", 2u, 48000.0, media::AudioCodec::kOpus},
  };
#if BUILDFLAG(USE_PROPRIETARY_CODECS)
  cases.push_back({"sfx.m4a", 1u, 44100.0, media::AudioCodec::kAAC});
#endif

  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.filename);
    base::HistogramTester histogram_tester;
    scoped_refptr<media::DecoderBuffer> encoded =
        media::ReadTestDataFile(test_case.filename);
    ASSERT_NE(encoded, nullptr);

    std::unique_ptr<blink::WebAudioBus> bus =
        DecodeAudioFileData(base::as_chars(base::span(*encoded)));
    ASSERT_NE(bus, nullptr);
    EXPECT_EQ(bus->NumberOfChannels(), test_case.expected_channels);
    EXPECT_EQ(bus->SampleRate(), test_case.expected_sample_rate);
    EXPECT_GT(bus->length(), 0u);

    bool has_nonzero_sample = false;
    for (unsigned ch = 0; ch < bus->NumberOfChannels(); ++ch) {
      base::span<float> samples = bus->ChannelData(ch);
      EXPECT_EQ(samples.size(), bus->length());
      if (std::ranges::any_of(samples, [](float s) { return s != 0.0f; })) {
        has_nonzero_sample = true;
      }
    }
    EXPECT_TRUE(has_nonzero_sample);

    histogram_tester.ExpectUniqueSample(
        "Media.ContentAudioDecoder.CreateReaderSuccess", true, 1);
    histogram_tester.ExpectUniqueSample("Media.ContentAudioDecoder.AudioCodec",
                                        test_case.expected_codec, 1);
    histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.Duration", 1);
    if (base::TimeTicks::IsHighResolution()) {
      histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.DecodeSpeed",
                                        1);
    }
  }
}

TEST(AudioDecoderTest, EmptyInputReturnsNull) {
  base::HistogramTester histogram_tester;

  EXPECT_EQ(DecodeAudioFileData({}), nullptr);

  histogram_tester.ExpectUniqueSample(
      "Media.ContentAudioDecoder.CreateReaderSuccess", false, 1);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.AudioCodec", 0);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.Duration", 0);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.DecodeSpeed", 0);
}

TEST(AudioDecoderTest, InvalidInputReturnsNull) {
  base::HistogramTester histogram_tester;
  constexpr std::array<char, 16> kInvalidData = {'n', 'o', 't', 'a', 'u', 'd',
                                                 'i', 'o', '0', '1', '2', '3',
                                                 '4', '5', '6', '7'};

  EXPECT_EQ(DecodeAudioFileData(kInvalidData), nullptr);

  histogram_tester.ExpectUniqueSample(
      "Media.ContentAudioDecoder.CreateReaderSuccess", false, 1);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.AudioCodec", 0);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.Duration", 0);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.DecodeSpeed", 0);
}

TEST(AudioDecoderTest, VideoOnlyContainerReturnsNull) {
  base::HistogramTester histogram_tester;
  scoped_refptr<media::DecoderBuffer> encoded =
      media::ReadTestDataFile("bear-320x240-video-only.webm");
  ASSERT_NE(encoded, nullptr);

  EXPECT_EQ(DecodeAudioFileData(base::as_chars(base::span(*encoded))), nullptr);

  histogram_tester.ExpectUniqueSample(
      "Media.ContentAudioDecoder.CreateReaderSuccess", false, 1);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.AudioCodec", 0);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.Duration", 0);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.DecodeSpeed", 0);
}

TEST(AudioDecoderTest, ZeroFrameWavReturnsNull) {
  base::HistogramTester histogram_tester;
  const std::vector<char> wav = CreateSilentTestWav(
      /*sample_rate=*/44100, /*channels=*/1, /*num_frames=*/0);

  EXPECT_EQ(DecodeAudioFileData(wav), nullptr);

  histogram_tester.ExpectUniqueSample(
      "Media.ContentAudioDecoder.CreateReaderSuccess", true, 1);
  histogram_tester.ExpectUniqueSample("Media.ContentAudioDecoder.AudioCodec",
                                      media::AudioCodec::kPCM, 1);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.Duration", 0);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.DecodeSpeed", 0);
}

TEST(AudioDecoderTest, TruncatedWavDecodesAvailableFrames) {
  base::HistogramTester histogram_tester;
  constexpr uint16_t kChannels = 2;
  constexpr uint32_t kDeclaredFrames = 2048;
  constexpr uint32_t kAvailableFrames = 128;
  std::vector<char> wav = CreateTestWav(
      /*sample_rate=*/48000, kChannels, kDeclaredFrames,
      [](uint16_t ch, uint32_t) -> int16_t {
        return ch == 0 ? 16384 : -16384;
      });
  // Truncate after the 44-byte WAV header plus `kAvailableFrames` stereo
  // 16-bit frames.
  wav.resize(44 + kAvailableFrames * kChannels * sizeof(int16_t));

  std::unique_ptr<blink::WebAudioBus> bus = DecodeAudioFileData(wav);
  ASSERT_NE(bus, nullptr);
  EXPECT_EQ(bus->NumberOfChannels(), kChannels);
  EXPECT_EQ(bus->SampleRate(), 48000.0);
  EXPECT_EQ(bus->length(), kAvailableFrames);
  EXPECT_NEAR(bus->ChannelData(0)[0], 0.5f, kPcmTolerance);
  EXPECT_NEAR(bus->ChannelData(0)[kAvailableFrames - 1], 0.5f, kPcmTolerance);
  EXPECT_NEAR(bus->ChannelData(1)[0], -0.5f, kPcmTolerance);
  EXPECT_NEAR(bus->ChannelData(1)[kAvailableFrames - 1], -0.5f, kPcmTolerance);

  histogram_tester.ExpectUniqueSample(
      "Media.ContentAudioDecoder.CreateReaderSuccess", true, 1);
  histogram_tester.ExpectUniqueSample("Media.ContentAudioDecoder.AudioCodec",
                                      media::AudioCodec::kPCM, 1);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.Duration", 1);
}

TEST(AudioDecoderTest, RejectsOutOfRangeSampleRateAndChannels) {
  struct InvalidCase {
    const char* name;
    uint32_t sample_rate;
    uint16_t channels;
  };
  constexpr std::array<InvalidCase, 3> kCases = {{
      {"below_min_sample_rate",
       static_cast<uint32_t>(media::limits::kMinSampleRate - 1), 1},
      {"above_max_sample_rate",
       static_cast<uint32_t>(media::limits::kMaxSampleRate + 1), 1},
      {"above_max_channels", 48000,
       static_cast<uint16_t>(media::limits::kMaxChannels + 1)},
  }};

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    base::HistogramTester histogram_tester;
    const std::vector<char> wav = CreateSilentTestWav(
        test_case.sample_rate, test_case.channels, /*num_frames=*/64);

    EXPECT_EQ(DecodeAudioFileData(wav), nullptr);
    histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.AudioCodec",
                                      0);
    histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.Duration", 0);
    histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.DecodeSpeed",
                                      0);
  }
}

TEST(AudioDecoderTest, AcceptsBoundarySampleRates) {
  for (uint32_t sample_rate :
       {static_cast<uint32_t>(media::limits::kMinSampleRate),
        static_cast<uint32_t>(media::limits::kMaxSampleRate)}) {
    SCOPED_TRACE(sample_rate);
    const std::vector<char> wav =
        CreateSilentTestWav(sample_rate, /*channels=*/1, /*num_frames=*/128);

    std::unique_ptr<blink::WebAudioBus> bus = DecodeAudioFileData(wav);
    ASSERT_NE(bus, nullptr);
    EXPECT_EQ(bus->NumberOfChannels(), 1u);
    EXPECT_EQ(bus->length(), 128u);
    EXPECT_EQ(bus->SampleRate(), static_cast<double>(sample_rate));
  }
}
#else
TEST(AudioDecoderTest, ReturnsNullWithoutFfmpeg) {
  base::HistogramTester histogram_tester;
  EXPECT_EQ(DecodeAudioFileData({}), nullptr);
  histogram_tester.ExpectTotalCount(
      "Media.ContentAudioDecoder.CreateReaderSuccess", 0);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.AudioCodec", 0);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.Duration", 0);
  histogram_tester.ExpectTotalCount("Media.ContentAudioDecoder.DecodeSpeed", 0);
}
#endif  // BUILDFLAG(ENABLE_FFMPEG)

}  // namespace content
