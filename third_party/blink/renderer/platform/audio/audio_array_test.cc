// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/audio/audio_array.h"

#include <algorithm>
#include <array>
#include <limits>
#include <string>

#include "base/containers/span.h"
#include "base/memory/aligned_memory.h"
#include "base/strings/string_view_util.h"
#include "base/test/gtest_util.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/web_audio_bus.h"
#include "third_party/blink/renderer/platform/audio/audio_bus.h"
#include "third_party/blink/renderer/platform/audio/audio_utilities.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"

namespace blink {

TEST(AudioArrayTest, HandleOOM) {
  AudioArray<float> array;
  // Requesting an extremely large amount of memory to trigger OOM.
  // With the fix, TryAllocate should return false instead of crashing.
  // Use a value that is large but doesn't truncate to 0 on 32-bit systems.
  bool success = array.TryAllocate(std::numeric_limits<size_t>::max());
  EXPECT_FALSE(success);
}

TEST(AudioArrayTest, AlignmentAndFunctionality) {
  constexpr size_t kSize = 128;
  AudioFloatArray array(kSize);

  // Verify allocation success.
  EXPECT_NE(array.Data(), nullptr);
  EXPECT_EQ(array.size(), kSize);

  // Verify alignment (16B or 32B depending on architecture).
#if defined(ARCH_CPU_X86_FAMILY)
  EXPECT_TRUE(base::IsAligned(array.Data(), 32));
#else
  EXPECT_TRUE(base::IsAligned(array.Data(), 16));
#endif

  // Verify zero-initialization (BufferTryZeroedMalloc requirement).
  for (uint32_t i = 0; i < array.size(); ++i) {
    EXPECT_EQ(array[i], 0.0f);
  }

  // Verify write/read functionality.
  array[0] = 1.0f;
  array[kSize - 1] = 2.0f;
  EXPECT_EQ(array[0], 1.0f);
  EXPECT_EQ(array[kSize - 1], 2.0f);
}

TEST(AudioArrayTest, ZeroSizeAllocation) {
  AudioArray<float> array;
  // Should return true and result in a size of 0.
  EXPECT_TRUE(array.TryAllocate(0));
  EXPECT_EQ(array.size(), 0u);
  EXPECT_EQ(array.Data(), nullptr);
}

TEST(AudioBusTest, HandleOOM) {
  // Requesting a large amount of memory to trigger OOM in one of the channels.
  // TryCreate should return nullptr instead of crashing.
  scoped_refptr<AudioBus> bus = AudioBus::TryCreate(2, 1ULL << 31);
  EXPECT_EQ(bus, nullptr);
}

TEST(AudioBusTest, TryCreateTooManyChannels) {
  scoped_refptr<AudioBus> bus = AudioBus::TryCreate(33, 128);
  EXPECT_EQ(bus, nullptr);
}

TEST(AudioBusDeathTest, CreateTooManyChannels) {
  EXPECT_CHECK_DEATH(AudioBus::Create(33, 128, /*allocate=*/true));
  EXPECT_CHECK_DEATH(AudioBus::Create(33, 128, /*allocate=*/false));
}

TEST(AudioBusTest, TryCreateBySampleRateConvertingInvalidSampleRate) {
  scoped_refptr<AudioBus> bus = AudioBus::Create(1, 100);

  // Set an invalid sample rate (too low). This should fail with nullptr.
  bus->SetSampleRate(audio_utilities::MinAudioBufferSampleRate() - 1);
  EXPECT_EQ(
      AudioBus::TryCreateBySampleRateConverting(bus.get(), false, 48000),
      nullptr);

  // Set an invalid sample rate (too high). This should fail with nullptr.
  bus->SetSampleRate(audio_utilities::MaxAudioBufferSampleRate() + 1);
  EXPECT_EQ(
      AudioBus::TryCreateBySampleRateConverting(bus.get(), false, 48000),
      nullptr);

  // Set a valid source sample rate, and test invalid target sample rates.
  bus->SetSampleRate(44100);
  EXPECT_EQ(AudioBus::TryCreateBySampleRateConverting(bus.get(), false, 0),
            nullptr);
  EXPECT_EQ(AudioBus::TryCreateBySampleRateConverting(bus.get(), false, -44100),
            nullptr);
  EXPECT_EQ(
      AudioBus::TryCreateBySampleRateConverting(
          bus.get(), false, audio_utilities::MinAudioBufferSampleRate() - 1),
      nullptr);
  EXPECT_EQ(
      AudioBus::TryCreateBySampleRateConverting(
          bus.get(), false, audio_utilities::MaxAudioBufferSampleRate() + 1),
      nullptr);
  EXPECT_EQ(AudioBus::TryCreateBySampleRateConverting(
                bus.get(), false, std::numeric_limits<double>::quiet_NaN()),
            nullptr);
  EXPECT_EQ(AudioBus::TryCreateBySampleRateConverting(
                bus.get(), false, std::numeric_limits<double>::infinity()),
            nullptr);
  EXPECT_EQ(AudioBus::TryCreateBySampleRateConverting(
                bus.get(), false, -std::numeric_limits<double>::infinity()),
            nullptr);

  // Both source and target sample rates are valid.
  EXPECT_NE(AudioBus::TryCreateBySampleRateConverting(bus.get(), false, 48000),
            nullptr);
}

TEST(AudioBusTest, TryCreateBySampleRateConvertingMinimumLength) {
  scoped_refptr<AudioBus> empty = AudioBus::Create(2, 0);
  empty->SetSampleRate(48000);
  EXPECT_EQ(AudioBus::TryCreateBySampleRateConverting(empty.get(), true, 48000),
            nullptr);
  EXPECT_EQ(
      AudioBus::TryCreateBySampleRateConverting(empty.get(), false, 44100),
      nullptr);

  scoped_refptr<AudioBus> bus = AudioBus::Create(1, 1);
  bus->SetSampleRate(48000);

  scoped_refptr<AudioBus> silent =
      AudioBus::TryCreateBySampleRateConverting(bus.get(), false, 44100);
  ASSERT_NE(silent, nullptr);
  EXPECT_EQ(silent->length(), 1u);

  bus->Channel(0)->MutableSpan()[0] = 0.5f;
  scoped_refptr<AudioBus> resampled =
      AudioBus::TryCreateBySampleRateConverting(bus.get(), false, 44100);
  ASSERT_NE(resampled, nullptr);
  EXPECT_EQ(resampled->length(), 1u);

  bus->SetSampleRate(audio_utilities::MaxAudioBufferSampleRate());
  resampled = AudioBus::TryCreateBySampleRateConverting(
      bus.get(), false, audio_utilities::MinAudioBufferSampleRate());
  ASSERT_NE(resampled, nullptr);
  EXPECT_EQ(resampled->length(), 1u);
}

namespace {

class FakeAudioDecodePlatform : public TestingPlatformSupport {
 public:
  std::unique_ptr<WebAudioBus> DecodeAudioFileData(
      base::span<const char> audio_file_data) override {
    if (audio_file_data.empty()) {
      return nullptr;
    }
    auto web_bus = std::make_unique<WebAudioBus>();
    constexpr unsigned kChannels = 2;
    constexpr size_t kFrames = 128;
    constexpr double kNativeSampleRate = 44100.0;
    CHECK(web_bus->TryInitialize(kChannels, kFrames, kNativeSampleRate));
    std::ranges::fill(web_bus->ChannelData(0), 0.25f);
    std::ranges::fill(web_bus->ChannelData(1), 0.75f);
    return web_bus;
  }
};

class FakeWavResourcePlatform : public TestingPlatformSupport {
 public:
  static constexpr int kValidWavResourceId = 1;
  static constexpr int kInvalidWavResourceId = 2;
  static constexpr int kHeaderOnlyWavResourceId = 3;

