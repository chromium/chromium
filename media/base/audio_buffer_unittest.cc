// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/audio_buffer.h"

#include <stdint.h>

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <type_traits>

#include "base/bits.h"
#include "base/compiler_specific.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/gtest_util.h"
#include "base/time/time.h"
#include "media/base/audio_bus.h"
#include "media/base/test_helpers.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {

namespace {

constexpr int kSampleRate = 4800;
constexpr ChannelLayout kStereoChannelLayout = CHANNEL_LAYOUT_STEREO;
constexpr size_t kStereoChannels = 2;

}  // namespace

enum class ValueType { kNormal, kFloat };
static void VerifyBusWithOffset(AudioBus* bus,
                                int offset,
                                int frames,
                                float start,
                                float start_offset,
                                float increment,
                                ValueType type = ValueType::kNormal) {
  for (int ch = 0; ch < bus->channels(); ++ch) {
    const float v = start_offset + start + ch * bus->frames() * increment;
    auto channel_data = bus->channel(ch);
    for (int i = offset; i < offset + frames; ++i) {
      float expected_value = v + i * increment;
      if (type == ValueType::kFloat)
        expected_value /= std::numeric_limits<uint16_t>::max();
      ASSERT_FLOAT_EQ(expected_value, channel_data[i])
          << "i=" << i << ", ch=" << ch;
    }
  }
}

class TestExternalMemory : public media::AudioBuffer::ExternalMemory {
 public:
  explicit TestExternalMemory(std::vector<uint8_t> contents)
      : contents_(std::move(contents)) {
    span_ = base::span(contents_);
  }

  ~TestExternalMemory() override { span_ = {}; }

 private:
  std::vector<uint8_t> contents_;
};

static_assert(!std::is_copy_constructible_v<AudioBuffer::ExternalMemory>);
static_assert(!std::is_copy_assignable_v<AudioBuffer::ExternalMemory>);
static_assert(!std::is_move_constructible_v<AudioBuffer::ExternalMemory>);
static_assert(!std::is_move_assignable_v<AudioBuffer::ExternalMemory>);
static_assert(!std::is_copy_constructible_v<
              AudioBufferMemoryPool::ExternalMemoryFromPool>);
static_assert(std::is_move_constructible_v<
              AudioBufferMemoryPool::ExternalMemoryFromPool>);

static std::vector<float*> WrapChannelsAsVector(AudioBus* bus) {
  std::vector<float*> channels(bus->channels());
  for (size_t ch = 0; ch < channels.size(); ++ch) {
    channels[ch] = bus->channel(ch).data();
  }

  return channels;
}

static void VerifyBus(AudioBus* bus,
                      int frames,
                      float start,
                      float increment,
                      ValueType type = ValueType::kNormal) {
  VerifyBusWithOffset(bus, 0, frames, start, 0, increment, type);
}

static void TrimRangeTest(SampleFormat sample_format) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_4_0;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = kSampleRate / 10;
  const base::TimeDelta timestamp = base::TimeDelta();
  const base::TimeDelta duration = base::Milliseconds(100);
  scoped_refptr<AudioBuffer> buffer = MakeAudioBuffer<float>(sample_format,
                                                             channel_layout,
                                                             channels,
                                                             kSampleRate,
                                                             0,
                                                             1,
                                                             frames,
                                                             timestamp);
  EXPECT_EQ(frames, buffer->frame_count());
  EXPECT_EQ(timestamp, buffer->timestamp());
  EXPECT_EQ(duration, buffer->duration());

  std::unique_ptr<AudioBus> bus = AudioBus::Create(channels, frames);

  // Verify all frames before trimming.
  buffer->ReadFrames(frames, 0, 0, bus.get());
  VerifyBus(bus.get(), frames, 0, 1, ValueType::kFloat);

  // Trim 10ms of frames from the middle of the buffer.
  int trim_start = frames / 2;
  const int trim_length = kSampleRate / 100;
  const base::TimeDelta trim_duration = base::Milliseconds(10);
  buffer->TrimRange(trim_start, trim_start + trim_length);
  EXPECT_EQ(frames - trim_length, buffer->frame_count());
  EXPECT_EQ(timestamp, buffer->timestamp());
  EXPECT_EQ(duration - trim_duration, buffer->duration());
  bus->Zero();
  buffer->ReadFrames(buffer->frame_count(), 0, 0, bus.get());
  VerifyBus(bus.get(), trim_start, 0, 1, ValueType::kFloat);
  VerifyBusWithOffset(bus.get(), trim_start, buffer->frame_count() - trim_start,
                      0, trim_length, 1, ValueType::kFloat);

  // Trim 10ms of frames from the start, which just adjusts the buffer's
  // internal start offset.
  buffer->TrimStart(trim_length);
  trim_start -= trim_length;
  EXPECT_EQ(frames - 2 * trim_length, buffer->frame_count());
  EXPECT_EQ(timestamp, buffer->timestamp());
  EXPECT_EQ(duration - 2 * trim_duration, buffer->duration());
  bus->Zero();
  buffer->ReadFrames(buffer->frame_count(), 0, 0, bus.get());
  VerifyBus(bus.get(), trim_start, trim_length, 1, ValueType::kFloat);
  VerifyBusWithOffset(bus.get(), trim_start, buffer->frame_count() - trim_start,
                      trim_length, trim_length, 1, ValueType::kFloat);

  // Trim 10ms of frames from the end, which just adjusts the buffer's frame
  // count.
  buffer->TrimEnd(trim_length);
  EXPECT_EQ(frames - 3 * trim_length, buffer->frame_count());
  EXPECT_EQ(timestamp, buffer->timestamp());
  EXPECT_EQ(duration - 3 * trim_duration, buffer->duration());
  bus->Zero();
  buffer->ReadFrames(buffer->frame_count(), 0, 0, bus.get());
  VerifyBus(bus.get(), trim_start, trim_length, 1, ValueType::kFloat);
  VerifyBusWithOffset(bus.get(), trim_start, buffer->frame_count() - trim_start,
                      trim_length, trim_length, 1, ValueType::kFloat);

  // Trim another 10ms from the inner portion of the buffer.
  buffer->TrimRange(trim_start, trim_start + trim_length);
  EXPECT_EQ(frames - 4 * trim_length, buffer->frame_count());
  EXPECT_EQ(timestamp, buffer->timestamp());
  EXPECT_EQ(duration - 4 * trim_duration, buffer->duration());
  bus->Zero();
  buffer->ReadFrames(buffer->frame_count(), 0, 0, bus.get());
  VerifyBus(bus.get(), trim_start, trim_length, 1, ValueType::kFloat);
  VerifyBusWithOffset(bus.get(), trim_start, buffer->frame_count() - trim_start,
                      trim_length, trim_length * 2, 1, ValueType::kFloat);

  // Trim off the end using TrimRange() to ensure end index is exclusive.
  buffer->TrimRange(buffer->frame_count() - trim_length, buffer->frame_count());
  EXPECT_EQ(frames - 5 * trim_length, buffer->frame_count());
  EXPECT_EQ(timestamp, buffer->timestamp());
  EXPECT_EQ(duration - 5 * trim_duration, buffer->duration());
  bus->Zero();
  buffer->ReadFrames(buffer->frame_count(), 0, 0, bus.get());
  VerifyBus(bus.get(), trim_start, trim_length, 1, ValueType::kFloat);
  VerifyBusWithOffset(bus.get(), trim_start, buffer->frame_count() - trim_start,
                      trim_length, trim_length * 2, 1, ValueType::kFloat);

  // Trim off the start using TrimRange() to ensure start index is inclusive.
  buffer->TrimRange(0, trim_length);
  trim_start -= trim_length;
  EXPECT_EQ(frames - 6 * trim_length, buffer->frame_count());
  EXPECT_EQ(timestamp, buffer->timestamp());
  EXPECT_EQ(duration - 6 * trim_duration, buffer->duration());
  bus->Zero();
  buffer->ReadFrames(buffer->frame_count(), 0, 0, bus.get());
  VerifyBus(bus.get(), trim_start, 2 * trim_length, 1, ValueType::kFloat);
  VerifyBusWithOffset(bus.get(), trim_start, buffer->frame_count() - trim_start,
                      trim_length * 2, trim_length * 2, 1, ValueType::kFloat);
}

TEST(AudioBufferTest, CopyFrom) {
  const ChannelLayout kChannelLayout = CHANNEL_LAYOUT_MONO;
  scoped_refptr<AudioBuffer> original_buffer = MakeAudioBuffer<uint8_t>(
      kSampleFormatU8, kChannelLayout,
      ChannelLayoutToChannelCount(kChannelLayout), kSampleRate, 1, 1,
      kSampleRate / 100, base::TimeDelta());
  const std::array<base::span<const uint8_t>, 1> channel_spans = {
      original_buffer->interleaved_data()};
  scoped_refptr<AudioBuffer> new_buffer = AudioBuffer::CopyFrom(
      kSampleFormatU8, original_buffer->channel_layout(),
      original_buffer->channel_count(), original_buffer->sample_rate(),
      original_buffer->frame_count(), channel_spans,
      original_buffer->timestamp());
  EXPECT_EQ(original_buffer->frame_count(), new_buffer->frame_count());
  EXPECT_EQ(original_buffer->timestamp(), new_buffer->timestamp());
  EXPECT_EQ(original_buffer->duration(), new_buffer->duration());
  EXPECT_EQ(original_buffer->sample_rate(), new_buffer->sample_rate());
  EXPECT_EQ(original_buffer->channel_count(), new_buffer->channel_count());
  EXPECT_EQ(original_buffer->channel_layout(), new_buffer->channel_layout());
  EXPECT_FALSE(original_buffer->end_of_stream());
}

