// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/mojo/common/media_type_converters.h"

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <memory>
#include <variant>
#include <vector>

#include "base/containers/span.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/decoder_buffer.h"
#include "media/base/decrypt_config.h"
#include "media/base/encryption_pattern.h"
#include "media/base/encryption_scheme.h"
#include "media/base/limits.h"
#include "media/base/sample_format.h"
#include "media/base/test_helpers.h"
#include "media/base/timestamp_constants.h"
#include "media/mojo/common/validation_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {

namespace {

void CompareBytes(base::span<const uint8_t> original_data,
                  base::span<const uint8_t> result_data) {
  EXPECT_FALSE(original_data.empty());
  EXPECT_EQ(original_data, result_data);
}

void CompareAudioBuffers(SampleFormat sample_format,
                         const AudioBuffer& original,
                         const AudioBuffer& result) {
  EXPECT_EQ(original.frame_count(), result.frame_count());
  EXPECT_EQ(original.timestamp(), result.timestamp());
  EXPECT_EQ(original.duration(), result.duration());
  EXPECT_EQ(original.sample_rate(), result.sample_rate());
  EXPECT_EQ(original.channel_count(), result.channel_count());
  EXPECT_EQ(original.channel_layout(), result.channel_layout());
  EXPECT_EQ(original.end_of_stream(), result.end_of_stream());

  if (IsBitstream(sample_format)) {
    CompareBytes(original.bitstream_data(), result.bitstream_data());
    return;
  }

  // Compare bytes in buffer.
  const size_t bytes_per_channel =
      original.frame_count() * SampleFormatToBytesPerChannel(sample_format);
  if (IsPlanar(sample_format)) {
    for (int i = 0; i < original.channel_count(); ++i) {
      CompareBytes(original.planar_channel(i).first(bytes_per_channel),
                   result.planar_channel(i).first(bytes_per_channel));
    }
    return;
  }

  DCHECK(IsInterleaved(sample_format)) << sample_format;
  const size_t interleaved_bytes = bytes_per_channel * original.channel_count();
  CompareBytes(original.interleaved_data().first(interleaved_bytes),
               result.interleaved_data().first(interleaved_bytes));
}

constexpr ChannelLayout kDefaultChannelLayout = CHANNEL_LAYOUT_STEREO;
constexpr int kDefaultChannelCount = 2;
constexpr int kDefaultSampleRate = 48000;

}  // namespace

TEST(MediaTypeConvertersTest, ConvertDecoderBuffer_Normal) {
  const uint8_t kData[] = "hello, world";
  const uint8_t kAlphaData[] = "sideshow bob";
  const auto kSpatialLayers = std::to_array<uint32_t>({36, 24, 36});
  const size_t kDataSize = std::size(kData);
  const size_t kSpatialLayersSize = std::size(kSpatialLayers);
  const size_t kSecureHandle = 42;

  // Original.
  scoped_refptr<DecoderBuffer> buffer(DecoderBuffer::CopyFrom(kData));
  buffer->set_timestamp(base::Milliseconds(123));
  buffer->set_duration(base::Milliseconds(456));
  buffer->set_discard_padding(DecoderBuffer::DiscardPadding(
      base::Milliseconds(5), base::Milliseconds(6)));
  buffer->WritableSideData().alpha_data =
      base::HeapArray<uint8_t>::CopiedFrom(kAlphaData);
  buffer->WritableSideData().spatial_layers.assign(
      kSpatialLayers.data(), base::span<const uint32_t>(kSpatialLayers)
                                 .subspan(kSpatialLayersSize)
                                 .data());
  buffer->WritableSideData().secure_handle = kSecureHandle;

  // Convert from and back.
  mojom::DecoderBufferPtr ptr(mojom::DecoderBuffer::From(*buffer));
  scoped_refptr<DecoderBuffer> result(ptr.To<scoped_refptr<DecoderBuffer>>());

  // Compare.
  // Note: We intentionally do not serialize the data section of the
  // DecoderBuffer; no need to check the data here.
  EXPECT_EQ(kDataSize, result->size());
  EXPECT_TRUE(result->side_data());
  EXPECT_TRUE(buffer->side_data()->Matches(*result->side_data()));
  EXPECT_EQ(buffer->timestamp(), result->timestamp());
  EXPECT_EQ(buffer->duration(), result->duration());
  EXPECT_EQ(buffer->is_key_frame(), result->is_key_frame());
  EXPECT_EQ(buffer->discard_padding(), result->discard_padding());

  // Both |buffer| and |result| are not encrypted.
  EXPECT_FALSE(buffer->decrypt_config());
  EXPECT_FALSE(result->decrypt_config());
}