  std::string GetDataResourceString(int resource_id) override {
    // 2-frame, 16-bit, stereo, 44.1 kHz PCM WAV with constant samples:
    // L = 8192 (~0.25f), R = 24576 (~0.75f).
    static constexpr std::array<uint8_t, 52> kValidWav = {
        'R',  'I',  'F',  'F',  0x2c, 0x00, 0x00, 0x00, 'W',  'A',  'V',
        'E',  'f',  'm',  't',  ' ',  0x10, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x02, 0x00, 0x44, 0xac, 0x00, 0x00, 0x10, 0xb1, 0x02, 0x00, 0x04,
        0x00, 0x10, 0x00, 'd',  'a',  't',  'a',  0x08, 0x00, 0x00, 0x00,
        0x00, 0x20, 0x00, 0x60, 0x00, 0x20, 0x00, 0x60};
    if (resource_id == kValidWavResourceId) {
      return std::string(base::as_string_view(kValidWav));
    }
    if (resource_id == kHeaderOnlyWavResourceId) {
      // RIFF + fmt chunk only (no data chunk -> WavAudioHandler::Create()
      // succeeds with total_frames() == 0).
      return std::string(
          base::as_string_view(base::span(kValidWav).first<36>()));
    }
    if (resource_id == kInvalidWavResourceId) {
      return std::string("not-a-wav");
    }
    return std::string();
  }