TEST(AudioBufferTest, CopyFromSpanInterleaved) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr int kChannelCount = 2;
  constexpr int kFrameCount = 4;
  constexpr uint8_t kTestData[] = {0, 1, 2, 3, 4, 5, 6, 7};
  const base::TimeDelta kTimestamp = base::Microseconds(1337);
  const std::array<base::span<const uint8_t>, 1> data = {
      base::span<const uint8_t>(kTestData)};

  scoped_refptr<AudioBuffer> buffer =
      AudioBuffer::CopyFrom(kSampleFormatU8, kChannelLayout, kChannelCount,
                            kSampleRate, kFrameCount, data, kTimestamp);

  EXPECT_EQ(kChannelLayout, buffer->channel_layout());
  EXPECT_EQ(kChannelCount, buffer->channel_count());
  EXPECT_EQ(kSampleRate, buffer->sample_rate());
  EXPECT_EQ(kFrameCount, buffer->frame_count());
  EXPECT_EQ(kTimestamp, buffer->timestamp());
  EXPECT_EQ(sizeof(kTestData), buffer->data_size());
  EXPECT_FALSE(buffer->end_of_stream());

  EXPECT_EQ(buffer->interleaved_data(), base::span(kTestData));
}

TEST(AudioBufferTest, CopyFromSpanPlanar) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr int kChannelCount = 2;
  constexpr int kFrameCount = 4;
  constexpr uint8_t kChannel0Data[] = {0, 1, 2, 3};
  constexpr uint8_t kChannel1Data[] = {4, 5, 6, 7};
  const base::TimeDelta kTimestamp = base::Microseconds(1337);
  const std::array<base::span<const uint8_t>, kChannelCount> data = {
      base::span<const uint8_t>(kChannel0Data),
      base::span<const uint8_t>(kChannel1Data)};

  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CopyFrom(
      kSampleFormatPlanarU8, kChannelLayout, kChannelCount, kSampleRate,
      kFrameCount, data, kTimestamp);

  EXPECT_EQ(kChannelLayout, buffer->channel_layout());
  EXPECT_EQ(kChannelCount, buffer->channel_count());
  EXPECT_EQ(kSampleRate, buffer->sample_rate());
  EXPECT_EQ(kFrameCount, buffer->frame_count());
  EXPECT_EQ(kTimestamp, buffer->timestamp());
  EXPECT_FALSE(buffer->end_of_stream());

  ASSERT_EQ(static_cast<size_t>(kChannelCount), buffer->planar_data().size());
  EXPECT_EQ(buffer->planar_channel(0), base::span(kChannel0Data));
  EXPECT_EQ(buffer->planar_channel(1), base::span(kChannel1Data));
}

TEST(AudioBufferTest, CopyFromAudioBus) {
  const int kChannelCount = 2;
  const int kFrameCount = kSampleRate / 100;

  // For convenience's sake, create an arbitrary |temp_buffer| and copy it to
  // |audio_bus|, instead of generating data in |audio_bus| ourselves.
  scoped_refptr<AudioBuffer> temp_buffer = MakeAudioBuffer<uint8_t>(
      kSampleFormatU8, CHANNEL_LAYOUT_STEREO, kChannelCount, kSampleRate, 1, 1,
      kFrameCount, base::TimeDelta());

  auto audio_bus = media::AudioBus::Create(kChannelCount, kFrameCount);
  temp_buffer->ReadFrames(kFrameCount, 0, 0, audio_bus.get());

  const base::TimeDelta kTimestamp = base::Milliseconds(123);

  auto audio_buffer_from_bus =
      media::AudioBuffer::CopyFrom(kSampleRate, kTimestamp, audio_bus.get());

  EXPECT_EQ(audio_buffer_from_bus->channel_count(), audio_bus->channels());
  EXPECT_EQ(audio_buffer_from_bus->channel_layout(),
            GuessChannelLayout(kChannelCount));
  EXPECT_EQ(audio_buffer_from_bus->frame_count(), audio_bus->frames());
  EXPECT_EQ(audio_buffer_from_bus->timestamp(), kTimestamp);
  EXPECT_EQ(audio_buffer_from_bus->sample_rate(), kSampleRate);
  EXPECT_EQ(audio_buffer_from_bus->sample_format(),
            SampleFormat::kSampleFormatPlanarF32);
  EXPECT_FALSE(audio_buffer_from_bus->end_of_stream());

  for (int ch = 0; ch < kChannelCount; ++ch) {
    EXPECT_EQ(audio_buffer_from_bus->planar_channel_cast<const float>(ch),
              audio_bus->channel(ch));
  }
}

TEST(AudioBufferTest, CopyBitstreamFrom) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr int kChannelCount = 2;
  constexpr int kFrameCount = 128;
  constexpr uint8_t kTestData[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10,
                                   11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
                                   22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
  const base::TimeDelta kTimestamp = base::Microseconds(1337);

  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CopyBitstreamFrom(
      kSampleFormatAc3, kChannelLayout, kChannelCount, kSampleRate, kFrameCount,
      base::span<const uint8_t>(kTestData), kTimestamp);

  EXPECT_EQ(kChannelLayout, buffer->channel_layout());
  EXPECT_EQ(kChannelCount, buffer->channel_count());
  EXPECT_EQ(kSampleRate, buffer->sample_rate());
  EXPECT_EQ(kFrameCount, buffer->frame_count());
  EXPECT_EQ(kTimestamp, buffer->timestamp());
  EXPECT_EQ(sizeof(kTestData), buffer->data_size());
  EXPECT_TRUE(buffer->IsBitstreamFormat());
  EXPECT_FALSE(buffer->end_of_stream());
}

TEST(AudioBufferTest, CreateBitstreamBuffer) {
  const ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  const int kChannelCount = ChannelLayoutToChannelCount(kChannelLayout);
  const int kFrameCount = 128;
  const int kDataSize = 32;

  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CreateBitstreamBuffer(
      kSampleFormatAc3, kChannelLayout, kChannelCount, kSampleRate, kFrameCount,
      kDataSize);

  EXPECT_EQ(kChannelLayout, buffer->channel_layout());
  EXPECT_EQ(kFrameCount, buffer->frame_count());
  EXPECT_EQ(kSampleRate, buffer->sample_rate());
  EXPECT_EQ(kFrameCount, buffer->frame_count());
  EXPECT_EQ(kNoTimestamp, buffer->timestamp());
  EXPECT_TRUE(buffer->IsBitstreamFormat());
  EXPECT_FALSE(buffer->end_of_stream());
}

TEST(AudioBufferTest, CopyBitstreamFromIECDts) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr int kChannelCount = 2;
  constexpr int kFrameCount = 512;
  constexpr uint8_t kTestData[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10,
                                   11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
                                   22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
  constexpr size_t kExpectedDataSize =
      kFrameCount * kChannelCount * sizeof(float);
  const base::TimeDelta kTimestamp = base::Microseconds(1337);

  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CopyBitstreamFrom(
      kSampleFormatIECDts, kChannelLayout, kChannelCount, kSampleRate,
      kFrameCount, base::span<const uint8_t>(kTestData), kTimestamp);

  EXPECT_EQ(kChannelLayout, buffer->channel_layout());
  EXPECT_EQ(kChannelCount, buffer->channel_count());
  EXPECT_EQ(kSampleRate, buffer->sample_rate());
  EXPECT_EQ(kFrameCount, buffer->frame_count());
  EXPECT_EQ(kTimestamp, buffer->timestamp());
  EXPECT_EQ(kExpectedDataSize, buffer->data_size());
  EXPECT_TRUE(buffer->IsBitstreamFormat());
  EXPECT_FALSE(buffer->end_of_stream());
}

TEST(AudioBufferTest, CopyBitstreamFromDtse) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr int kChannelCount = 2;
  constexpr int kFrameCount = 128;
  constexpr uint8_t kTestData[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10,
                                   11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
                                   22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
  const base::TimeDelta kTimestamp = base::Microseconds(1337);

  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CopyBitstreamFrom(
      kSampleFormatDtse, kChannelLayout, kChannelCount, kSampleRate,
      kFrameCount, base::span<const uint8_t>(kTestData), kTimestamp);

  EXPECT_EQ(kChannelLayout, buffer->channel_layout());
  EXPECT_EQ(kChannelCount, buffer->channel_count());
  EXPECT_EQ(kSampleRate, buffer->sample_rate());
  EXPECT_EQ(kFrameCount, buffer->frame_count());
  EXPECT_EQ(kTimestamp, buffer->timestamp());
  EXPECT_EQ(sizeof(kTestData), buffer->data_size());
  EXPECT_TRUE(buffer->IsBitstreamFormat());
  EXPECT_FALSE(buffer->end_of_stream());
}

