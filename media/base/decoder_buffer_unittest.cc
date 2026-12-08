// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/decoder_buffer.h"

#include <stdint.h>

#include <memory>
#include <variant>

#include "base/compiler_specific.h"
#include "base/containers/heap_array.h"
#include "base/containers/span.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/unsafe_shared_memory_region.h"
#include "base/not_fatal_until.h"
#include "base/strings/string_util.h"
#include "base/test/gtest_util.h"
#include "build/build_config.h"
#include "media/base/test_data_util.h"
#include "media/base/test_helpers.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {

TEST(DecoderBufferTest, Constructors) {
  auto buffer = base::MakeRefCounted<DecoderBuffer>(0);
  auto buffer_span = base::span(*buffer);
  EXPECT_FALSE(buffer_span.data());
  EXPECT_EQ(0u, buffer_span.size());
  EXPECT_TRUE(buffer_span.empty());
  EXPECT_EQ(buffer_span, base::span<const uint8_t>());
  EXPECT_FALSE(buffer->end_of_stream());
  EXPECT_FALSE(buffer->is_key_frame());

  const size_t kTestSize = 10;
  auto buffer3 = base::MakeRefCounted<DecoderBuffer>(kTestSize);
  ASSERT_TRUE(buffer3.get());
  EXPECT_EQ(kTestSize, buffer3->size());
  EXPECT_FALSE(buffer3->empty());
}

TEST(DecoderBufferTest, CreateEOSBuffer) {
  auto buffer = DecoderBuffer::CreateEOSBuffer();
  EXPECT_TRUE(buffer->end_of_stream());
  EXPECT_FALSE(buffer->next_config());

  buffer = DecoderBuffer::CreateEOSBuffer(TestAudioConfig::Normal());
  EXPECT_TRUE(buffer->end_of_stream());
  ASSERT_TRUE(buffer->next_config());
  {
    auto config = buffer->next_config().value();
    auto* ac = std::get_if<AudioDecoderConfig>(&config);
    ASSERT_TRUE(ac);
    EXPECT_TRUE(ac->Matches(TestAudioConfig::Normal()));
  }

  buffer = DecoderBuffer::CreateEOSBuffer(TestVideoConfig::Normal());
  EXPECT_TRUE(buffer->end_of_stream());
  ASSERT_TRUE(buffer->next_config());
  {
    auto config = buffer->next_config().value();
    auto* vc = std::get_if<VideoDecoderConfig>(&config);
    ASSERT_TRUE(vc);
    EXPECT_TRUE(vc->Matches(TestVideoConfig::Normal()));
  }
}

TEST(DecoderBufferTest, CopyFrom) {
  const uint8_t kData[] = "hello";
  const size_t kDataSize = std::size(kData);

  scoped_refptr<DecoderBuffer> buffer2(DecoderBuffer::CopyFrom(kData));
  auto buffer_span2 = base::span(*buffer2);
  ASSERT_TRUE(buffer2.get());
  EXPECT_NE(kData, buffer_span2.data());
  EXPECT_EQ(buffer_span2.size(), kDataSize);
  EXPECT_EQ(buffer_span2, base::span(kData));
  EXPECT_FALSE(buffer2->end_of_stream());
  EXPECT_FALSE(buffer2->is_key_frame());
}

TEST(DecoderBufferTest, FromArray) {
  const uint8_t kData[] = "hello";
  const size_t kDataSize = std::size(kData);
  auto ptr = base::HeapArray<uint8_t>::CopiedFrom(kData);
  auto buffer = DecoderBuffer::FromArray(std::move(ptr));
  ASSERT_TRUE(buffer.get());
  EXPECT_EQ(buffer->size(), kDataSize);
  EXPECT_EQ(base::span(*buffer), base::span(kData));
  EXPECT_FALSE(buffer->end_of_stream());
  EXPECT_FALSE(buffer->is_key_frame());
}

TEST(DecoderBufferTest, FromPlatformSharedMemoryRegion) {
  const uint8_t kData[] = "hello";
  const size_t kDataSize = std::size(kData);

  auto region = base::UnsafeSharedMemoryRegion::Create(kDataSize);
  auto mapping = region.Map();
  ASSERT_TRUE(mapping.IsValid());
  base::span(mapping).copy_from(kData);

  scoped_refptr<DecoderBuffer> buffer(
      DecoderBuffer::FromSharedMemoryRegion(std::move(region), 0, kDataSize));
  ASSERT_TRUE(buffer.get());
  EXPECT_EQ(buffer->size(), kDataSize);
  EXPECT_EQ(base::span(*buffer), base::span(kData));
  EXPECT_FALSE(buffer->end_of_stream());
  EXPECT_FALSE(buffer->is_key_frame());
}

