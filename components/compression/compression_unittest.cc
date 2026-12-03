// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/compression/compression.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/fuzztest/src/fuzztest/fuzztest.h"
#include "third_party/zlib/google/compression_utils_portable.h"

namespace compression {
namespace {

std::optional<std::vector<uint8_t>> ZlibDeflate(
    base::span<const uint8_t> input) {
  uLongf compressed_size = compressBound(input.size());
  std::vector<uint8_t> compressed(compressed_size);
  uint8_t empty_in = 0;
  const Bytef* src = input.empty() ? &empty_in : input.data();
  if (zlib_internal::CompressHelper(
          zlib_internal::ZRAW, compressed.data(), &compressed_size, src,
          input.size(), Z_DEFAULT_COMPRESSION,
          /*malloc_fn=*/nullptr, /*free_fn=*/nullptr) != Z_OK) {
    return std::nullopt;
  }
  compressed.resize(compressed_size);
  return compressed;
}

std::optional<std::vector<uint8_t>> ZlibInflate(base::span<const uint8_t> data,
                                                size_t max_uncompressed_size) {
  std::vector<uint8_t> output(std::max<size_t>(max_uncompressed_size, 1));
  uLongf uncompressed_size = max_uncompressed_size;
  uint8_t empty_in = 0;
  const Bytef* src = data.empty() ? &empty_in : data.data();
  if (zlib_internal::UncompressHelper(zlib_internal::ZRAW, output.data(),
                                      &uncompressed_size, src,
                                      data.size()) != Z_OK) {
    return std::nullopt;
  }
  output.resize(uncompressed_size);
  return output;
}

TEST(DeflateTest, DeflateAndInflate) {
  const std::vector<uint8_t> input = {0x01, 0x01, 0x01, 0x02, 0x02, 0x02};

  auto compressed = Deflate(input);
  ASSERT_TRUE(compressed.has_value());
  EXPECT_FALSE(compressed->empty());
  EXPECT_THAT(*compressed, testing::Not(testing::ElementsAreArray(input)));

  auto uncompressed = Inflate(*compressed, input.size());
  ASSERT_TRUE(uncompressed.has_value());
  EXPECT_THAT(*uncompressed, testing::ElementsAreArray(input));
}

TEST(DeflateTest, EmptyInput) {
  auto compressed = Deflate({});
  ASSERT_TRUE(compressed.has_value());

  auto uncompressed = Inflate(*compressed, 0);
  ASSERT_TRUE(uncompressed.has_value());
  EXPECT_TRUE(uncompressed->empty());
}

TEST(DeflateTest, InflateExceedsSize) {
  const std::vector<uint8_t> input = {0x01, 0x01, 0x01, 0x02, 0x02, 0x02};

  auto compressed = Deflate(input);
  ASSERT_TRUE(compressed.has_value());

  EXPECT_FALSE(Inflate(*compressed, input.size() - 1).has_value());
  EXPECT_FALSE(Inflate(*compressed, 0).has_value());
}

TEST(DeflateTest, InflateTrimsSize) {
  const std::vector<uint8_t> input = {0x01, 0x01, 0x01, 0x02, 0x02, 0x02};

  auto compressed = Deflate(input);
  ASSERT_TRUE(compressed.has_value());

  auto uncompressed = Inflate(*compressed, input.size() + 10);
  ASSERT_TRUE(uncompressed.has_value());
  EXPECT_THAT(*uncompressed, testing::ElementsAreArray(input));
}

TEST(DeflateTest, InvalidData) {
  const std::vector<uint8_t> invalid = {0xff, 0xff, 0xff, 0xff};
  EXPECT_FALSE(Inflate(invalid, 1024).has_value());
  EXPECT_FALSE(Inflate(invalid, 0).has_value());
  EXPECT_FALSE(Inflate({}, 1024).has_value());
  EXPECT_FALSE(Inflate({}, 0).has_value());
}

TEST(DeflateTest, InflateTruncatedAtLimit) {
  // Non-final RFC 1951 stored block containing "abc" (BFINAL=0, BTYPE=00,
  // LEN=3, NLEN=~3) with no subsequent final block.
  std::vector<uint8_t> stream = {0x00, 0x03, 0x00, 0xfc, 0xff, 'a', 'b', 'c'};
  EXPECT_FALSE(Inflate(stream, 3).has_value());
  EXPECT_FALSE(Inflate(stream, 1024).has_value());

  // Appending an empty final fixed-Huffman block completes the stream.
  stream.push_back(0x03);
  stream.push_back(0x00);
  auto uncompressed = Inflate(stream, 3);
  ASSERT_TRUE(uncompressed.has_value());
  EXPECT_THAT(*uncompressed, testing::ElementsAre('a', 'b', 'c'));
}

TEST(DeflateTest, InflateRejectsTrailingBytes) {
  const std::vector<uint8_t> input = {0x01, 0x01, 0x01, 0x02, 0x02, 0x02};
  auto compressed = Deflate(input);
  ASSERT_TRUE(compressed.has_value());

  constexpr auto kTrailingBytes =
      std::to_array<uint8_t>({0xff, 0x00, 0xde, 0xad});
  std::vector<uint8_t> with_trailing = *compressed;
  with_trailing.append_range(kTrailingBytes);

  EXPECT_FALSE(Inflate(with_trailing, input.size()).has_value());
  EXPECT_FALSE(Inflate(with_trailing, input.size() + 10).has_value());

  // Concatenated raw DEFLATE streams are also rejected.
  std::vector<uint8_t> concatenated = *compressed;
  concatenated.append_range(*compressed);
  EXPECT_FALSE(Inflate(concatenated, input.size() * 2).has_value());

  auto empty_compressed = Deflate({});
  ASSERT_TRUE(empty_compressed.has_value());
  empty_compressed->push_back(0x00);
  EXPECT_FALSE(Inflate(*empty_compressed, 0).has_value());
  EXPECT_FALSE(Inflate(*empty_compressed, 10).has_value());
}

TEST(DeflateTest, InflateMaxSizeBoundary) {
  const std::vector<uint8_t> input = {0x01, 0x01, 0x01, 0x02, 0x02, 0x02};
  auto compressed = Deflate(input);
  ASSERT_TRUE(compressed.has_value());

  auto uncompressed =
      Inflate(*compressed, std::numeric_limits<size_t>::max() - 1);
  ASSERT_TRUE(uncompressed.has_value());
  EXPECT_THAT(*uncompressed, testing::ElementsAreArray(input));

  auto uncompressed_max =
      Inflate(*compressed, std::numeric_limits<size_t>::max());
  ASSERT_TRUE(uncompressed_max.has_value());
  EXPECT_THAT(*uncompressed_max, testing::ElementsAreArray(input));
}

TEST(DeflateTest, ZlibInterop) {
  std::vector<uint8_t> large_input(40 * 1024);
  for (size_t i = 0; i < large_input.size(); ++i) {
    large_input[i] = static_cast<uint8_t>((i * 31) ^ (i / 17));
  }

  const std::vector<std::vector<uint8_t>> cases = {
      {},
      {0x01, 0x01, 0x01, 0x02, 0x02, 0x02},
      large_input,
  };

  for (const auto& input : cases) {
    auto zlib_compressed = ZlibDeflate(input);
    ASSERT_TRUE(zlib_compressed.has_value());
    auto rust_inflated = Inflate(*zlib_compressed, input.size());
    ASSERT_TRUE(rust_inflated.has_value());
    EXPECT_THAT(*rust_inflated, testing::ElementsAreArray(input));

    auto rust_compressed = Deflate(input);
    ASSERT_TRUE(rust_compressed.has_value());
    auto zlib_inflated = ZlibInflate(*rust_compressed, input.size());
    ASSERT_TRUE(zlib_inflated.has_value());
    EXPECT_THAT(*zlib_inflated, testing::ElementsAreArray(input));
  }
}

void DeflateAndInflateRoundTrip(const std::vector<uint8_t>& input) {
  auto compressed = Deflate(input);
  ASSERT_TRUE(compressed.has_value());

  auto uncompressed = Inflate(*compressed, input.size());
  ASSERT_TRUE(uncompressed.has_value());
  EXPECT_THAT(*uncompressed, testing::ElementsAreArray(input));

  if (!input.empty()) {
    EXPECT_FALSE(Inflate(*compressed, input.size() - 1).has_value());
  }
}
FUZZ_TEST(DeflateFuzzTest, DeflateAndInflateRoundTrip);

void ZlibInteropRoundTrip(const std::vector<uint8_t>& input) {
  auto zlib_compressed = ZlibDeflate(input);
  ASSERT_TRUE(zlib_compressed.has_value());
  auto rust_inflated = Inflate(*zlib_compressed, input.size());
  ASSERT_TRUE(rust_inflated.has_value());
  EXPECT_THAT(*rust_inflated, testing::ElementsAreArray(input));

  auto rust_compressed = Deflate(input);
  ASSERT_TRUE(rust_compressed.has_value());
  auto zlib_inflated = ZlibInflate(*rust_compressed, input.size());
  ASSERT_TRUE(zlib_inflated.has_value());
  EXPECT_THAT(*zlib_inflated, testing::ElementsAreArray(input));
}
FUZZ_TEST(DeflateFuzzTest, ZlibInteropRoundTrip);

void InflateRespectsMaxSize(const std::vector<uint8_t>& data,
                            size_t max_uncompressed_size) {
  auto uncompressed = Inflate(data, max_uncompressed_size);
  if (uncompressed.has_value()) {
    EXPECT_LE(uncompressed->size(), max_uncompressed_size);
  }
}
FUZZ_TEST(DeflateFuzzTest, InflateRespectsMaxSize)
    .WithDomains(fuzztest::Arbitrary<std::vector<uint8_t>>(),
                 fuzztest::InRange<size_t>(0, 64 * 1024));

}  // namespace
}  // namespace compression
