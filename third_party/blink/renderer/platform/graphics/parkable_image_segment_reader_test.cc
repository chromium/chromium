// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <array>

#include "base/compiler_specific.h"
#include "base/containers/heap_array.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/task_environment.h"
#include "skia/ext/skia_utils_base.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/graphics/parkable_image.h"
#include "third_party/blink/renderer/platform/image-decoders/image_decoder_test_helpers.h"
#include "third_party/blink/renderer/platform/image-decoders/segment_reader.h"
#include "third_party/blink/renderer/platform/image-decoders/skia/segment_stream.h"
#include "third_party/skia/include/core/SkStream.h"

namespace blink {
namespace {
const char g_abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
const char g_123[] = "1234567890";
}  // namespace

class ParkableImageSegmentReaderTest : public testing::Test {
 protected:
  void ExpectFirstByte(SegmentReader* reader,
                       size_t position,
                       uint8_t expected) {
    auto data = reader->GetSomeData(position);
    ASSERT_FALSE(data.empty());
    EXPECT_EQ(data.front(), expected);
  }

 private:
  base::test::SingleThreadTaskEnvironment task_env_;
};

class ParkableImageSegmentReaderTraversalTest
    : public ParkableImageSegmentReaderTest,
      public testing::WithParamInterface<size_t> {
 protected:
  void CheckStream(bool fragmented) {
    constexpr size_t kBlockSize = 4096;
    const size_t block_count = GetParam();
    const size_t total_size = block_count * kBlockSize;
    auto expected = base::HeapArray<uint8_t>::Uninit(total_size);
    auto buffer = SharedBuffer::Create();
    auto image = ParkableImage::Create(fragmented ? kBlockSize : total_size);
    for (size_t block = 0; block < block_count; ++block) {
      auto bytes = expected.as_span().subspan(block * kBlockSize, kBlockSize);
      std::ranges::fill(bytes, static_cast<uint8_t>(block % 251));
      buffer->Append(bytes);
      image->Append(buffer.get(), image->size());
    }
    image->Freeze();
    auto reader = image->MakeROSnapshot();
    reader->LockData();
    base::ScopedClosureRunner unlock(
        base::BindOnce(&SegmentReader::UnlockData, reader));
    size_t position = 0;
    size_t segments = 0;
    while (position < total_size) {
      auto segment = reader->GetSomeData(position);
      ASSERT_EQ(segment.size(), fragmented ? kBlockSize : total_size);
      position += segment.size();
      ++segments;
    }
    EXPECT_EQ(segments, fragmented ? block_count : size_t{1});

    SegmentStream stream;
    stream.SetReader(reader);
    std::array<uint8_t, 8192> scratch;
    position = 0;
    while (position < total_size) {
      const size_t count = stream.read(scratch.data(), scratch.size());
      ASSERT_EQ(count, std::min(scratch.size(), total_size - position));
      EXPECT_EQ(expected.as_span().subspan(position, count),
                base::span(scratch).first(count));
      position += count;
    }
    EXPECT_TRUE(stream.isAtEnd());
    EXPECT_EQ(stream.read(scratch.data(), scratch.size()), 0u);
    ASSERT_TRUE(stream.seek(kBlockSize - 7));
    ASSERT_EQ(stream.read(scratch.data(), scratch.size()), scratch.size());
    EXPECT_EQ(expected.as_span().subspan(kBlockSize - 7, scratch.size()),
              base::span(scratch));
    ASSERT_TRUE(stream.rewind());
    ASSERT_EQ(stream.read(scratch.data(), scratch.size()), scratch.size());
    EXPECT_EQ(expected.as_span().first(scratch.size()), base::span(scratch));
  }
};

TEST_P(ParkableImageSegmentReaderTraversalTest, FragmentedStream) {
  CheckStream(true);
}

TEST_P(ParkableImageSegmentReaderTraversalTest, ContiguousStream) {
  CheckStream(false);
}

INSTANTIATE_TEST_SUITE_P(BlockCounts,
                         ParkableImageSegmentReaderTraversalTest,
                         testing::Values(512, 1024, 2048, 4096));

// There are also tests for SharedBufferSegmentReader located in
// ./fast_shared_buffer_reader_test.cc

TEST_F(ParkableImageSegmentReaderTest, Empty) {
  auto pi = ParkableImage::Create();
  ASSERT_EQ(pi->size(), 0u);  // ParkableImage is empty when created.

  auto segment_reader = pi->CreateSegmentReader();
  // ParkableImageSegmentReader is also empty when created.
  EXPECT_EQ(segment_reader->size(), 0u);
}

TEST_F(ParkableImageSegmentReaderTest, NonEmpty) {
  auto pi = ParkableImage::Create();
  ASSERT_EQ(pi->size(), 0u);  // ParkableImage is empty when created.

  pi->Append(
      SharedBuffer::Create(base::span_with_nul_from_cstring(g_abc)).get(), 0);
  ASSERT_EQ(pi->size(),
            sizeof(g_abc));  // ParkableImage is larger after Append.

  auto segment_reader = pi->CreateSegmentReader();

  // SegmentReader is the same size as ParkableImage.
  EXPECT_EQ(segment_reader->size(), sizeof(g_abc));
}

// Checks that |size()| returns the correct size, even after modyfying the
// underlying ParkableImage.
TEST_F(ParkableImageSegmentReaderTest, Append) {
  auto pi = ParkableImage::Create();
  ASSERT_EQ(pi->size(), 0u);  // ParkableImage is empty when created.

  const size_t shared_buffer_size = sizeof(g_123) / 2;
  pi->Append(SharedBuffer::Create(base::span_with_nul_from_cstring(g_123).first(
                                      shared_buffer_size))
                 .get(),
             0);
  ASSERT_EQ(pi->size(),
            shared_buffer_size);  // ParkableImage is larger after Append.

  auto segment_reader = pi->CreateSegmentReader();
  // ParkableImageSegmentReader is same size as ParkableImage when created.
  EXPECT_EQ(segment_reader->size(), shared_buffer_size);

  pi->Append(
      SharedBuffer::Create(base::span_with_nul_from_cstring(g_123)).get(),
      pi->size());
  ASSERT_EQ(pi->size(),
            sizeof(g_123));  // ParkableImage is larger after Append.

  // SegmentReader is the same size as before.
  EXPECT_EQ(segment_reader->size(), shared_buffer_size);
}

TEST_F(ParkableImageSegmentReaderTest, GetSomeData) {
  const size_t kDataSize = 3.5 * 4096;
  std::array<uint8_t, kDataSize> data;
  PrepareReferenceData(data);

  auto shared_buffer = SharedBuffer::Create();
  auto parkable_image = ParkableImage::Create(kDataSize);
  for (size_t pos = 0; pos < kDataSize; pos += 4096) {
    shared_buffer->Append(base::span(data).subspan(
        pos, std::min(static_cast<size_t>(4096), kDataSize - pos)));
    parkable_image->Append(shared_buffer.get(), parkable_image->size());
  }

  auto segment_reader = parkable_image->CreateSegmentReader();
  segment_reader->LockData();
  auto data_span = base::as_byte_span(data);

  size_t position = 0;
  for (base::span<const uint8_t> segment =
           segment_reader->GetSomeData(position);
       !segment.empty(); segment = segment_reader->GetSomeData(position)) {
    ASSERT_LE(position, data_span.size());
    ASSERT_LE(segment.size(), data_span.size() - position);
    EXPECT_EQ(data_span.subspan(position, segment.size()), segment);
    position += segment.size();
  }
  EXPECT_EQ(position, kDataSize);

  segment_reader->UnlockData();
}

TEST_F(ParkableImageSegmentReaderTest, GetAsSkData) {
  const size_t kDataSize = 3.5 * 4096;
  std::array<uint8_t, kDataSize> data;
  PrepareReferenceData(data);

  auto shared_buffer = SharedBuffer::Create();
  auto parkable_image = ParkableImage::Create(kDataSize);
  for (size_t pos = 0; pos < kDataSize; pos += 4096) {
    shared_buffer->Append(base::span(data).subspan(
        pos, std::min(static_cast<size_t>(4096), kDataSize - pos)));
    parkable_image->Append(shared_buffer.get(), parkable_image->size());
  }

  auto segment_reader = parkable_image->CreateSegmentReader();
  segment_reader->LockData();
  auto sk_data = segment_reader->GetAsSkData();
  auto sk_data_span = skia::as_byte_span(*sk_data);

  size_t position = 0;
  for (base::span<const uint8_t> segment =
           segment_reader->GetSomeData(position);
       !segment.empty(); segment = segment_reader->GetSomeData(position)) {
    ASSERT_LE(position, sk_data_span.size());
    ASSERT_LE(segment.size(), sk_data_span.size() - position);
    EXPECT_EQ(sk_data_span.subspan(position, segment.size()), segment);
    position += segment.size();
  }
  EXPECT_EQ(position, kDataSize);

  segment_reader->UnlockData();
}

TEST_F(ParkableImageSegmentReaderTest, GetAsSkDataLongLived) {
  const size_t kDataSize = 3.5 * 4096;
  std::array<uint8_t, kDataSize> data;
  PrepareReferenceData(data);

  auto shared_buffer = SharedBuffer::Create();
  auto parkable_image = ParkableImage::Create(kDataSize);
  shared_buffer->Append(base::span(data));
  parkable_image->Append(shared_buffer.get(), parkable_image->size());

  auto segment_reader = parkable_image->CreateSegmentReader();
  auto sk_data = segment_reader->GetAsSkData();

  // Make it so that |sk_data| is the only reference to the ParkableImage.
  segment_reader = nullptr;
  parkable_image = nullptr;

  EXPECT_EQ(base::span(data), skia::as_byte_span(*sk_data));
}

TEST_F(ParkableImageSegmentReaderTest, FragmentedSnapshotsAndNestedLocks) {
  constexpr size_t kBlockSize = 4096;
  auto buffer = SharedBuffer::Create();
  auto image = ParkableImage::Create(kBlockSize);
  std::array<uint8_t, kBlockSize> block;
  block.fill(0x11);
  buffer->Append(block);
  image->Append(buffer.get(), image->size());
  auto prefix = image->MakeROSnapshot();
  block.fill(0x22);
  buffer->Append(block);
  image->Append(buffer.get(), image->size());
  block.fill(0x33);
  buffer->Append(block);
  image->Append(buffer.get(), image->size());
  image->Freeze();
  auto complete = image->MakeROSnapshot();

  prefix->LockData();
  complete->LockData();
  complete->LockData();
  ExpectFirstByte(complete.get(), 2 * kBlockSize, 0x33);
  EXPECT_EQ(prefix->GetSomeData(kBlockSize - 1).size(), 1u);
  EXPECT_TRUE(prefix->GetSomeData(kBlockSize).empty());
  ExpectFirstByte(complete.get(), 0, 0x11);
  complete->UnlockData();
  ExpectFirstByte(complete.get(), kBlockSize, 0x22);
  prefix->UnlockData();
  ExpectFirstByte(complete.get(), 2 * kBlockSize, 0x33);
  EXPECT_TRUE(complete->GetSomeData(3 * kBlockSize).empty());
  ExpectFirstByte(complete.get(), 0, 0x11);
  complete->UnlockData();

  complete->LockData();
  EXPECT_EQ(complete->GetSomeData(kBlockSize - 1).size(), 1u);
  ExpectFirstByte(complete.get(), kBlockSize, 0x22);
  complete->UnlockData();
}

TEST_F(ParkableImageSegmentReaderTest, AppendWhileSnapshotIsLocked) {
  constexpr size_t kBlockSize = 4096;
  auto buffer = SharedBuffer::Create();
  auto image = ParkableImage::Create(kBlockSize);
  std::array<uint8_t, kBlockSize> block;
  block.fill(0x11);
  buffer->Append(block);
  image->Append(buffer.get(), image->size());
  std::array<uint8_t, 17> tail;
  tail.fill(0x22);
  buffer->Append(tail);
  image->Append(buffer.get(), image->size());
  auto prefix = image->MakeROSnapshot();
  prefix->LockData();
  base::ScopedClosureRunner unlock_prefix(
      base::BindOnce(&SegmentReader::UnlockData, prefix));
  EXPECT_EQ(prefix->GetSomeData(kBlockSize + 3).size(), 14u);

  block.fill(0x33);
  buffer->Append(block);
  image->Append(buffer.get(), image->size());
  EXPECT_EQ(prefix->GetSomeData(kBlockSize).size(), tail.size());
  ExpectFirstByte(prefix.get(), kBlockSize, 0x22);
  EXPECT_TRUE(prefix->GetSomeData(kBlockSize + tail.size()).empty());
  auto complete = image->MakeROSnapshot();
  complete->LockData();
  base::ScopedClosureRunner unlock_complete(
      base::BindOnce(&SegmentReader::UnlockData, complete));
  ExpectFirstByte(complete.get(), kBlockSize + tail.size(), 0x33);
  ExpectFirstByte(prefix.get(), 0, 0x11);
}

}  // namespace blink