TEST(DecoderBufferTest, FromPlatformSharedMemoryRegion_Unaligned) {
  const uint8_t kData[] = "XXXhello";
  const size_t kDataSize = std::size(kData);
  const size_t kDataOffset = 3;

  auto region = base::UnsafeSharedMemoryRegion::Create(kDataSize);
  auto mapping = region.Map();
  ASSERT_TRUE(mapping.IsValid());
  base::span(mapping).copy_from(kData);

  scoped_refptr<DecoderBuffer> buffer(DecoderBuffer::FromSharedMemoryRegion(
      std::move(region), kDataOffset, kDataSize - kDataOffset));
  ASSERT_TRUE(buffer.get());
  EXPECT_EQ(buffer->size(), kDataSize - kDataOffset);
  EXPECT_EQ(base::span(*buffer), base::span(kData).subspan(kDataOffset));
  EXPECT_FALSE(buffer->end_of_stream());
  EXPECT_FALSE(buffer->is_key_frame());
}

TEST(DecoderBufferTest, FromPlatformSharedMemoryRegion_ZeroSize) {
  const uint8_t kData[] = "hello";
  const size_t kDataSize = std::size(kData);

  auto region = base::UnsafeSharedMemoryRegion::Create(kDataSize);
  auto mapping = region.Map();
  ASSERT_TRUE(mapping.IsValid());
  base::span(mapping).copy_from(kData);

  scoped_refptr<DecoderBuffer> buffer(
      DecoderBuffer::FromSharedMemoryRegion(std::move(region), 0, 0));
  ASSERT_FALSE(buffer.get());
}

TEST(DecoderBufferTest, FromSharedMemoryRegion) {
  const uint8_t kData[] = "hello";
  const size_t kDataSize = std::size(kData);

  auto mapping_region = base::ReadOnlySharedMemoryRegion::Create(kDataSize);
  ASSERT_TRUE(mapping_region.IsValid());
  base::span(mapping_region.mapping).copy_from(kData);

  scoped_refptr<DecoderBuffer> buffer(DecoderBuffer::FromSharedMemoryRegion(
      std::move(mapping_region.region), 0, kDataSize));
  ASSERT_TRUE(buffer.get());
  EXPECT_EQ(buffer->size(), kDataSize);
  EXPECT_EQ(base::span(*buffer), base::span(kData));
  EXPECT_FALSE(buffer->end_of_stream());
  EXPECT_FALSE(buffer->is_key_frame());
}

TEST(DecoderBufferTest, FromSharedMemoryRegion_Unaligned) {
  const uint8_t kData[] = "XXXhello";
  const size_t kDataSize = std::size(kData);
  const size_t kDataOffset = 3;

  auto mapping_region = base::ReadOnlySharedMemoryRegion::Create(kDataSize);
  ASSERT_TRUE(mapping_region.IsValid());
  base::span(mapping_region.mapping).copy_from(kData);

  scoped_refptr<DecoderBuffer> buffer(DecoderBuffer::FromSharedMemoryRegion(
      std::move(mapping_region.region), kDataOffset, kDataSize - kDataOffset));

  ASSERT_TRUE(buffer.get());
  EXPECT_EQ(buffer->size(), kDataSize - kDataOffset);
  EXPECT_EQ(base::span(*buffer), base::span(kData).subspan(kDataOffset));
  EXPECT_FALSE(buffer->end_of_stream());
  EXPECT_FALSE(buffer->is_key_frame());
}

TEST(DecoderBufferTest, FromSharedMemoryRegion_ZeroSize) {
  const uint8_t kData[] = "hello";
  const size_t kDataSize = std::size(kData);

  auto mapping_region = base::ReadOnlySharedMemoryRegion::Create(kDataSize);
  base::span(mapping_region.mapping).copy_from(kData);

  scoped_refptr<DecoderBuffer> buffer(DecoderBuffer::FromSharedMemoryRegion(
      std::move(mapping_region.region), 0, 0));

  ASSERT_FALSE(buffer.get());
}