TEST(AudioBufferTest, WrapExternalMemory) {
  const ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  const int kChannelCount = 2;
  const int kFrameCount = 10;
  const base::TimeDelta kTimestamp = base::Microseconds(1337);

  std::vector<uint8_t> test_data;
  test_data.insert(test_data.end(), kFrameCount, 1);
  test_data.insert(test_data.end(), kFrameCount, 2);
  uint8_t* first_channel_ptr = test_data.data();
  uint8_t* second_channel_ptr = UNSAFE_TODO(test_data.data() + kFrameCount);

  auto external_memory =
      std::make_unique<TestExternalMemory>(std::move(test_data));
  auto buffer = AudioBuffer::CreateFromExternalMemory(
      kSampleFormatPlanarU8, kChannelLayout, kChannelCount, kSampleRate,
      kFrameCount, kTimestamp, std::move(external_memory));

  EXPECT_EQ(kChannelLayout, buffer->channel_layout());
  EXPECT_EQ(kSampleRate, buffer->sample_rate());
  EXPECT_EQ(kFrameCount, buffer->frame_count());
  EXPECT_EQ(kChannelCount, buffer->channel_count());
  EXPECT_EQ(static_cast<size_t>(kChannelCount), buffer->planar_data().size());
  EXPECT_EQ(kTimestamp, buffer->timestamp());
  EXPECT_FALSE(buffer->end_of_stream());

  EXPECT_EQ(buffer->planar_channel(0).data(), first_channel_ptr);
  EXPECT_EQ(buffer->planar_channel(1).data(), second_channel_ptr);
}

TEST(AudioBufferTest, CreateFromExternalMemoryPlanarF32OddFrames) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr int kChannelCount = 2;
  constexpr int kFrameCount = 5;
  constexpr base::TimeDelta kTimestamp = base::Microseconds(1337);

  constexpr std::array<float, kFrameCount> kChannel0 = {0.1f, 0.2f, 0.3f, 0.4f,
                                                        0.5f};
  constexpr std::array<float, kFrameCount> kChannel1 = {-0.1f, -0.2f, -0.3f,
                                                        -0.4f, -0.5f};

  std::vector<uint8_t> test_data;
  auto ch0_bytes = base::as_byte_span(base::allow_nonunique_obj, kChannel0);
  auto ch1_bytes = base::as_byte_span(base::allow_nonunique_obj, kChannel1);
  test_data.insert(test_data.end(), ch0_bytes.begin(), ch0_bytes.end());
  test_data.insert(test_data.end(), ch1_bytes.begin(), ch1_bytes.end());

  uint8_t* first_channel_ptr = test_data.data();
  uint8_t* second_channel_ptr =
      base::span(test_data).subspan(ch0_bytes.size()).data();

  auto external_memory =
      std::make_unique<TestExternalMemory>(std::move(test_data));
  auto buffer = AudioBuffer::CreateFromExternalMemory(
      kSampleFormatPlanarF32, kChannelLayout, kChannelCount, kSampleRate,
      kFrameCount, kTimestamp, std::move(external_memory));

  EXPECT_EQ(buffer->planar_channel(0).data(), first_channel_ptr);
  EXPECT_EQ(buffer->planar_channel(1).data(), second_channel_ptr);

  auto read_bus = AudioBus::Create(kChannelCount, kFrameCount);
  buffer->ReadFrames(kFrameCount, 0, 0, read_bus.get());
  for (int i = 0; i < kFrameCount; ++i) {
    EXPECT_FLOAT_EQ(read_bus->channel(0)[i], kChannel0[i]);
    EXPECT_FLOAT_EQ(read_bus->channel(1)[i], kChannel1[i]);
  }

  // Plane 1 is at byte offset 20 (not 32-byte aligned), so WrapOrCopyToAudioBus
  // should safely fall back to copying into an aligned AudioBus.
  std::unique_ptr<AudioBus> wrapped_or_copied_bus =
      AudioBuffer::WrapOrCopyToAudioBus(buffer);
  ASSERT_TRUE(wrapped_or_copied_bus);
  for (int i = 0; i < kFrameCount; ++i) {
    EXPECT_FLOAT_EQ(wrapped_or_copied_bus->channel(0)[i], kChannel0[i]);
    EXPECT_FLOAT_EQ(wrapped_or_copied_bus->channel(1)[i], kChannel1[i]);
  }
}

// Makes sure bitstream buffers created with `CreateFromExternalMemory()`
// populate `bitstream_data()` and can be copied into an `AudioBus`.
TEST(AudioBufferTest, CreateFromExternalMemoryBitstream) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr int kChannelCount = 2;
  constexpr int kFrameCount = 128;
  std::array<uint8_t, 8> payload = {0x0b, 0x77, 0x01, 0x02,
                                    0x03, 0x04, 0x05, 0x06};

  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CreateFromExternalMemory(
      kSampleFormatAc3, kChannelLayout, kChannelCount, kSampleRate, kFrameCount,
      kNoTimestamp,
      std::make_unique<AudioBuffer::ExternalMemory>(base::span(payload)));

  EXPECT_TRUE(buffer->IsBitstreamFormat());
  EXPECT_EQ(buffer->data_size(), payload.size());
  EXPECT_EQ(buffer->bitstream_data().data(), payload.data());

  std::unique_ptr<AudioBus> bus = AudioBuffer::WrapOrCopyToAudioBus(buffer);
  EXPECT_TRUE(bus->is_bitstream_format());
  EXPECT_EQ(bus->GetBitstreamFrames(), kFrameCount);
  EXPECT_EQ(bus->bitstream_data(), base::span(payload));

  // IEC-61937 DTS bitstreams use a fixed `frames * channels * 4` burst size, so
  // trailing capacity in `ExternalMemory` should be excluded.
  constexpr size_t kIecDtsBytes =
      kFrameCount * kChannelCount *
      SampleFormatToBytesPerChannel(kSampleFormatIECDts);
  constexpr size_t kTrailingBytes = 16;
  std::vector<uint8_t> iec_dts_backing(kIecDtsBytes + kTrailingBytes, 0x5a);
  scoped_refptr<AudioBuffer> iec_dts = AudioBuffer::CreateFromExternalMemory(
      kSampleFormatIECDts, kChannelLayout, kChannelCount, kSampleRate,
      kFrameCount, kNoTimestamp,
      std::make_unique<AudioBuffer::ExternalMemory>(
          base::span(iec_dts_backing)));
  EXPECT_EQ(iec_dts->data_size(), kIecDtsBytes);
  EXPECT_EQ(iec_dts->bitstream_data().size(), kIecDtsBytes);

  std::unique_ptr<AudioBus> iec_dts_bus =
      AudioBuffer::WrapOrCopyToAudioBus(iec_dts);
  EXPECT_EQ(iec_dts_bus->bitstream_data().size(), kIecDtsBytes);
}

TEST(AudioBufferTest, CreateBitstreamBufferIECDts) {
  const ChannelLayout kChannelLayout = CHANNEL_LAYOUT_MONO;
  const int kChannelCount = ChannelLayoutToChannelCount(kChannelLayout);
  const int kFrameCount = 512;
  const int kDataSize = 2048;

  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CreateBitstreamBuffer(
      kSampleFormatIECDts, kChannelLayout, kChannelCount, kSampleRate,
      kFrameCount, kDataSize);

  EXPECT_EQ(kChannelLayout, buffer->channel_layout());
  EXPECT_EQ(kFrameCount, buffer->frame_count());
  EXPECT_EQ(kSampleRate, buffer->sample_rate());
  EXPECT_EQ(kFrameCount, buffer->frame_count());
  EXPECT_EQ(kNoTimestamp, buffer->timestamp());
  EXPECT_TRUE(buffer->IsBitstreamFormat());
  EXPECT_FALSE(buffer->end_of_stream());
}

TEST(AudioBufferTest, CreateEOSBuffer) {
  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CreateEOSBuffer();
  EXPECT_TRUE(buffer->end_of_stream());
}

TEST(AudioBufferTest, FrameSize) {
  const uint8_t kTestData[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10,
                               11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
                               22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
  const base::TimeDelta kTimestamp = base::Microseconds(1337);

  const std::array<base::span<const uint8_t>, 1> data = {
      base::span<const uint8_t>(kTestData)};
  scoped_refptr<AudioBuffer> buffer =
      AudioBuffer::CopyFrom(kSampleFormatU8,
                            CHANNEL_LAYOUT_STEREO,
                            2,
                            kSampleRate,
                            16,
                            data,
                            kTimestamp);
  EXPECT_EQ(16, buffer->frame_count());  // 2 channels of 8-bit data

  buffer = AudioBuffer::CopyFrom(kSampleFormatF32, CHANNEL_LAYOUT_4_0, 4,
                                 kSampleRate, 2, data, kTimestamp);
  EXPECT_EQ(2, buffer->frame_count());  // now 4 channels of 32-bit data
}

TEST(AudioBufferTest, ReadBitstream) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_4_0;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = 1024;
  const size_t data_size = frames / 2;
  const base::TimeDelta start_time;

  scoped_refptr<AudioBuffer> buffer = MakeBitstreamAudioBuffer(
      kSampleFormatEac3, channel_layout, channels, kSampleRate, 1, 1, frames,
      data_size, start_time);
  EXPECT_TRUE(buffer->IsBitstreamFormat());

  std::unique_ptr<AudioBus> bus = AudioBus::CreateBitstream(channels, frames);
  buffer->ReadFrames(frames, 0, 0, bus.get());

  EXPECT_TRUE(bus->is_bitstream_format());
  EXPECT_EQ(frames, bus->GetBitstreamFrames());
  EXPECT_EQ(data_size, bus->bitstream_data().size());
  VerifyBitstreamAudioBus(bus.get(), 1, 1);
}

TEST(AudioBufferTest, ReadBitstreamIECDts) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_MONO;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = 512;
  const size_t data_size = frames / 2;
  // DTS audio can allocate more than the `data_size` it's given.
  const size_t expected_size = frames * channels * sizeof(float);
  const base::TimeDelta start_time;

  scoped_refptr<AudioBuffer> buffer = MakeBitstreamAudioBuffer(
      kSampleFormatIECDts, channel_layout, channels, kSampleRate, 1, 1, frames,
      data_size, start_time);
  EXPECT_TRUE(buffer->IsBitstreamFormat());

  std::unique_ptr<AudioBus> bus = AudioBus::CreateBitstream(channels, frames);
  buffer->ReadFrames(frames, 0, 0, bus.get());

  EXPECT_TRUE(bus->is_bitstream_format());
  EXPECT_EQ(frames, bus->GetBitstreamFrames());
  EXPECT_EQ(expected_size, bus->bitstream_data().size());
  VerifyBitstreamIECDtsAudioBus(bus.get(), data_size, 1, 1);
}