TEST(MediaTypeConvertersTest, ConvertDecoderBuffer_HdrMetadata) {
  const uint8_t kData[] = "hello, world";
  scoped_refptr<DecoderBuffer> buffer(DecoderBuffer::CopyFrom(kData));

  gfx::HDRMetadata hdr_metadata;
  hdr_metadata.SetCLLI(
      skhdr::ContentLightLevelInformation::MakeUint16(1000, 400));
  buffer->WritableSideData().hdr_metadata = hdr_metadata;

  // 1. Test TypeConverter (Round-trip)
  mojom::DecoderBufferPtr ptr(mojom::DecoderBuffer::From(*buffer));
  scoped_refptr<DecoderBuffer> result(ptr.To<scoped_refptr<DecoderBuffer>>());

  ASSERT_TRUE(result->side_data());
  EXPECT_EQ(buffer->side_data()->hdr_metadata,
            result->side_data()->hdr_metadata);

  // 2. Test ValidateAndConvertMojoDecoderBuffer (Used in OOPVD)
  mojom::DecoderBufferPtr ptr2(mojom::DecoderBuffer::From(*buffer));
  scoped_refptr<DecoderBuffer> result2(
      ValidateAndConvertMojoDecoderBuffer(std::move(ptr2)));

  ASSERT_TRUE(result2->side_data());
  EXPECT_EQ(buffer->side_data()->hdr_metadata,
            result2->side_data()->hdr_metadata);
}

// Durations arrive from another process and must be validated before they
// reach DecoderBuffer::set_duration().
TEST(MediaTypeConvertersTest, ConvertDecoderBuffer_InvalidDuration) {
  for (const base::TimeDelta duration :
       {base::Microseconds(-1), kInfiniteDuration}) {
    SCOPED_TRACE(duration);
    auto data = mojom::DataDecoderBuffer::New();
    data->duration = duration;
    auto ptr = mojom::DecoderBuffer::NewData(std::move(data));
    EXPECT_FALSE(ptr.To<scoped_refptr<DecoderBuffer>>());
  }
}

TEST(MediaTypeConvertersTest, ConvertDecoderBuffer_UnknownDuration) {
  auto data = mojom::DataDecoderBuffer::New();
  data->duration = kNoTimestamp;
  auto ptr = mojom::DecoderBuffer::NewData(std::move(data));
  scoped_refptr<DecoderBuffer> result = ptr.To<scoped_refptr<DecoderBuffer>>();
  ASSERT_TRUE(result);
  EXPECT_EQ(kNoTimestamp, result->duration());
}

// Makes sure invalid `front_discard` / `back_discard` values arriving from
// another process are rejected by both the Mojo `TypeConverter` and
// `ValidateAndConvertMojoDecoderBuffer()`.
TEST(MediaTypeConvertersTest, ConvertDecoderBuffer_InvalidDiscardPadding) {
  constexpr base::TimeDelta kNegativeDiscard = base::Microseconds(-1);
  constexpr base::TimeDelta kPositiveBackDiscard = base::Microseconds(1);
  constexpr auto kInvalidCases = std::to_array<DecoderBuffer::DiscardPadding>({
      {kNegativeDiscard, base::TimeDelta()},
      {kNoTimestamp, base::TimeDelta()},
      {base::TimeDelta(), kNegativeDiscard},
      {base::TimeDelta(), kNoTimestamp},
      {base::TimeDelta(), kInfiniteDuration},
      {kInfiniteDuration, kPositiveBackDiscard},
      {kInfiniteDuration, kInfiniteDuration},
  });

  for (const auto& [front_discard, back_discard] : kInvalidCases) {
    SCOPED_TRACE(testing::Message()
                 << "front=" << front_discard << ", back=" << back_discard);

    auto side_data = mojom::DecoderBufferSideData::New();
    side_data->front_discard = front_discard;
    side_data->back_discard = back_discard;
    EXPECT_FALSE(side_data.To<std::unique_ptr<DecoderBufferSideData>>());

    auto data = mojom::DataDecoderBuffer::New();
    data->side_data = side_data.Clone();
    auto ptr = mojom::DecoderBuffer::NewData(std::move(data));
    EXPECT_FALSE(ptr.To<scoped_refptr<DecoderBuffer>>());

    EXPECT_FALSE(ValidateAndConvertMojoDecoderBuffer(std::move(ptr)));
  }
}