TEST(DecoderBufferTest, FromExternalMemory) {
  static constexpr uint8_t kData[] = "hello";
  static constexpr base::span<const uint8_t> kDataSpan(kData);

  const auto buffer = DecoderBuffer::FromExternalMemory(
      std::make_unique<ExternalMemoryAdapterForTesting>(kDataSpan));
  ASSERT_TRUE(buffer.get());
  EXPECT_EQ(buffer->size(), kDataSpan.size());
  EXPECT_EQ(base::span(*buffer), kDataSpan);
  EXPECT_FALSE(buffer->end_of_stream());
  EXPECT_FALSE(buffer->is_key_frame());
}

TEST(DecoderBufferTest, ReadingWriting) {
  const uint8_t kData[] = "hello";
  const size_t kDataSize = std::size(kData);

  auto buffer = base::MakeRefCounted<DecoderBuffer>(kDataSize);
  ASSERT_TRUE(buffer.get());

  uint8_t* data = buffer->writable_data();
  ASSERT_TRUE(data);
  ASSERT_EQ(kDataSize, buffer->size());
  UNSAFE_TODO(base::span(data, buffer->size())).copy_from(kData);
  const uint8_t* read_only_data = base::span(*buffer).data();
  ASSERT_EQ(data, read_only_data);
  EXPECT_EQ(base::span(*buffer), base::span(kData));
  EXPECT_FALSE(buffer->end_of_stream());
}

TEST(DecoderBufferTest, DecryptConfig) {
  auto buffer = base::MakeRefCounted<DecoderBuffer>(0);
  EXPECT_FALSE(buffer->decrypt_config());

  const char kKeyId[] = "key id";
  const char kIv[] = "0123456789abcdef";
  std::vector<SubsampleEntry> subsamples;
  subsamples.push_back(SubsampleEntry(10, 5));
  subsamples.push_back(SubsampleEntry(15, 7));

  std::unique_ptr<DecryptConfig> decrypt_config =
      DecryptConfig::CreateCencConfig(kKeyId, kIv, subsamples);

  buffer->set_decrypt_config(
      DecryptConfig::CreateCencConfig(kKeyId, kIv, subsamples));

  EXPECT_TRUE(buffer->decrypt_config());
  EXPECT_TRUE(buffer->decrypt_config()->Matches(*decrypt_config));
}

TEST(DecoderBufferTest, IsKeyFrame) {
  auto buffer = base::MakeRefCounted<DecoderBuffer>(0);
  EXPECT_FALSE(buffer->is_key_frame());

  buffer->set_is_key_frame(false);
  EXPECT_FALSE(buffer->is_key_frame());

  buffer->set_is_key_frame(true);
  EXPECT_TRUE(buffer->is_key_frame());
}

TEST(DecoderBufferTest, SideData) {
  auto buffer = base::MakeRefCounted<DecoderBuffer>(0);
  EXPECT_FALSE(buffer->side_data());

  constexpr uint64_t kSecureHandle = 42;
  const std::vector<uint32_t> kSpatialLayers = {1, 2, 3};
  const std::vector<uint8_t> kAlphaData = {9, 8, 7};
  const std::vector<uint8_t> kAgtmData = {0x00, 0x80, 0x07, 0xd0};

  buffer->WritableSideData().secure_handle = kSecureHandle;
  buffer->WritableSideData().spatial_layers = kSpatialLayers;
  buffer->WritableSideData().alpha_data =
      base::HeapArray<uint8_t>::CopiedFrom(kAlphaData);
  buffer->WritableSideData().hdr_metadata.SetSerializedAgtm(kAgtmData);
  EXPECT_TRUE(buffer->side_data());
  EXPECT_EQ(buffer->side_data()->secure_handle, kSecureHandle);
  EXPECT_EQ(buffer->side_data()->spatial_layers, kSpatialLayers);
  EXPECT_EQ(buffer->side_data()->alpha_data.as_span(), base::span(kAlphaData));
  EXPECT_TRUE(buffer->side_data()->hdr_metadata.HasAgtm());

  auto cloned_side_data = buffer->side_data()->Clone();

  EXPECT_EQ(buffer->side_data()->secure_handle,
            cloned_side_data->secure_handle);
  EXPECT_EQ(buffer->side_data()->spatial_layers,
            cloned_side_data->spatial_layers);
  EXPECT_EQ(buffer->side_data()->alpha_data.as_span(),
            cloned_side_data->alpha_data.as_span());
  ASSERT_TRUE(buffer->side_data()->hdr_metadata.HasAgtm());
  EXPECT_EQ(buffer->side_data()->hdr_metadata.GetAgtm().fHdrReferenceWhite,
            400.f);

  buffer->set_side_data(nullptr);
  EXPECT_FALSE(buffer->side_data());
}