TEST(AudioBufferTest, ReadBitstreamDtse) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_STEREO;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = 1024;
  const size_t data_size = frames / 2;
  const base::TimeDelta start_time;

  scoped_refptr<AudioBuffer> buffer = MakeBitstreamAudioBuffer(
      kSampleFormatDtse, channel_layout, channels, kSampleRate, 1, 1, frames,
      data_size, start_time);
  EXPECT_TRUE(buffer->IsBitstreamFormat());

  std::unique_ptr<AudioBus> bus = AudioBus::CreateBitstream(channels, frames);
  buffer->ReadFrames(frames, 0, 0, bus.get());

  EXPECT_TRUE(bus->is_bitstream_format());
  EXPECT_EQ(frames, bus->GetBitstreamFrames());
  EXPECT_EQ(data_size, bus->bitstream_data().size());
  VerifyBitstreamAudioBus(bus.get(), 1, 1);
}

TEST(AudioBufferTest, ReadU8) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_4_0;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = 10;
  const base::TimeDelta start_time;
  scoped_refptr<AudioBuffer> buffer =
      MakeAudioBuffer<uint8_t>(kSampleFormatU8, channel_layout, channels,
                               kSampleRate, 128, 1, frames, start_time);
  std::unique_ptr<AudioBus> bus = AudioBus::Create(channels, frames);
  buffer->ReadFrames(frames, 0, 0, bus.get());
  VerifyBus(bus.get(), frames, 0, 1.0f / 127.0f);

  // Now read the same data one frame at a time.
  bus->Zero();
  for (int i = 0; i < frames; ++i)
    buffer->ReadFrames(1, i, i, bus.get());
  VerifyBus(bus.get(), frames, 0, 1.0f / 127.0f);
}

TEST(AudioBufferTest, ReadS16) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_STEREO;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = 10;
  const base::TimeDelta start_time;
  scoped_refptr<AudioBuffer> buffer =
      MakeAudioBuffer<int16_t>(kSampleFormatS16, channel_layout, channels,
                               kSampleRate, 1, 1, frames, start_time);
  std::unique_ptr<AudioBus> bus = AudioBus::Create(channels, frames);
  buffer->ReadFrames(frames, 0, 0, bus.get());
  VerifyBus(bus.get(), frames, 1.0f / std::numeric_limits<int16_t>::max(),
            1.0f / std::numeric_limits<int16_t>::max());

  // Now read the same data one frame at a time.
  bus->Zero();
  for (int i = 0; i < frames; ++i)
    buffer->ReadFrames(1, i, i, bus.get());
  VerifyBus(bus.get(), frames, 1.0f / std::numeric_limits<int16_t>::max(),
            1.0f / std::numeric_limits<int16_t>::max());
}

TEST(AudioBufferTest, ReadS32) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_STEREO;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = 20;
  const base::TimeDelta start_time;
  scoped_refptr<AudioBuffer> buffer =
      MakeAudioBuffer<int32_t>(kSampleFormatS32, channel_layout, channels,
                               kSampleRate, 1, 1, frames, start_time);
  std::unique_ptr<AudioBus> bus = AudioBus::Create(channels, frames);
  buffer->ReadFrames(frames, 0, 0, bus.get());
  constexpr float kIncrement =
      1.0f / static_cast<float>(std::numeric_limits<int32_t>::max());
  VerifyBus(bus.get(), frames, kIncrement, kIncrement);

  // Read second 10 frames.
  bus->Zero();
  buffer->ReadFrames(10, 10, 0, bus.get());
  VerifyBus(bus.get(), 10, 11.0f * kIncrement, kIncrement);
}

TEST(AudioBufferTest, ReadF32) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_STEREO;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = 20;
  const base::TimeDelta start_time;
  scoped_refptr<AudioBuffer> buffer = MakeAudioBuffer<float>(kSampleFormatF32,
                                                             channel_layout,
                                                             channels,
                                                             kSampleRate,
                                                             1.0f,
                                                             1.0f,
                                                             frames,
                                                             start_time);
  std::unique_ptr<AudioBus> bus = AudioBus::Create(channels, frames);
  buffer->ReadFrames(10, 0, 0, bus.get());
  VerifyBus(bus.get(), 10, 1, 1, ValueType::kFloat);

  // Read second 10 frames.
  bus->Zero();
  buffer->ReadFrames(10, 10, 0, bus.get());
  VerifyBus(bus.get(), 10, 11, 1, ValueType::kFloat);
}

TEST(AudioBufferTest, ReadU8Planar) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_4_0;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = 20;
  constexpr float kIncrement = 1.0f / 127.0f;
  constexpr float kStart = 0;
  const base::TimeDelta start_time;
  scoped_refptr<AudioBuffer> buffer =
      MakeAudioBuffer<uint8_t>(kSampleFormatPlanarU8, channel_layout, channels,
                               kSampleRate, 128, 1, frames, start_time);
  std::unique_ptr<AudioBus> bus = AudioBus::Create(channels, frames);
  buffer->ReadFrames(10, 0, 0, bus.get());
  VerifyBus(bus.get(), 10, kStart, kIncrement);

  // Read all the frames backwards, one by one. ch[0] should be 20, 19, ...
  bus->Zero();
  for (int i = frames - 1; i >= 0; --i)
    buffer->ReadFrames(1, i, i, bus.get());
  VerifyBus(bus.get(), frames, kStart, kIncrement);

  // Read 0 frames with different offsets. Existing data in AudioBus should be
  // unchanged.
  buffer->ReadFrames(0, 0, 0, bus.get());
  VerifyBus(bus.get(), frames, kStart, kIncrement);
  buffer->ReadFrames(0, 0, 10, bus.get());
  VerifyBus(bus.get(), frames, kStart, kIncrement);
  buffer->ReadFrames(0, 10, 0, bus.get());
  VerifyBus(bus.get(), frames, kStart, kIncrement);
}

TEST(AudioBufferTest, ReadS16Planar) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_STEREO;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = 20;
  const base::TimeDelta start_time;
  scoped_refptr<AudioBuffer> buffer =
      MakeAudioBuffer<int16_t>(kSampleFormatPlanarS16, channel_layout, channels,
                               kSampleRate, 1, 1, frames, start_time);
  std::unique_ptr<AudioBus> bus = AudioBus::Create(channels, frames);
  buffer->ReadFrames(10, 0, 0, bus.get());
  VerifyBus(bus.get(), 10, 1.0f / std::numeric_limits<int16_t>::max(),
            1.0f / std::numeric_limits<int16_t>::max());

  // Read all the frames backwards, one by one. ch[0] should be 20, 19, ...
  bus->Zero();
  for (int i = frames - 1; i >= 0; --i)
    buffer->ReadFrames(1, i, i, bus.get());
  VerifyBus(bus.get(), frames, 1.0f / std::numeric_limits<int16_t>::max(),
            1.0f / std::numeric_limits<int16_t>::max());

  // Read 0 frames with different offsets. Existing data in AudioBus should be
  // unchanged.
  buffer->ReadFrames(0, 0, 0, bus.get());
  VerifyBus(bus.get(), frames, 1.0f / std::numeric_limits<int16_t>::max(),
            1.0f / std::numeric_limits<int16_t>::max());
  buffer->ReadFrames(0, 0, 10, bus.get());
  VerifyBus(bus.get(), frames, 1.0f / std::numeric_limits<int16_t>::max(),
            1.0f / std::numeric_limits<int16_t>::max());
  buffer->ReadFrames(0, 10, 0, bus.get());
  VerifyBus(bus.get(), frames, 1.0f / std::numeric_limits<int16_t>::max(),
            1.0f / std::numeric_limits<int16_t>::max());
}

TEST(AudioBufferTest, ReadS32Planar) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_STEREO;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = 20;
  constexpr float kIncrement =
      1.0f / static_cast<float>(std::numeric_limits<int32_t>::max());
  constexpr float kStart = kIncrement;
  const base::TimeDelta start_time;
  scoped_refptr<AudioBuffer> buffer =
      MakeAudioBuffer<int32_t>(kSampleFormatPlanarS32, channel_layout, channels,
                               kSampleRate, 1, 1, frames, start_time);
  std::unique_ptr<AudioBus> bus = AudioBus::Create(channels, frames);
  buffer->ReadFrames(10, 0, 0, bus.get());
  VerifyBus(bus.get(), 10, kStart, kIncrement);

  // Read all the frames backwards, one by one. ch[0] should be 20, 19, ...
  bus->Zero();
  for (int i = frames - 1; i >= 0; --i)
    buffer->ReadFrames(1, i, i, bus.get());
  VerifyBus(bus.get(), frames, kStart, kIncrement);

  // Read 0 frames with different offsets. Existing data in AudioBus should be
  // unchanged.
  buffer->ReadFrames(0, 0, 0, bus.get());
  VerifyBus(bus.get(), frames, kStart, kIncrement);
  buffer->ReadFrames(0, 0, 10, bus.get());
  VerifyBus(bus.get(), frames, kStart, kIncrement);
  buffer->ReadFrames(0, 10, 0, bus.get());
  VerifyBus(bus.get(), frames, kStart, kIncrement);
}