TEST(MediaTypeConvertersTest, ConvertDecoderBuffer_ValidDiscardPadding) {
  constexpr base::TimeDelta kFrontDiscard = base::Milliseconds(5);
  constexpr base::TimeDelta kBackDiscard = base::Milliseconds(6);
  constexpr auto kValidCases = std::to_array<DecoderBuffer::DiscardPadding>({
      {base::TimeDelta(), base::TimeDelta()},
      {kFrontDiscard, base::TimeDelta()},
      {base::TimeDelta(), kBackDiscard},
      {kFrontDiscard, kBackDiscard},
      {kInfiniteDuration, base::TimeDelta()},
  });

  for (const auto& expected_padding : kValidCases) {
    SCOPED_TRACE(testing::Message() << "front=" << expected_padding.first
                                    << ", back=" << expected_padding.second);

    auto data = mojom::DataDecoderBuffer::New();
    data->side_data = mojom::DecoderBufferSideData::New();
    data->side_data->front_discard = expected_padding.first;
    data->side_data->back_discard = expected_padding.second;
    auto ptr = mojom::DecoderBuffer::NewData(std::move(data));

    scoped_refptr<DecoderBuffer> result =
        ptr.To<scoped_refptr<DecoderBuffer>>();
    ASSERT_TRUE(result);
    EXPECT_EQ(expected_padding, result->discard_padding());

    scoped_refptr<DecoderBuffer> validated =
        ValidateAndConvertMojoDecoderBuffer(std::move(ptr));
    ASSERT_TRUE(validated);
    EXPECT_EQ(expected_padding, validated->discard_padding());
  }
}

TEST(MediaTypeConvertersTest, ConvertDecoderBuffer_EOS) {
  // Original.
  scoped_refptr<DecoderBuffer> buffer(DecoderBuffer::CreateEOSBuffer());

  // Convert from and back.
  mojom::DecoderBufferPtr ptr(mojom::DecoderBuffer::From(*buffer));
  scoped_refptr<DecoderBuffer> result(ptr.To<scoped_refptr<DecoderBuffer>>());

  // Compare.
  EXPECT_TRUE(result->end_of_stream());
}

TEST(MediaTypeConvertersTest, ConvertDecoderBuffer_EOS_Video_NextConfig) {
  // Original.
  auto buffer = DecoderBuffer::CreateEOSBuffer(TestVideoConfig::Normal());

  // Convert from and back.
  auto ptr = mojom::DecoderBuffer::From(*buffer);
  auto result = ptr.To<scoped_refptr<DecoderBuffer>>();

  // Compare.
  EXPECT_TRUE(result->end_of_stream());
  ASSERT_TRUE(result->next_config());
  EXPECT_TRUE(std::get<VideoDecoderConfig>(*result->next_config())
                  .Matches(TestVideoConfig::Normal()));
}

TEST(MediaTypeConvertersTest, ConvertDecoderBuffer_EOS_Audio_NextConfig) {
  // Original.
  auto buffer = DecoderBuffer::CreateEOSBuffer(TestAudioConfig::Normal());

  // Convert from and back.
  auto ptr = mojom::DecoderBuffer::From(*buffer);
  ASSERT_TRUE(ptr);
  auto result = ptr.To<scoped_refptr<DecoderBuffer>>();

  // Compare.
  EXPECT_TRUE(result->end_of_stream());
  ASSERT_TRUE(result->next_config());
  EXPECT_TRUE(std::get<AudioDecoderConfig>(*result->next_config())
                  .Matches(TestAudioConfig::Normal()));
}

TEST(MediaTypeConvertersTest, ConvertDecoderBuffer_KeyFrame) {
  const uint8_t kData[] = "hello, world";
  const size_t kDataSize = std::size(kData);

  // Original.
  scoped_refptr<DecoderBuffer> buffer(DecoderBuffer::CopyFrom(kData));
  buffer->set_is_key_frame(true);
  EXPECT_TRUE(buffer->is_key_frame());

  // Convert from and back.
  mojom::DecoderBufferPtr ptr(mojom::DecoderBuffer::From(*buffer));
  scoped_refptr<DecoderBuffer> result(ptr.To<scoped_refptr<DecoderBuffer>>());

  // Compare.
  // Note: We intentionally do not serialize the data section of the
  // DecoderBuffer; no need to check the data here.
  EXPECT_EQ(kDataSize, result->size());
  EXPECT_TRUE(result->is_key_frame());
}

