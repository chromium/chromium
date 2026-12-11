// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/utility/importer/mozlz4/mozlz4.h"

#include <stdint.h>

#include <array>
#include <optional>
#include <string_view>
#include <vector>

#include "base/containers/extend.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/numerics/byte_conversions.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace mozlz4 {
namespace {

constexpr size_t kMaxSize = 1024 * 1024;

// Returns a mozlz4 file holding `block`, which decompresses to `size` bytes.
std::vector<uint8_t> MakeFile(uint32_t size, base::span<const uint8_t> block) {
  constexpr std::string_view kMagic("mozLz40\0", 8);
  std::vector<uint8_t> file(kMagic.begin(), kMagic.end());
  base::Extend(file, base::U32ToLittleEndian(size));
  base::Extend(file, block);
  return file;
}

std::optional<std::vector<uint8_t>> DecompressBlock(
    uint32_t size,
    base::span<const uint8_t> block) {
  return Decompress(MakeFile(size, block), kMaxSize);
}

std::vector<uint8_t> Bytes(std::string_view string) {
  return base::ToVector(base::as_byte_span(string));
}

TEST(Mozlz4Test, Empty) {
  // Firefox writes no block for empty data.
  EXPECT_EQ(DecompressBlock(0, {}), Bytes(""));
  // The reference encoder writes a single sequence without literals.
  EXPECT_EQ(DecompressBlock(0, {0x00}), Bytes(""));
  // Like Firefox, ignores whatever follows the header when the size is 0.
  EXPECT_EQ(DecompressBlock(0, {0x50, 'h', 'e', 'l', 'l', 'o'}), Bytes(""));
}

TEST(Mozlz4Test, ReferenceEncoderOutput) {
  // Compressed by the reference LZ4 encoder, with `lz4 -12`.
  constexpr auto kFile = std::to_array<uint8_t>({
      0x6d, 0x6f, 0x7a, 0x4c, 0x7a, 0x34, 0x30, 0x00, 0x62, 0x00, 0x00,
      0x00, 0xfd, 0x20, 0x7b, 0x22, 0x65, 0x6e, 0x67, 0x69, 0x6e, 0x65,
      0x73, 0x22, 0x3a, 0x5b, 0x7b, 0x22, 0x5f, 0x6e, 0x61, 0x6d, 0x65,
      0x22, 0x3a, 0x22, 0x45, 0x78, 0x61, 0x6d, 0x70, 0x6c, 0x65, 0x22,
      0x2c, 0x22, 0x5f, 0x6d, 0x65, 0x74, 0x61, 0x44, 0x61, 0x74, 0x61,
      0x22, 0x3a, 0x7b, 0x7d, 0x7d, 0x2c, 0x23, 0x00, 0x2d, 0x20, 0x32,
      0x25, 0x00, 0xf0, 0x00, 0x5d, 0x2c, 0x22, 0x76, 0x65, 0x72, 0x73,
      0x69, 0x6f, 0x6e, 0x22, 0x3a, 0x31, 0x33, 0x7d,
  });
  EXPECT_EQ(Decompress(kFile, kMaxSize),
            Bytes(R"({"engines":[{"_name":"Example","_metaData":{}},)"
                  R"({"_name":"Example 2","_metaData":{}}],"version":13})"));
}

TEST(Mozlz4Test, InvalidHeader) {
  EXPECT_EQ(Decompress({}, kMaxSize), std::nullopt);

  std::vector<uint8_t> file = MakeFile(0, std::to_array<uint8_t>({0x00}));
  EXPECT_EQ(Decompress(base::span(file).first(10u), kMaxSize), std::nullopt);
  file[0] = 'M';
  EXPECT_EQ(Decompress(file, kMaxSize), std::nullopt);
}

TEST(Mozlz4Test, SizeAboveMax) {
  std::vector<uint8_t> file =
      MakeFile(5, std::to_array<uint8_t>({0x50, 'h', 'e', 'l', 'l', 'o'}));
  EXPECT_EQ(Decompress(file, 5), Bytes("hello"));
  EXPECT_EQ(Decompress(file, 4), std::nullopt);
}

TEST(Mozlz4Test, WrongSize) {
  EXPECT_EQ(DecompressBlock(4, {0x50, 'h', 'e', 'l', 'l', 'o'}), std::nullopt);
  EXPECT_EQ(DecompressBlock(6, {0x50, 'h', 'e', 'l', 'l', 'o'}), std::nullopt);
}

TEST(Mozlz4Test, InvalidBlock) {
  // Missing a literal.
  EXPECT_EQ(DecompressBlock(5, {0x50, 'h', 'e', 'l', 'l'}), std::nullopt);
}

}  // namespace
}  // namespace mozlz4