TEST(AudioBufferTest, ReadF32Planar) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_4_0;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = 100;
  const base::TimeDelta start_time;
  scoped_refptr<AudioBuffer> buffer =
      MakeAudioBuffer<float>(kSampleFormatPlanarF32,
                             channel_layout,
                             channels,
                             kSampleRate,
                             1.0f,
                             1.0f,
                             frames,
                             start_time);

  // Read all 100 frames from the buffer. F32 is planar, so ch[0] should be 1,
  // 2, 3, 4, ..., ch[1] should be 101, 102, 103, ..., and so on for all 4
  // channels.
  std::unique_ptr<AudioBus> bus = AudioBus::Create(channels, 100);
  buffer->ReadFrames(frames, 0, 0, bus.get());
  VerifyBus(bus.get(), frames, 1, 1, ValueType::kFloat);

  // Now read 20 frames from the middle of the buffer.
  bus->Zero();
  buffer->ReadFrames(20, 50, 0, bus.get());
  VerifyBus(bus.get(), 20, 51, 1, ValueType::kFloat);
}

TEST(AudioBufferTest, WrapOrCopyToAudioBus) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_4_0;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = 100;
  const base::TimeDelta start_time;
  scoped_refptr<AudioBuffer> buffer =
      MakeAudioBuffer<float>(kSampleFormatPlanarF32, channel_layout, channels,
                             kSampleRate, 1.0f, 1.0f, frames, start_time);

  // With `kSampleFormatPlanarF32`, the memory layout should allow `bus` to
  // directly wrap `buffer`'s data.
  std::unique_ptr<AudioBus> bus = AudioBuffer::WrapOrCopyToAudioBus(buffer);
  for (int ch = 0; ch < channels; ++ch) {
    EXPECT_EQ(bus->channel(ch).data(),
              buffer->planar_channel_cast<float>(ch).data());
  }

  // |bus| should have its own reference on |buffer|, so clearing it here should
  // not free the underlying data.
  buffer.reset();
  VerifyBus(bus.get(), frames, 1, 1, ValueType::kFloat);

  // Interleaved samples cannot be wrapped, and samples will be copied out.
  buffer = MakeAudioBuffer<float>(kSampleFormatF32, channel_layout, channels,
                                  kSampleRate, 1.0f, 1.0f, frames, start_time);

  bus = AudioBuffer::WrapOrCopyToAudioBus(buffer);
  buffer.reset();

  VerifyBus(bus.get(), frames, 1, 1, ValueType::kFloat);
}

TEST(AudioBufferTest, EmptyBuffer) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_4_0;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = kSampleRate / 100;
  const base::TimeDelta start_time;
  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CreateEmptyBuffer(
      channel_layout, channels, kSampleRate, frames, start_time);
  EXPECT_EQ(frames, buffer->frame_count());
  EXPECT_EQ(start_time, buffer->timestamp());
  EXPECT_EQ(base::Milliseconds(10), buffer->duration());
  EXPECT_FALSE(buffer->end_of_stream());

  // Read all frames from the buffer. All data should be 0.
  std::unique_ptr<AudioBus> bus = AudioBus::Create(channels, frames);
  buffer->ReadFrames(frames, 0, 0, bus.get());
  VerifyBus(bus.get(), frames, 0, 0);

  // Set some data to confirm the overwrite.
  std::vector<float*> wrapped_channels = WrapChannelsAsVector(bus.get());
  for (float* wrapped_channel : wrapped_channels)
    UNSAFE_TODO(memset(wrapped_channel, 123, frames * sizeof(float)));
}

TEST(AudioBufferTest, TrimEmptyBuffer) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_4_0;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = kSampleRate / 10;
  const base::TimeDelta start_time;
  const base::TimeDelta duration = base::Milliseconds(100);
  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CreateEmptyBuffer(
      channel_layout, channels, kSampleRate, frames, start_time);
  EXPECT_EQ(frames, buffer->frame_count());
  EXPECT_EQ(start_time, buffer->timestamp());
  EXPECT_EQ(duration, buffer->duration());
  EXPECT_FALSE(buffer->end_of_stream());

  // Read all frames from the buffer. All data should be 0.
  std::unique_ptr<AudioBus> bus = AudioBus::Create(channels, frames);
  buffer->ReadFrames(frames, 0, 0, bus.get());
  VerifyBus(bus.get(), frames, 0, 0);

  // Trim 10ms of frames from the middle of the buffer.
  int trim_start = frames / 2;
  const int trim_length = kSampleRate / 100;
  const base::TimeDelta trim_duration = base::Milliseconds(10);
  buffer->TrimRange(trim_start, trim_start + trim_length);
  EXPECT_EQ(frames - trim_length, buffer->frame_count());
  EXPECT_EQ(start_time, buffer->timestamp());
  EXPECT_EQ(duration - trim_duration, buffer->duration());
  bus->Zero();
  buffer->ReadFrames(buffer->frame_count(), 0, 0, bus.get());
  VerifyBus(bus.get(), trim_start, 0, 0);

  // Trim 10ms from the start via both `TrimStart()` and `TrimRange(0, ...)`.
  buffer->TrimStart(trim_length);
  EXPECT_EQ(frames - 2 * trim_length, buffer->frame_count());
  EXPECT_EQ(start_time, buffer->timestamp());
  EXPECT_EQ(duration - 2 * trim_duration, buffer->duration());

  buffer->TrimRange(0, trim_length);
  EXPECT_EQ(frames - 3 * trim_length, buffer->frame_count());
  EXPECT_EQ(start_time, buffer->timestamp());
  EXPECT_EQ(duration - 3 * trim_duration, buffer->duration());
  buffer->ReadFrames(buffer->frame_count(), 0, 0, bus.get());
  VerifyBus(bus.get(), buffer->frame_count(), 0, 0);

  // Trim all remaining frames to 0.
  buffer->TrimStart(buffer->frame_count());
  EXPECT_EQ(0, buffer->frame_count());
  EXPECT_EQ(base::TimeDelta(), buffer->duration());
}

TEST(AudioBufferTest, Trim) {
  const ChannelLayout channel_layout = CHANNEL_LAYOUT_4_0;
  const int channels = ChannelLayoutToChannelCount(channel_layout);
  const int frames = kSampleRate / 10;
  const base::TimeDelta start_time;
  const base::TimeDelta duration = base::Milliseconds(100);
  scoped_refptr<AudioBuffer> buffer =
      MakeAudioBuffer<float>(kSampleFormatPlanarF32,
                             channel_layout,
                             channels,
                             kSampleRate,
                             0.0f,
                             1.0f,
                             frames,
                             start_time);
  EXPECT_EQ(frames, buffer->frame_count());
  EXPECT_EQ(start_time, buffer->timestamp());
  EXPECT_EQ(duration, buffer->duration());

  const int ten_ms_of_frames = kSampleRate / 100;
  const base::TimeDelta ten_ms = base::Milliseconds(10);

  std::unique_ptr<AudioBus> bus = AudioBus::Create(channels, frames);
  buffer->ReadFrames(buffer->frame_count(), 0, 0, bus.get());
  VerifyBus(bus.get(), buffer->frame_count(), 0.0f, 1.0f, ValueType::kFloat);

  // Trim off 10ms of frames from the start.
  buffer->TrimStart(ten_ms_of_frames);
  EXPECT_EQ(start_time, buffer->timestamp());
  EXPECT_EQ(frames - ten_ms_of_frames, buffer->frame_count());
  EXPECT_EQ(duration - ten_ms, buffer->duration());
  buffer->ReadFrames(buffer->frame_count(), 0, 0, bus.get());
  VerifyBus(bus.get(), buffer->frame_count(), ten_ms_of_frames, 1.0f,
            ValueType::kFloat);

  // Trim off 10ms of frames from the end.
  buffer->TrimEnd(ten_ms_of_frames);
  EXPECT_EQ(start_time, buffer->timestamp());
  EXPECT_EQ(frames - 2 * ten_ms_of_frames, buffer->frame_count());
  EXPECT_EQ(duration - 2 * ten_ms, buffer->duration());
  buffer->ReadFrames(buffer->frame_count(), 0, 0, bus.get());
  VerifyBus(bus.get(), buffer->frame_count(), ten_ms_of_frames, 1.0f,
            ValueType::kFloat);

  // Trim off 40ms more from the start.
  buffer->TrimStart(4 * ten_ms_of_frames);
  EXPECT_EQ(start_time, buffer->timestamp());
  EXPECT_EQ(frames - 6 * ten_ms_of_frames, buffer->frame_count());
  EXPECT_EQ(duration - 6 * ten_ms, buffer->duration());
  buffer->ReadFrames(buffer->frame_count(), 0, 0, bus.get());
  VerifyBus(bus.get(), buffer->frame_count(), 5 * ten_ms_of_frames, 1.0f,
            ValueType::kFloat);

  // Trim off the final 40ms from the end.
  buffer->TrimEnd(4 * ten_ms_of_frames);
  EXPECT_EQ(0, buffer->frame_count());
  EXPECT_EQ(start_time, buffer->timestamp());
  EXPECT_EQ(base::TimeDelta(), buffer->duration());
}

TEST(AudioBufferTest, TrimRangePlanar) {
  TrimRangeTest(kSampleFormatPlanarF32);
}

TEST(AudioBufferTest, TrimRangeInterleaved) {
  TrimRangeTest(kSampleFormatF32);
}