  std::unique_ptr<WebAudioBus> DecodeAudioFileData(
      base::span<const char> audio_file_data) override {
    ADD_FAILURE() << "GetDataResource should decode WAV via WavAudioHandler";
    return nullptr;
  }
};

}  // namespace

TEST(AudioBusTest, GetDataResourceDecodesWav) {
  ScopedTestingPlatformSupport<FakeWavResourcePlatform> platform;
  scoped_refptr<AudioBus> bus = AudioBus::GetDataResource(
      FakeWavResourcePlatform::kValidWavResourceId, 44100.0f);
  ASSERT_NE(bus, nullptr);
  EXPECT_FALSE(bus->IsSilent());
  EXPECT_EQ(bus->SampleRate(), 44100.0f);
  EXPECT_EQ(bus->NumberOfChannels(), 2u);
  EXPECT_EQ(bus->length(), 2u);
  for (size_t i = 0; i < bus->length(); ++i) {
    EXPECT_FLOAT_EQ(bus->Channel(0)->Span()[i], 8192.0f / 32767.0f);
    EXPECT_FLOAT_EQ(bus->Channel(1)->Span()[i], 24576.0f / 32767.0f);
  }

  scoped_refptr<AudioBus> resampled = AudioBus::GetDataResource(
      FakeWavResourcePlatform::kValidWavResourceId, 48000.0f);
  ASSERT_NE(resampled, nullptr);
  EXPECT_FALSE(resampled->IsSilent());
  EXPECT_EQ(resampled->SampleRate(), 48000.0f);
  EXPECT_EQ(resampled->NumberOfChannels(), 2u);
  EXPECT_GT(resampled->length(), 0u);
}

TEST(AudioBusTest, GetDataResourceInvalidWavReturnsNull) {
  ScopedTestingPlatformSupport<FakeWavResourcePlatform> platform;
  EXPECT_EQ(AudioBus::GetDataResource(
                FakeWavResourcePlatform::kInvalidWavResourceId, 44100.0f),
            nullptr);
  EXPECT_EQ(AudioBus::GetDataResource(
                FakeWavResourcePlatform::kHeaderOnlyWavResourceId, 44100.0f),
            nullptr);
  EXPECT_EQ(AudioBus::GetDataResource(
                FakeWavResourcePlatform::kValidWavResourceId, -44100.0f),
            nullptr);
}

TEST(AudioBusTest, CreateBusFromInMemoryAudioFileNativeSampleRate) {
  ScopedTestingPlatformSupport<FakeAudioDecodePlatform> platform;
  constexpr auto kFakeData = std::to_array<uint8_t>({1, 2, 3, 4});
  scoped_refptr<AudioBus> bus = AudioBus::CreateBusFromInMemoryAudioFile(
      kFakeData, /*mix_to_mono=*/false, /*sample_rate=*/0.0f);
  ASSERT_NE(bus, nullptr);
  EXPECT_EQ(bus->SampleRate(), 44100.0f);
  EXPECT_EQ(bus->NumberOfChannels(), 2u);
  EXPECT_EQ(bus->length(), 128u);
  EXPECT_FLOAT_EQ(bus->Channel(0)->Span()[0], 0.25f);
  EXPECT_FLOAT_EQ(bus->Channel(1)->Span()[0], 0.75f);
}

TEST(AudioBusTest, CreateBusFromInMemoryAudioFileNativeSampleRateMixToMono) {
  ScopedTestingPlatformSupport<FakeAudioDecodePlatform> platform;
  constexpr auto kFakeData = std::to_array<uint8_t>({1, 2, 3, 4});
  scoped_refptr<AudioBus> bus = AudioBus::CreateBusFromInMemoryAudioFile(
      kFakeData, /*mix_to_mono=*/true, /*sample_rate=*/0.0f);
  ASSERT_NE(bus, nullptr);
  EXPECT_EQ(bus->SampleRate(), 44100.0f);
  EXPECT_EQ(bus->NumberOfChannels(), 1u);
  EXPECT_EQ(bus->length(), 128u);
  EXPECT_FLOAT_EQ(bus->Channel(0)->Span()[0], 0.5f);
}

TEST(AudioBusTest,
     CreateBusFromInMemoryAudioFileNegativeSampleRateReturnsNull) {
  ScopedTestingPlatformSupport<FakeAudioDecodePlatform> platform;
  constexpr auto kFakeData = std::to_array<uint8_t>({1, 2, 3, 4});
  scoped_refptr<AudioBus> bus = AudioBus::CreateBusFromInMemoryAudioFile(
      kFakeData, /*mix_to_mono=*/false, /*sample_rate=*/-44100.0f);
  EXPECT_EQ(bus, nullptr);
}

}  // namespace blink