TEST(MediaTypeConvertersTest, ConvertDecoderBuffer_CencEncryptedBuffer) {
  const uint8_t kData[] = "hello, world";
  const size_t kDataSize = std::size(kData);
  const char kKeyId[] = "00112233445566778899aabbccddeeff";
  const char kIv[] = "0123456789abcdef";

  std::vector<SubsampleEntry> subsamples = {SubsampleEntry(5, 8)};

  // Original.
  scoped_refptr<DecoderBuffer> buffer(DecoderBuffer::CopyFrom(kData));
  buffer->set_decrypt_config(
      DecryptConfig::CreateCencConfig(kKeyId, kIv, subsamples));

  // Convert from and back.
  mojom::DecoderBufferPtr ptr(mojom::DecoderBuffer::From(*buffer));
  scoped_refptr<DecoderBuffer> result(ptr.To<scoped_refptr<DecoderBuffer>>());

  // Compare.
  // Note: We intentionally do not serialize the data section of the
  // DecoderBuffer; no need to check the data here.
  EXPECT_EQ(kDataSize, result->size());
  EXPECT_TRUE(buffer->decrypt_config()->Matches(*result->decrypt_config()));

  // Test without DecryptConfig. This is used for clear buffer in an
  // encrypted stream.
  buffer->set_decrypt_config(nullptr);
  EXPECT_FALSE(buffer->decrypt_config());
  result =
      mojom::DecoderBuffer::From(*buffer).To<scoped_refptr<DecoderBuffer>>();
  EXPECT_FALSE(result->decrypt_config());
}

TEST(MediaTypeConvertersTest, ConvertDecoderBuffer_CbcsEncryptedBuffer) {
  const uint8_t kData[] = "hello, world";
  const size_t kDataSize = std::size(kData);
  const char kKeyId[] = "00112233445566778899aabbccddeeff";
  const char kIv[] = "0123456789abcdef";

  std::vector<SubsampleEntry> subsamples = {SubsampleEntry(5, 8)};

  auto pattern = EncryptionPattern::Create(1, 2);

  // Original.
  scoped_refptr<DecoderBuffer> buffer(DecoderBuffer::CopyFrom(kData));
  buffer->set_decrypt_config(
      DecryptConfig::CreateCbcsConfig(kKeyId, kIv, subsamples, pattern));

  // Convert from and back.
  mojom::DecoderBufferPtr ptr(mojom::DecoderBuffer::From(*buffer));
  scoped_refptr<DecoderBuffer> result(ptr.To<scoped_refptr<DecoderBuffer>>());

  // Compare.
  // Note: We intentionally do not serialize the data section of the
  // DecoderBuffer; no need to check the data here.
  EXPECT_EQ(kDataSize, result->size());
  EXPECT_TRUE(buffer->decrypt_config()->Matches(*result->decrypt_config()));

  // Test without DecryptConfig. This is used for clear buffer in an
  // encrypted stream.
  buffer->set_decrypt_config(nullptr);
  EXPECT_FALSE(buffer->decrypt_config());
  result =
      mojom::DecoderBuffer::From(*buffer).To<scoped_refptr<DecoderBuffer>>();
  EXPECT_FALSE(result->decrypt_config());
}

TEST(MediaTypeConvertersTest, ConvertAudioBuffer_EOS) {
  // Original.
  scoped_refptr<AudioBuffer> buffer(AudioBuffer::CreateEOSBuffer());

  // Convert to mojom and verify we took the EOS early return (`timestamp`
  // stays zero rather than `kNoTimestamp`).
  mojom::AudioBufferPtr ptr(mojom::AudioBuffer::From(*buffer));
  ASSERT_TRUE(ptr);
  EXPECT_TRUE(ptr->end_of_stream);
  EXPECT_EQ(ptr->timestamp, base::TimeDelta());

  // Round-trip through Mojo wire serialization to validate default-initialized
  // fields, then convert back.
  std::vector<uint8_t> serialized = mojom::AudioBuffer::Serialize(&ptr);
  mojom::AudioBufferPtr deserialized_ptr;
  ASSERT_TRUE(mojom::AudioBuffer::Deserialize(serialized, &deserialized_ptr));

  scoped_refptr<AudioBuffer> result(
      deserialized_ptr.To<scoped_refptr<AudioBuffer>>());
  ASSERT_TRUE(result);
  EXPECT_TRUE(result->end_of_stream());
}