TEST(AudioBufferTest, AudioBufferMemoryPool) {
  auto pool = base::MakeRefCounted<AudioBufferMemoryPool>();
  EXPECT_EQ(0u, pool->GetPoolSizeForTesting());

  const ChannelLayout kChannelLayout = CHANNEL_LAYOUT_MONO;
  scoped_refptr<AudioBuffer> buffer = MakeAudioBuffer<uint8_t>(
      kSampleFormatU8, kChannelLayout,
      ChannelLayoutToChannelCount(kChannelLayout), kSampleRate, 1, 1,
      kSampleRate / 100, base::TimeDelta());

  // Creating and returning a buffer should increase pool size.
  const std::array<base::span<const uint8_t>, 1> channel_spans = {
      buffer->interleaved_data()};
  scoped_refptr<AudioBuffer> b1 = AudioBuffer::CopyFrom(
      kSampleFormatU8, buffer->channel_layout(), buffer->channel_count(),
      buffer->sample_rate(), buffer->frame_count(), channel_spans,
      buffer->timestamp(), pool);
  EXPECT_EQ(0u, pool->GetPoolSizeForTesting());
  b1 = nullptr;
  EXPECT_EQ(1u, pool->GetPoolSizeForTesting());

  // Even (especially) when used with CreateBuffer.
  b1 = AudioBuffer::CreateBuffer(kSampleFormatU8, buffer->channel_layout(),
                                 buffer->channel_count(), buffer->sample_rate(),
                                 buffer->frame_count(), pool);
  EXPECT_EQ(0u, pool->GetPoolSizeForTesting());
  scoped_refptr<AudioBuffer> b2 = AudioBuffer::CreateBuffer(
      kSampleFormatU8, buffer->channel_layout(), buffer->channel_count(),
      buffer->sample_rate(), buffer->frame_count(), pool);
  EXPECT_EQ(0u, pool->GetPoolSizeForTesting());
  b2 = nullptr;
  EXPECT_EQ(1u, pool->GetPoolSizeForTesting());
  b1 = nullptr;
  EXPECT_EQ(2u, pool->GetPoolSizeForTesting());

  // A buffer of a different size should not reuse the buffer and drain pool.
  b2 = AudioBuffer::CreateBuffer(kSampleFormatU8, buffer->channel_layout(),
                                 buffer->channel_count(), buffer->sample_rate(),
                                 buffer->frame_count() / 2, pool);
  EXPECT_EQ(0u, pool->GetPoolSizeForTesting());

  // Mark pool for destruction and ensure buffer is still valid.
  pool = nullptr;
  std::ranges::fill(
      b2->interleaved_data().first(static_cast<size_t>(b2->frame_count())), 0);

  // Destruct final frame after pool; hope nothing explodes.
  b2 = nullptr;
}

// Test that the channels are aligned according to the pool parameter.
TEST(AudioBufferTest, AudioBufferMemoryPoolAlignment) {
  const int kAlignment = 512;
  const ChannelLayout kChannelLayout = CHANNEL_LAYOUT_6_1;
  const size_t kChannelCount = ChannelLayoutToChannelCount(kChannelLayout);

  auto pool = base::MakeRefCounted<AudioBufferMemoryPool>(kAlignment);
  scoped_refptr<AudioBuffer> buffer =
      AudioBuffer::CreateBuffer(kSampleFormatPlanarU8, kChannelLayout,
                                kChannelCount, kSampleRate, kSampleRate, pool);

  ASSERT_EQ(kChannelCount, buffer->planar_data().size());
  for (size_t i = 0; i < kChannelCount; i++) {
    EXPECT_EQ(0u,
              reinterpret_cast<uintptr_t>(buffer->planar_channel(i).data()) %
                  kAlignment)
        << " channel: " << i;
  }

  buffer.reset();
  EXPECT_EQ(1u, pool->GetPoolSizeForTesting());
}

// Test that the channels are aligned when buffers are not pooled.
TEST(AudioBufferTest, AudioBufferAlignmentUnpooled) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_6_1;
  const size_t kChannelCount = ChannelLayoutToChannelCount(kChannelLayout);

  scoped_refptr<AudioBuffer> buffer =
      AudioBuffer::CreateBuffer(kSampleFormatPlanarU8, kChannelLayout,
                                kChannelCount, kSampleRate, kSampleRate);

  ASSERT_EQ(kChannelCount, buffer->planar_data().size());
  for (size_t i = 0; i < kChannelCount; i++) {
    EXPECT_EQ(0u,
              reinterpret_cast<uintptr_t>(buffer->planar_channel(i).data()) %
                  AudioBus::kChannelAlignment)
        << " channel: " << i;
  }
}

// Planar allocations use a different path, so make sure pool is used.
TEST(AudioBufferTest, AudioBufferMemoryPoolPlanar) {
  auto pool = base::MakeRefCounted<AudioBufferMemoryPool>();
  EXPECT_EQ(0u, pool->GetPoolSizeForTesting());

  const ChannelLayout kChannelLayout = CHANNEL_LAYOUT_MONO;
  scoped_refptr<AudioBuffer> buffer = MakeAudioBuffer<float>(
      kSampleFormatPlanarF32, kChannelLayout,
      ChannelLayoutToChannelCount(kChannelLayout), kSampleRate, 1, 1,
      kSampleRate / 100, base::TimeDelta());

  // Creating and returning a buffer should increase pool size.
  std::vector<base::span<const uint8_t>> channel_spans;
  for (auto channel : buffer->planar_data()) {
    channel_spans.push_back(channel);
  }
  scoped_refptr<AudioBuffer> b1 = AudioBuffer::CopyFrom(
      kSampleFormatPlanarF32, buffer->channel_layout(), buffer->channel_count(),
      buffer->sample_rate(), buffer->frame_count(), channel_spans,
      buffer->timestamp(), pool);
  EXPECT_EQ(0u, pool->GetPoolSizeForTesting());
  b1 = nullptr;
  EXPECT_EQ(1u, pool->GetPoolSizeForTesting());

  // Even (especially) when used with CreateBuffer.
  b1 = AudioBuffer::CreateBuffer(kSampleFormatU8, buffer->channel_layout(),
                                 buffer->channel_count(), buffer->sample_rate(),
                                 buffer->frame_count(), pool);
  EXPECT_EQ(0u, pool->GetPoolSizeForTesting());

  // Mark pool for destruction and ensure buffer is still valid.
  pool = nullptr;
  std::ranges::fill(
      b1->interleaved_data().first(static_cast<size_t>(b1->frame_count())), 0);

  // Destruct final frame after pool; hope nothing explodes.
  b1 = nullptr;
}

TEST(AudioBufferTest, WrapOrCopyToAudioBus_BitstreamDecoupledFrameCount) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr int kChannelCount = 2;
  constexpr int kFrameCount = 100000;
  constexpr uint8_t kTinyData[] = {0x42};

  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CopyBitstreamFrom(
      kSampleFormatAc3, kChannelLayout, kChannelCount, kSampleRate, kFrameCount,
      kTinyData, base::Microseconds(1));
  ASSERT_TRUE(buffer);
  EXPECT_EQ(kFrameCount, buffer->frame_count());
  EXPECT_EQ(sizeof(kTinyData), buffer->data_size());
  EXPECT_TRUE(buffer->IsBitstreamFormat());

  std::unique_ptr<AudioBus> bus = AudioBuffer::WrapOrCopyToAudioBus(buffer);
  ASSERT_TRUE(bus);
  EXPECT_TRUE(bus->is_bitstream_format());
  EXPECT_EQ(static_cast<size_t>(kFrameCount), bus->frames());
  EXPECT_EQ(sizeof(kTinyData), bus->bitstream_data().size());
  EXPECT_EQ(kFrameCount, bus->GetBitstreamFrames());

  auto dest = AudioBus::Create(kChannelCount, kFrameCount);
  EXPECT_DEATH_IF_SUPPORTED(
      bus->CopyPartialFramesTo(0, kFrameCount, 0, dest.get()), "");
}

TEST(AudioBufferTest, PlanarAccessors) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr size_t kChannels = 2;
  constexpr int kFrames = 100;
  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CreateBuffer(
      kSampleFormatPlanarF32, kChannelLayout, kChannels, kSampleRate, kFrames);

  base::span<const base::span<uint8_t>> planar_data = buffer->planar_data();
  EXPECT_EQ(kChannels, planar_data.size());

  const size_t expected_channel_bytes = kFrames * sizeof(float);
  for (size_t ch = 0; ch < kChannels; ++ch) {
    base::span<uint8_t> channel_span = buffer->planar_channel(ch);
    EXPECT_EQ(planar_data[ch].data(), channel_span.data());
    EXPECT_EQ(planar_data[ch].size(), channel_span.size());
    EXPECT_EQ(expected_channel_bytes, channel_span.size());
  }
}

TEST(AudioBufferTest, PlanarChannelSpansDoNotIncludePadding) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr size_t kChannels = 2;
  // Choose frame count such that `data_size_per_channel` is not a multiple of
  // alignment.
  constexpr int kFrames = 3;
  constexpr size_t kBytesPerSample = sizeof(float);
  constexpr size_t kDataSizePerChannel = kFrames * kBytesPerSample;
  constexpr size_t kAlignment = AudioBus::kChannelAlignment;
  const size_t expected_block_size =
      base::bits::AlignUp(kDataSizePerChannel, kAlignment);
  ASSERT_GT(expected_block_size, kDataSizePerChannel);

  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CreateBuffer(
      kSampleFormatPlanarF32, kChannelLayout, kChannels, kSampleRate, kFrames);

  EXPECT_EQ(buffer->data_size(), kChannels * expected_block_size);
  for (size_t ch = 0; ch < kChannels; ++ch) {
    EXPECT_EQ(kDataSizePerChannel, buffer->planar_channel(ch).size());
    EXPECT_EQ(kDataSizePerChannel, buffer->planar_data()[ch].size());
  }
}