TEST(DecoderBufferTest, IsEncrypted) {
  auto buffer = base::MakeRefCounted<DecoderBuffer>(0);
  EXPECT_FALSE(buffer->is_encrypted());

  const char kKeyId[] = "key id";
  const char kIv[] = "0123456789abcdef";
  std::vector<SubsampleEntry> subsamples;
  subsamples.emplace_back(10, 5);
  subsamples.emplace_back(15, 7);

  std::unique_ptr<DecryptConfig> decrypt_config =
      DecryptConfig::CreateCencConfig(kKeyId, kIv, subsamples);

  buffer->set_decrypt_config(
      DecryptConfig::CreateCencConfig(kKeyId, kIv, subsamples));

  EXPECT_TRUE(buffer->is_encrypted());
}

TEST(DecoderBufferTest, CopyMetadataClearBufferFrom) {
  auto src = base::MakeRefCounted<DecoderBuffer>(10);
  src->set_timestamp(base::Microseconds(123));
  src->set_duration(base::Microseconds(456));
  src->set_is_key_frame(true);
  src->WritableSideData().secure_handle = 42;
  ASSERT_EQ(src->decrypt_config(), nullptr);

  auto dst = base::MakeRefCounted<DecoderBuffer>(5);
  dst->CopyMetadataClearBufferFrom(*src);
  ASSERT_EQ(dst->decrypt_config(), nullptr);
  EXPECT_TRUE(dst->MatchesMetadataForTesting(*src));

  // Test that side_data is cleared if source doesn't have it.
  auto src_no_side_data = base::MakeRefCounted<DecoderBuffer>(10);
  dst->CopyMetadataClearBufferFrom(*src_no_side_data);
  EXPECT_FALSE(dst->side_data());

  // Test that decrypt_config is NOT copied.
  auto src_encrypted = base::MakeRefCounted<DecoderBuffer>(10);
  src_encrypted->set_decrypt_config(
      DecryptConfig::CreateCencConfig("key_id", "0123456789abcdef", {}));
  auto dst_clear = base::MakeRefCounted<DecoderBuffer>(5);
  dst_clear->CopyMetadataClearBufferFrom(*src_encrypted);
  EXPECT_EQ(dst_clear->decrypt_config(), nullptr);
  src_encrypted->set_decrypt_config(nullptr);
  EXPECT_TRUE(dst_clear->MatchesMetadataForTesting(*src_encrypted));

  // Test that copying to a destination with decrypt_config triggers CHECK.
  auto dst_encrypted = base::MakeRefCounted<DecoderBuffer>(5);
  dst_encrypted->set_decrypt_config(
      DecryptConfig::CreateCencConfig("key_id", "0123456789abcdef", {}));
  EXPECT_CHECK_DEATH(dst_encrypted->CopyMetadataClearBufferFrom(*src));

  // Test that EOS buffers cannot be used as source or destination.
  auto src_eos = DecoderBuffer::CreateEOSBuffer();
  auto dst_eos = DecoderBuffer::CreateEOSBuffer();
  EXPECT_CHECK_DEATH(dst_eos->CopyMetadataClearBufferFrom(*src_eos));
  EXPECT_CHECK_DEATH(dst->CopyMetadataClearBufferFrom(*src_eos));
  EXPECT_CHECK_DEATH(dst_eos->CopyMetadataClearBufferFrom(*src));
}

TEST(DecoderBufferTest, SetDuration) {
  auto buffer = base::MakeRefCounted<DecoderBuffer>(0);
  buffer->set_duration(kNoTimestamp);
  EXPECT_EQ(kNoTimestamp, buffer->duration());
  buffer->set_duration(base::TimeDelta());
  EXPECT_EQ(base::TimeDelta(), buffer->duration());
  constexpr base::TimeDelta kDuration = base::Milliseconds(20);
  buffer->set_duration(kDuration);
  EXPECT_EQ(kDuration, buffer->duration());

  // Invalid durations are programming errors. Callers must validate untrusted
  // input before calling set_duration().
  EXPECT_CHECK_DEATH(buffer->set_duration(base::Microseconds(-1)),
                     base::NotFatalUntil::M164);
  EXPECT_CHECK_DEATH(buffer->set_duration(kInfiniteDuration),
                     base::NotFatalUntil::M164);
}

}  // namespace media