TEST(MediaTypeConvertersTest, ConvertAudioBuffer_MONO) {
  // Original.
  const ChannelLayout kChannelLayout = CHANNEL_LAYOUT_MONO;
  const int kSampleRate = 48000;
  scoped_refptr<AudioBuffer> buffer = MakeAudioBuffer<uint8_t>(
      kSampleFormatU8, kChannelLayout,
      ChannelLayoutToChannelCount(kChannelLayout), kSampleRate, 1, 1,
      kSampleRate / 100, base::TimeDelta());

  // Convert to and back.
  mojom::AudioBufferPtr ptr(mojom::AudioBuffer::From(*buffer));
  scoped_refptr<AudioBuffer> result(ptr.To<scoped_refptr<AudioBuffer>>());

  // Compare.
  CompareAudioBuffers(kSampleFormatU8, *buffer, *result);
}

TEST(MediaTypeConvertersTest, ConvertAudioBuffer_FLOAT) {
  // Original.
  const ChannelLayout kChannelLayout = CHANNEL_LAYOUT_4_0;
  const int kSampleRate = 48000;
  const base::TimeDelta start_time = base::Seconds(1000.0);
  scoped_refptr<AudioBuffer> buffer = MakeAudioBuffer<float>(
      kSampleFormatPlanarF32, kChannelLayout,
      ChannelLayoutToChannelCount(kChannelLayout), kSampleRate, 0.0f, 1.0f,
      kSampleRate / 10, start_time);
  // Convert to and back.
  mojom::AudioBufferPtr ptr(mojom::AudioBuffer::From(*buffer));
  scoped_refptr<AudioBuffer> result(ptr.To<scoped_refptr<AudioBuffer>>());

  // Compare.
  CompareAudioBuffers(kSampleFormatPlanarF32, *buffer, *result);
}

TEST(MediaTypeConvertersTest, ConvertAudioBuffer_PlanarWithChannelPadding) {
  constexpr int kFrameCount = 3;
  constexpr size_t kPayloadSize =
      kDefaultChannelCount * kFrameCount *
      SampleFormatToBytesPerChannel(kSampleFormatPlanarF32);
  const base::TimeDelta start_time = base::Seconds(1000.0);
  scoped_refptr<AudioBuffer> buffer = MakeAudioBuffer<float>(
      kSampleFormatPlanarF32, kDefaultChannelLayout, kDefaultChannelCount,
      kDefaultSampleRate, 0.0f, 1.0f, kFrameCount, start_time);

  mojom::AudioBufferPtr ptr(mojom::AudioBuffer::From(*buffer));

  // Planar channels are serialized compactly without inter-channel alignment
  // padding.
  EXPECT_EQ(ptr->data.size(), kPayloadSize);

  scoped_refptr<AudioBuffer> result(ptr.To<scoped_refptr<AudioBuffer>>());
  CompareAudioBuffers(kSampleFormatPlanarF32, *buffer, *result);
}

TEST(MediaTypeConvertersTest, ConvertAudioBuffer_Trimmed) {
  // Trimming an AudioBuffer reduces its frame count, but its underlying memory
  // allocation might remain larger. The serialization process must only copy
  // the valid, trimmed data.
  constexpr int kFrames = 100;
  constexpr int kTrimFrames = 20;
  scoped_refptr<AudioBuffer> buffer = MakeAudioBuffer<float>(
      kSampleFormatPlanarF32, kDefaultChannelLayout, kDefaultChannelCount,
      kDefaultSampleRate, 0.0f, 1.0f, kFrames, base::TimeDelta());
  buffer->TrimEnd(kTrimFrames);

  mojom::AudioBufferPtr ptr(mojom::AudioBuffer::From(*buffer));
  EXPECT_EQ(ptr->frame_count, buffer->frame_count());
  EXPECT_EQ(ptr->data.size(),
            static_cast<size_t>(kDefaultChannelCount * buffer->frame_count()) *
                sizeof(float));

  scoped_refptr<AudioBuffer> result(ptr.To<scoped_refptr<AudioBuffer>>());
  CompareAudioBuffers(kSampleFormatPlanarF32, *buffer, *result);
}