template <typename SampleType>
void TestPlanarChannelCast(SampleFormat format) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr size_t kChannels = 2;
  constexpr int kFrames = 128;

  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CreateBuffer(
      format, kChannelLayout, kChannels, kSampleRate, kFrames);

  // Write distinct values to each channel via the mutable span accessor.
  for (size_t ch = 0; ch < kChannels; ++ch) {
    base::span<SampleType> channel =
        buffer->planar_channel_cast<SampleType>(ch);
    EXPECT_EQ(static_cast<size_t>(kFrames), channel.size());
    std::ranges::fill(channel, static_cast<SampleType>(ch + 1));
  }

  // Verify each channel contains the expected values via the const span
  // accessor.
  for (size_t ch = 0; ch < kChannels; ++ch) {
    base::span<const SampleType> const_channel =
        buffer->planar_channel_cast<const SampleType>(ch);
    EXPECT_EQ(static_cast<size_t>(kFrames), const_channel.size());
    for (SampleType sample : const_channel) {
      EXPECT_EQ(static_cast<SampleType>(ch + 1), sample);
    }
  }
}

TEST(AudioBufferTest, PlanarChannelCast) {
  TestPlanarChannelCast<uint8_t>(kSampleFormatPlanarU8);
  TestPlanarChannelCast<int16_t>(kSampleFormatPlanarS16);
  TestPlanarChannelCast<int32_t>(kSampleFormatPlanarS32);
  TestPlanarChannelCast<float>(kSampleFormatPlanarF32);
}

TEST(AudioBufferTest, TrimUpdatesDataSpans) {
  constexpr int kFrames = 100;
  constexpr int kEndTrim = 20;
  constexpr int kStartTrim = 10;
  constexpr int kRangeStartTrim = 5;
  constexpr int kRangeStart = 10;
  constexpr int kRangeEnd = 30;

  for (SampleFormat format : {kSampleFormatPlanarF32, kSampleFormatS16}) {
    SCOPED_TRACE(SampleFormatToString(format));
    const bool is_planar = IsPlanar(format);
    const size_t span_count = is_planar ? kStereoChannels : 1;
    const size_t bytes_per_channel = SampleFormatToBytesPerChannel(format);
    const size_t bytes_per_frame =
        is_planar ? bytes_per_channel : kStereoChannels * bytes_per_channel;

    scoped_refptr<AudioBuffer> buffer = AudioBuffer::CreateBuffer(
        format, kStereoChannelLayout, kStereoChannels, kSampleRate, kFrames);

    auto get_span = [&](size_t i) {
      return is_planar ? buffer->planar_channel(i) : buffer->interleaved_data();
    };

    std::array<base::span<uint8_t>, kStereoChannels> initial;
    for (size_t i = 0; i < span_count; ++i) {
      initial[i] = get_span(i);
    }

    auto expect_spans = [&](int start_frames, int expected_frames) {
      EXPECT_EQ(expected_frames, buffer->frame_count());
      for (size_t i = 0; i < span_count; ++i) {
        EXPECT_EQ(
            initial[i]
                .subspan(static_cast<size_t>(start_frames) * bytes_per_frame)
                .data(),
            get_span(i).data());
        EXPECT_EQ(static_cast<size_t>(expected_frames) * bytes_per_frame,
                  get_span(i).size());
      }
    };

    int expected_start = 0;
    int expected_frames = kFrames;
    expect_spans(expected_start, expected_frames);

    buffer->TrimEnd(kEndTrim);
    expected_frames -= kEndTrim;
    expect_spans(expected_start, expected_frames);

    // `TrimStart()` and `TrimRange(0, ...)` advance pointers in place.
    buffer->TrimStart(kStartTrim);
    expected_start += kStartTrim;
    expected_frames -= kStartTrim;
    expect_spans(expected_start, expected_frames);

    buffer->TrimRange(0, kRangeStartTrim);
    expected_start += kRangeStartTrim;
    expected_frames -= kRangeStartTrim;
    expect_spans(expected_start, expected_frames);

    // Interior `TrimRange()` keeps start pointers pinned.
    buffer->TrimRange(kRangeStart, kRangeEnd);
    expected_frames -= (kRangeEnd - kRangeStart);
    expect_spans(expected_start, expected_frames);

    // Trim all remaining frames to 0, and verify 0-frame trims stay safe.
    buffer->TrimStart(buffer->frame_count());
    expected_start += expected_frames;
    expected_frames = 0;
    expect_spans(expected_start, expected_frames);

    buffer->TrimStart(0);
    buffer->TrimEnd(0);
    expect_spans(expected_start, expected_frames);
  }
}

// Makes sure `WrapOrCopyToAudioBus()` falls back to copying after an unaligned
// `TrimStart()` and wraps in place once aligned again.
TEST(AudioBufferTest, TrimStartWrapOrCopyToAudioBus) {
  constexpr size_t kFrames = 100;
  constexpr size_t kFramesPerAlignment =
      AudioBus::kChannelAlignment / sizeof(float);
  constexpr size_t kUnalignedTrim = 3;
  static_assert(kUnalignedTrim < kFramesPerAlignment);

  scoped_refptr<AudioBuffer> buffer = MakeAudioBuffer<float>(
      kSampleFormatPlanarF32, kStereoChannelLayout, kStereoChannels,
      kSampleRate, 1.0f, 1.0f, kFrames, base::Milliseconds(10));
  auto expected_bus = AudioBus::Create(kStereoChannels, kFrames);
  buffer->ReadFrames(kFrames, 0, 0, expected_bus.get());

  // Unaligned `TrimStart()` forces a copy into an aligned `AudioBus`.
  buffer->TrimStart(kUnalignedTrim);
  ASSERT_FALSE(AudioBus::IsAligned(buffer->planar_channel(0).data()));
  std::unique_ptr<AudioBus> copied_bus =
      AudioBuffer::WrapOrCopyToAudioBus(buffer);
  ASSERT_EQ(static_cast<int>(kFrames - kUnalignedTrim), copied_bus->frames());
  for (int ch = 0; ch < static_cast<int>(kStereoChannels); ++ch) {
    EXPECT_NE(copied_bus->channel(ch).data(),
              buffer->planar_channel_cast<float>(ch).data());
    EXPECT_TRUE(AudioBus::IsAligned(copied_bus->channel(ch).data()));
    EXPECT_EQ(copied_bus->channel(ch),
              expected_bus->channel(ch).subspan(kUnalignedTrim));
  }

  // Trimming to an aligned offset lets `WrapOrCopyToAudioBus()` wrap in place
  // and keep `buffer` alive after resetting our local reference.
  buffer->TrimStart(kFramesPerAlignment - kUnalignedTrim);
  ASSERT_TRUE(AudioBus::IsAligned(buffer->planar_channel(0).data()));
  std::unique_ptr<AudioBus> wrapped_bus =
      AudioBuffer::WrapOrCopyToAudioBus(buffer);
  ASSERT_EQ(static_cast<int>(kFrames - kFramesPerAlignment),
            wrapped_bus->frames());
  for (int ch = 0; ch < static_cast<int>(kStereoChannels); ++ch) {
    EXPECT_EQ(wrapped_bus->channel(ch).data(),
              buffer->planar_channel_cast<float>(ch).data());
  }
  buffer.reset();
  for (int ch = 0; ch < static_cast<int>(kStereoChannels); ++ch) {
    EXPECT_EQ(wrapped_bus->channel(ch),
              expected_bus->channel(ch).subspan(kFramesPerAlignment));
  }
}

// Makes sure trim operations are no-ops on bitstream buffers.
TEST(AudioBufferTest, TrimBitstreamBuffer) {
  constexpr int kFrames = kSampleRate / 10;
  constexpr int kTrimFrames = kSampleRate / 100;
  constexpr base::TimeDelta kTimestamp = base::Milliseconds(25);
  constexpr uint8_t kBitstreamData[] = {0x0b, 0x77, 0x01, 0x02};

  scoped_refptr<AudioBuffer> bitstream = AudioBuffer::CopyBitstreamFrom(
      kSampleFormatAc3, kStereoChannelLayout, kStereoChannels, kSampleRate,
      kFrames, kBitstreamData, kTimestamp);
  const uint8_t* initial_ptr = bitstream->bitstream_data().data();
  const base::TimeDelta initial_duration = bitstream->duration();

  bitstream->TrimStart(kTrimFrames);
  bitstream->TrimEnd(kTrimFrames);
  bitstream->TrimRange(0, kTrimFrames);
  EXPECT_EQ(kFrames, bitstream->frame_count());
  EXPECT_EQ(initial_duration, bitstream->duration());
  EXPECT_EQ(initial_ptr, bitstream->bitstream_data().data());
  EXPECT_EQ(bitstream->bitstream_data(), base::span(kBitstreamData));
}

TEST(AudioBufferTest, InterleavedAccessors) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr int kChannels = 2;
  constexpr int kFrames = 100;
  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CreateBuffer(
      kSampleFormatF32, kChannelLayout, kChannels, kSampleRate, kFrames);

  base::span<uint8_t> interleaved = buffer->interleaved_data();
  EXPECT_EQ(buffer->data_size(), interleaved.size());
  EXPECT_EQ(kChannels * kFrames * sizeof(float), interleaved.size());
}

template <typename SampleType>
void TestInterleavedDataCast(SampleFormat format) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr size_t kChannels = 2;
  constexpr int kFrames = 100;
  constexpr size_t kTotalSamples = kChannels * kFrames;

  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CreateBuffer(
      format, kChannelLayout, kChannels, kSampleRate, kFrames);

  // Write values through the mutable span accessor.
  base::span<SampleType> interleaved =
      buffer->interleaved_data_cast<SampleType>();
  EXPECT_EQ(kTotalSamples, interleaved.size());
  for (size_t i = 0; i < interleaved.size(); ++i) {
    interleaved[i] = static_cast<SampleType>(i);
  }

  // Verify the values through the const span accessor.
  base::span<const SampleType> const_interleaved =
      buffer->interleaved_data_cast<const SampleType>();
  EXPECT_EQ(kTotalSamples, const_interleaved.size());
  for (size_t i = 0; i < const_interleaved.size(); ++i) {
    EXPECT_EQ(static_cast<SampleType>(i), const_interleaved[i]);
  }
}

TEST(AudioBufferTest, InterleavedDataCast) {
  TestInterleavedDataCast<uint8_t>(kSampleFormatU8);
  TestInterleavedDataCast<int16_t>(kSampleFormatS16);
  TestInterleavedDataCast<int32_t>(kSampleFormatS32);
  TestInterleavedDataCast<int32_t>(kSampleFormatS24);
  TestInterleavedDataCast<float>(kSampleFormatF32);
}

TEST(AudioBufferTest, BitstreamAccessors) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr int kChannels = 2;
  constexpr int kFrames = 100;
  constexpr uint8_t kData[] = {0x01, 0x02, 0x03, 0x04};
  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CopyBitstreamFrom(
      kSampleFormatAc3, kChannelLayout, kChannels, kSampleRate, kFrames, kData,
      base::Microseconds(1));

  base::span<uint8_t> bitstream = buffer->bitstream_data();
  EXPECT_EQ(sizeof(kData), bitstream.size());
  EXPECT_EQ(sizeof(kData), buffer->data_size());
  EXPECT_EQ(bitstream, base::span(kData));
}

TEST(AudioBufferTest, FormatTypeCompatibility) {
  for (int i = 0; i <= SampleFormat::kMaxValue; ++i) {
    const auto format = static_cast<SampleFormat>(i);
    const bool is_u8 =
        format == kSampleFormatU8 || format == kSampleFormatPlanarU8;
    const bool is_s16 =
        format == kSampleFormatS16 || format == kSampleFormatPlanarS16;
    const bool is_s32 = format == kSampleFormatS32 ||
                        format == kSampleFormatPlanarS32 ||
                        format == kSampleFormatS24;
    const bool is_f32 =
        format == kSampleFormatF32 || format == kSampleFormatPlanarF32;

    EXPECT_EQ(is_u8, AudioBuffer::IsCompatibleSampleFormat<uint8_t>(format));
    EXPECT_EQ(is_u8,
              AudioBuffer::IsCompatibleSampleFormat<const uint8_t>(format));

    EXPECT_EQ(is_s16, AudioBuffer::IsCompatibleSampleFormat<int16_t>(format));
    EXPECT_EQ(is_s16,
              AudioBuffer::IsCompatibleSampleFormat<const int16_t>(format));

    EXPECT_EQ(is_s32, AudioBuffer::IsCompatibleSampleFormat<int32_t>(format));
    EXPECT_EQ(is_s32,
              AudioBuffer::IsCompatibleSampleFormat<const int32_t>(format));

    EXPECT_EQ(is_f32, AudioBuffer::IsCompatibleSampleFormat<float>(format));
    EXPECT_EQ(is_f32,
              AudioBuffer::IsCompatibleSampleFormat<const float>(format));

    // Unsupported types should always return false.
    EXPECT_FALSE(AudioBuffer::IsCompatibleSampleFormat<double>(format));
    EXPECT_FALSE(AudioBuffer::IsCompatibleSampleFormat<int64_t>(format));
  }
}

#if GTEST_HAS_DEATH_TEST
TEST(AudioBufferDeathTest, IncompatibleAccessors) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr size_t kChannels = 2;
  constexpr int kFrames = 100;
  constexpr uint8_t kData[] = {0x01, 0x02, 0x03, 0x04};

  // Planar buffer should disallow interleaved and bitstream accessors, and
  // planar_channel with out-of-bounds index.
  scoped_refptr<AudioBuffer> planar = AudioBuffer::CreateBuffer(
      kSampleFormatPlanarF32, kChannelLayout, kChannels, kSampleRate, kFrames);
  EXPECT_CHECK_DEATH(planar->interleaved_data());
  EXPECT_CHECK_DEATH(planar->bitstream_data());
  EXPECT_CHECK_DEATH(planar->planar_channel(kChannels));
  EXPECT_CHECK_DEATH(planar->planar_channel_cast<int16_t>(0));
  // Type mismatch even though sizes match (sizeof(int32_t) == sizeof(float)).
  EXPECT_CHECK_DEATH(planar->planar_channel_cast<int32_t>(0));
  EXPECT_CHECK_DEATH(planar->interleaved_data_cast<float>());

  // Interleaved buffer should disallow planar and bitstream accessors.
  scoped_refptr<AudioBuffer> interleaved = AudioBuffer::CreateBuffer(
      kSampleFormatF32, kChannelLayout, kChannels, kSampleRate, kFrames);
  EXPECT_CHECK_DEATH(interleaved->planar_data());
  EXPECT_CHECK_DEATH(interleaved->planar_channel(0));
  EXPECT_CHECK_DEATH(interleaved->bitstream_data());
  EXPECT_CHECK_DEATH(interleaved->interleaved_data_cast<int16_t>());
  // Type mismatch even though sizes match (sizeof(int32_t) == sizeof(float)).
  EXPECT_CHECK_DEATH(interleaved->interleaved_data_cast<int32_t>());
  EXPECT_CHECK_DEATH(interleaved->planar_channel_cast<float>(0));

  // Bitstream buffer should disallow planar and interleaved accessors.
  scoped_refptr<AudioBuffer> bitstream = AudioBuffer::CopyBitstreamFrom(
      kSampleFormatAc3, kChannelLayout, kChannels, kSampleRate, kFrames, kData,
      base::Microseconds(1));
  EXPECT_CHECK_DEATH(bitstream->interleaved_data());
  EXPECT_CHECK_DEATH(bitstream->planar_data());
  EXPECT_CHECK_DEATH(bitstream->planar_channel(0));

  // End-of-stream buffer should disallow all data accessors.
  scoped_refptr<AudioBuffer> eos = AudioBuffer::CreateEOSBuffer();
  EXPECT_CHECK_DEATH(eos->interleaved_data());
  EXPECT_CHECK_DEATH(eos->planar_data());
  EXPECT_CHECK_DEATH(eos->planar_channel(0));
  EXPECT_CHECK_DEATH(eos->bitstream_data());

  // Empty buffer should disallow all data accessors.
  scoped_refptr<AudioBuffer> empty = AudioBuffer::CreateEmptyBuffer(
      kChannelLayout, kChannels, kSampleRate, kFrames, base::TimeDelta());
  EXPECT_CHECK_DEATH(empty->interleaved_data());
  EXPECT_CHECK_DEATH(empty->planar_data());
  EXPECT_CHECK_DEATH(empty->planar_channel(0));
  EXPECT_CHECK_DEATH(empty->bitstream_data());

  // Reading PCM into a bitstream bus or bitstream into a PCM bus must crash.
  auto pcm_bus = AudioBus::Create(kChannels, kFrames);
  auto bitstream_bus = AudioBus::CreateBitstream(kChannels, kFrames);
  EXPECT_CHECK_DEATH(planar->ReadFrames(kFrames, 0, 0, bitstream_bus.get()));
  EXPECT_CHECK_DEATH(bitstream->ReadFrames(kFrames, 0, 0, pcm_bus.get()));
}

// Makes sure `CreateFromExternalMemory()` rejects buffers that are not aligned
// to the sample format's byte size.
TEST(AudioBufferDeathTest, CreateFromExternalMemoryMisaligned) {
  constexpr ChannelLayout kChannelLayout = CHANNEL_LAYOUT_STEREO;
  constexpr int kChannelCount = 2;
  constexpr int kFrameCount = 16;
  constexpr size_t kMisalignedOffset = 1;
  constexpr size_t kPayloadBytes = kChannelCount * kFrameCount * sizeof(float);

  alignas(float) std::array<uint8_t, kPayloadBytes + kMisalignedOffset>
      backing = {};
  const base::span<uint8_t> misaligned =
      base::span(backing).subspan(kMisalignedOffset);

  auto create_misaligned = [&](SampleFormat format) {
    return AudioBuffer::CreateFromExternalMemory(
        format, kChannelLayout, kChannelCount, kSampleRate, kFrameCount,
        kNoTimestamp,
        std::make_unique<AudioBuffer::ExternalMemory>(misaligned));
  };

  // Byte-sized and bitstream formats do not require multi-byte alignment.
  EXPECT_EQ(create_misaligned(kSampleFormatU8)->interleaved_data().data(),
            misaligned.data());
  EXPECT_EQ(create_misaligned(kSampleFormatIECDts)->bitstream_data().data(),
            misaligned.data());

  // Multi-byte interleaved and planar formats require sample alignment.
  EXPECT_CHECK_DEATH(create_misaligned(kSampleFormatS16));
  EXPECT_CHECK_DEATH(create_misaligned(kSampleFormatF32));
  EXPECT_CHECK_DEATH(create_misaligned(kSampleFormatPlanarF32));
}
#endif  // GTEST_HAS_DEATH_TEST

}  // namespace media