TEST(MediaTypeConvertersTest, ConvertAudioBuffer_Bitstream) {
  constexpr int kFrameCount = 100;
  const uint8_t kFakeBitstreamData[] = {0x0b, 0x77, 0x01, 0x02, 0x03, 0x04};

  scoped_refptr<AudioBuffer> buffer = AudioBuffer::CopyBitstreamFrom(
      kSampleFormatAc3, kDefaultChannelLayout, kDefaultChannelCount,
      kDefaultSampleRate, kFrameCount, kFakeBitstreamData, base::Seconds(1.0));

  mojom::AudioBufferPtr ptr(mojom::AudioBuffer::From(*buffer));
  EXPECT_EQ(base::as_byte_span(ptr->data), base::span(kFakeBitstreamData));

  scoped_refptr<AudioBuffer> result(ptr.To<scoped_refptr<AudioBuffer>>());
  ASSERT_TRUE(result);
  CompareAudioBuffers(kSampleFormatAc3, *buffer, *result);
}

TEST(MediaTypeConvertersTest, ConvertAudioBuffer_DISCRETE) {
  // Original.
  const ChannelLayout kChannelLayout = CHANNEL_LAYOUT_DISCRETE;
  const int kChannelCount = 12;
  const int kSampleRate = 48000;
  const base::TimeDelta start_time = base::Seconds(1000.0);
  scoped_refptr<AudioBuffer> buffer = MakeAudioBuffer<float>(
      kSampleFormatPlanarF32, kChannelLayout, kChannelCount, kSampleRate, 0.0f,
      1.0f, kSampleRate / 10, start_time);
  // Convert to and back.
  mojom::AudioBufferPtr ptr(mojom::AudioBuffer::From(*buffer));
  scoped_refptr<AudioBuffer> result(ptr.To<scoped_refptr<AudioBuffer>>());

  // Compare.
  CompareAudioBuffers(kSampleFormatPlanarF32, *buffer, *result);
}

// This test ensures that a `mojom::DecoderBuffer` with maliciously oversized
// subsamples is correctly rejected during conversion to a C++ `DecoderBuffer`,
// resulting in a `nullptr` return.
TEST(MediaTypeConvertersTest, RejectOOBSubsample) {
  const size_t kDataSize = 100;
  auto buffer = base::MakeRefCounted<DecoderBuffer>(kDataSize);

  std::vector<SubsampleEntry> subsamples;
  // Set a malicious DecryptConfig with subsamples larger than data size
  subsamples.push_back(SubsampleEntry(50, 500));

  buffer->set_decrypt_config(DecryptConfig::CreateCencConfig(
      "key_id", "0123456789abcdef", subsamples));

  // Convert to Mojom
  mojom::DecoderBufferPtr mojo_buffer = mojom::DecoderBuffer::From(*buffer);

  // Convert back to DecoderBuffer
  scoped_refptr<DecoderBuffer> converted_buffer =
      mojo_buffer.To<scoped_refptr<DecoderBuffer>>();

  EXPECT_FALSE(converted_buffer);
}

TEST(MediaTypeConvertersTest, ConvertDecryptConfig_RejectsUnboundedSubsamples) {
  media::mojom::DecryptConfigPtr mojo_decrypt_config(
      media::mojom::DecryptConfig::New());
  mojo_decrypt_config->key_id = "key_id";
  mojo_decrypt_config->iv = "0123456789abcdef";
  mojo_decrypt_config->encryption_scheme = media::EncryptionScheme::kCenc;
  mojo_decrypt_config->subsamples.resize(
      media::limits::kMaxSubsamplesPerBuffer + 1);

  std::unique_ptr<media::DecryptConfig> decrypt_config =
      mojo_decrypt_config.To<std::unique_ptr<media::DecryptConfig>>();

  EXPECT_FALSE(decrypt_config);
}

TEST(MediaTypeConvertersTest, ConvertAudioBuffer_BitstreamEmptyData) {
  auto ptr = mojom::AudioBuffer::New();
  ptr->sample_format = SampleFormat::kSampleFormatAc3;
  ptr->channel_layout_config = ChannelLayoutConfig::Stereo();
  ptr->sample_rate = 48000;
  ptr->frame_count = 100;
  // Explicitly provide empty data for a bitstream buffer.
  ptr->data = std::vector<uint8_t>();

  auto result = ptr.To<scoped_refptr<AudioBuffer>>();
  // Bitstream buffers with empty data should be replaced with EOS.
  ASSERT_TRUE(result);
  EXPECT_TRUE(result->end_of_stream());
}

}  // namespace media
