// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/windows/d3d12_video_encode_av1_tile_layout.h"

#include <algorithm>
#include <numeric>
#include <vector>

#include "base/containers/span.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/size.h"

namespace media {

namespace {

constexpr int kAV1SbSize = 64;
constexpr int64_t kAV1MaxTileWidthSb = 4096 / kAV1SbSize;
constexpr int64_t kAV1MaxTileAreaSb =
    (4096LL * 2304) / (kAV1SbSize * kAV1SbSize);

int CeilDiv(int value, int divisor) {
  return (value + divisor - 1) / divisor;
}

using TileMetadata = D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA;

// Driver output of `size` bytes with no size prefixes filled in.
std::vector<uint8_t> MakeTileData(size_t size) {
  return std::vector<uint8_t>(size, uint8_t{0xAB});
}

}  // namespace

TEST(D3D12VideoEncodeAV1TileLayoutTest, SmallResolutionStaysSingleTile) {
  AV1TileLayout layout = ComputeAV1TileLayout(gfx::Size(1280, 720));
  EXPECT_EQ(layout.rows, 1u);
  EXPECT_EQ(layout.cols, 1u);
  EXPECT_EQ(layout.col_widths_sb[0],
            static_cast<uint64_t>(CeilDiv(1280, kAV1SbSize)));
  EXPECT_EQ(layout.row_heights_sb[0],
            static_cast<uint64_t>(CeilDiv(720, kAV1SbSize)));
}

TEST(D3D12VideoEncodeAV1TileLayoutTest, KnownGoodBoundaryStaysSingleTile) {
  // 4032x2268: 2268 superblocks <= MAX_TILE_AREA (2304).
  AV1TileLayout layout = ComputeAV1TileLayout(gfx::Size(4032, 2268));
  EXPECT_EQ(layout.rows, 1u);
  EXPECT_EQ(layout.cols, 1u);
}

TEST(D3D12VideoEncodeAV1TileLayoutTest, SquareMaxResolutionRequiresMultiTile) {
  // 4096x4096: 4096 superblocks > MAX_TILE_AREA (2304).
  AV1TileLayout layout = ComputeAV1TileLayout(gfx::Size(4096, 4096));
  EXPECT_GT(layout.rows * layout.cols, 1u);
}

TEST(D3D12VideoEncodeAV1TileLayoutTest,
     NearMaxSquareResolutionRequiresMultiTile) {
  // 3968x3968: 3844 superblocks > MAX_TILE_AREA (2304).
  AV1TileLayout layout = ComputeAV1TileLayout(gfx::Size(3968, 3968));
  EXPECT_GT(layout.rows * layout.cols, 1u);
}

TEST(D3D12VideoEncodeAV1TileLayoutTest, VeryLargeResolutionUsesMultiRowAndCol) {
  AV1TileLayout layout = ComputeAV1TileLayout(gfx::Size(8192, 8192));
  EXPECT_GT(layout.rows, 1u);
  EXPECT_GT(layout.cols, 1u);
}

// Checks that tiles are within the spec limits and cover the frame
// exactly.
void VerifyLayoutInvariants(const gfx::Size& coded_size) {
  AV1TileLayout layout = ComputeAV1TileLayout(coded_size);
  const int sb_cols = CeilDiv(coded_size.width(), kAV1SbSize);
  const int sb_rows = CeilDiv(coded_size.height(), kAV1SbSize);

  ASSERT_LE(layout.cols, kAV1MaxTileCols);
  ASSERT_LE(layout.rows, kAV1MaxTileRows);

  uint64_t col_sum =
      std::accumulate(layout.col_widths_sb.begin(),
                      layout.col_widths_sb.begin() + layout.cols, uint64_t{0});
  uint64_t row_sum =
      std::accumulate(layout.row_heights_sb.begin(),
                      layout.row_heights_sb.begin() + layout.rows, uint64_t{0});
  EXPECT_EQ(col_sum, static_cast<uint64_t>(sb_cols));
  EXPECT_EQ(row_sum, static_cast<uint64_t>(sb_rows));

  uint64_t widest_col = *std::max_element(
      layout.col_widths_sb.begin(), layout.col_widths_sb.begin() + layout.cols);
  uint64_t tallest_row =
      *std::max_element(layout.row_heights_sb.begin(),
                        layout.row_heights_sb.begin() + layout.rows);
  EXPECT_LE(widest_col, static_cast<uint64_t>(kAV1MaxTileWidthSb));
  EXPECT_LE(widest_col * tallest_row, static_cast<uint64_t>(kAV1MaxTileAreaSb));

  // Every tile is non-empty.
  EXPECT_GT(*std::min_element(layout.col_widths_sb.begin(),
                              layout.col_widths_sb.begin() + layout.cols),
            0u);
  EXPECT_GT(*std::min_element(layout.row_heights_sb.begin(),
                              layout.row_heights_sb.begin() + layout.rows),
            0u);

  // `cols` / `rows` match the counts spec 5.9.15 derives from the log2
  // values.
  const int col_size_sb = CeilDiv(sb_cols, 1 << layout.cols_log2);
  const int row_size_sb = CeilDiv(sb_rows, 1 << layout.rows_log2);
  EXPECT_EQ(layout.cols, static_cast<uint32_t>(CeilDiv(sb_cols, col_size_sb)));
  EXPECT_EQ(layout.rows, static_cast<uint32_t>(CeilDiv(sb_rows, row_size_sb)));
}

TEST(D3D12VideoEncodeAV1TileLayoutTest, InvariantsHoldAcrossResolutions) {
  for (const gfx::Size& size :
       {gfx::Size(1280, 720), gfx::Size(1920, 1080), gfx::Size(4032, 2268),
        gfx::Size(3840, 2160), gfx::Size(4096, 4096), gfx::Size(4094, 4094),
        gfx::Size(4080, 4096), gfx::Size(4096, 4080), gfx::Size(3968, 3968),
        gfx::Size(8192, 8192), gfx::Size(8192, 128), gfx::Size(192, 8192),
        gfx::Size(4100, 4608), gfx::Size(8200, 1000), gfx::Size(4096, 36928)}) {
    SCOPED_TRACE(size.ToString());
    VerifyLayoutInvariants(size);
  }
}

// The tile count can be below 1 << log2: 4096x36928 has rows_log2 == 5
// but 31 rows.
TEST(D3D12VideoEncodeAV1TileLayoutTest, TileCountCanBeBelowPowerOfTwo) {
  AV1TileLayout layout = ComputeAV1TileLayout(gfx::Size(4096, 36928));
  EXPECT_EQ(layout.cols_log2, 0u);
  EXPECT_EQ(layout.cols, 1u);
  EXPECT_EQ(layout.rows_log2, 5u);
  EXPECT_EQ(layout.rows, 31u);
  for (uint32_t i = 0; i + 1 < layout.rows; ++i) {
    EXPECT_EQ(layout.row_heights_sb[i], 19u);
  }
  EXPECT_EQ(layout.row_heights_sb[layout.rows - 1], 7u);
}

TEST(D3D12VideoEncodeAV1TileLayoutTest, ConformantLevelByPictureSize) {
  // 8192x8192 exceeds level 6.3; no ratified level covers it.
  EXPECT_EQ(GetAV1ConformantLevelIdx(8192, 8192, 2, 4), 31u);
  // 3204x2896 fits level 6.0.
  EXPECT_EQ(GetAV1ConformantLevelIdx(3204, 2896, 1, 2), 16u);
  // 1280x720 fits level 3.1.
  EXPECT_EQ(GetAV1ConformantLevelIdx(1280, 720, 1, 1), 5u);
  EXPECT_EQ(GetAV1ConformantLevelIdx(192, 128, 1, 1), 0u);
}

TEST(D3D12VideoEncodeAV1TileLayoutTest, ConformantLevelByTileGrid) {
  // 16 columns exceed 5.3's MaxTileCols (8) but fit 6.0's (16).
  EXPECT_EQ(GetAV1ConformantLevelIdx(3840, 2160, 16, 8), 16u);
  // 256 tiles exceed level 6.3's MaxTiles (128).
  EXPECT_EQ(GetAV1ConformantLevelIdx(3840, 2160, 16, 16), 31u);
}

TEST(D3D12VideoEncodeAV1TileLayoutTest, ConformantLevelFallsBackToMax) {
  // 16384x17408 exceeds level 6.3.
  EXPECT_EQ(GetAV1ConformantLevelIdx(16384, 17408, 1, 1), 31u);
  EXPECT_EQ(GetAV1ConformantLevelIdx(65536, 65536, 1, 1), 31u);
}

// The size prefixes go into the bytes the driver reserved before each tile
// but the last.
TEST(D3D12VideoEncodeAV1TileDataTest, FillsDriverReservedPrefixes) {
  const std::vector<TileMetadata> tiles = {{.bSize = 10, .bStartOffset = 1},
                                           {.bSize = 10, .bStartOffset = 1},
                                           {.bSize = 7, .bStartOffset = 0}};
  std::vector<uint8_t> data = MakeTileData(27);
  ASSERT_TRUE(FinalizeAV1TileData(tiles, 1, data).has_value());
  // tile_size_minus_1 = 10 - 1 - 1 = 8.
  EXPECT_EQ(data[0], 8);
  EXPECT_EQ(data[10], 8);
  // Tile data and the last tile are left in place.
  EXPECT_EQ(data[1], 0xAB);
  EXPECT_EQ(data[20], 0xAB);
}

// le(TileSizeBytes) is little-endian (spec 4.10.4).
TEST(D3D12VideoEncodeAV1TileDataTest, FillsMultiBytePrefixLittleEndian) {
  // tile_size_minus_1 = 261 - 2 - 1 = 0x0102.
  const std::vector<TileMetadata> tiles = {{.bSize = 261, .bStartOffset = 2},
                                           {.bSize = 5, .bStartOffset = 0}};
  std::vector<uint8_t> data = MakeTileData(266);
  ASSERT_TRUE(FinalizeAV1TileData(tiles, 2, data).has_value());
  EXPECT_EQ(data[0], 0x02);
  EXPECT_EQ(data[1], 0x01);
}

// Size prefixes the driver wrote are checked and kept.
TEST(D3D12VideoEncodeAV1TileDataTest, KeepsMatchingDriverWrittenPrefixes) {
  const std::vector<TileMetadata> tiles = {{.bSize = 8, .bStartOffset = 0},
                                           {.bSize = 8, .bStartOffset = 0},
                                           {.bSize = 8, .bStartOffset = 0}};
  std::vector<uint8_t> data = MakeTileData(24);
  // tile_size_minus_1 = 8 - 1 - 1 = 6.
  data[0] = 6;
  data[8] = 6;
  const std::vector<uint8_t> expected = data;
  ASSERT_TRUE(FinalizeAV1TileData(tiles, 1, data).has_value());
  EXPECT_EQ(data, expected);
}

// Bare tile data reported with `bStartOffset` 0 has no valid prefixes.
TEST(D3D12VideoEncodeAV1TileDataTest, RejectsMismatchingDriverWrittenPrefix) {
  const std::vector<TileMetadata> tiles = {{.bSize = 8, .bStartOffset = 0},
                                           {.bSize = 8, .bStartOffset = 0}};
  std::vector<uint8_t> data = MakeTileData(16);
  EXPECT_FALSE(FinalizeAV1TileData(tiles, 1, data).has_value());
}

TEST(D3D12VideoEncodeAV1TileDataTest, RejectsMixedLayouts) {
  const std::vector<TileMetadata> tiles = {{.bSize = 10, .bStartOffset = 1},
                                           {.bSize = 8, .bStartOffset = 0},
                                           {.bSize = 7, .bStartOffset = 0}};
  std::vector<uint8_t> data = MakeTileData(25);
  EXPECT_FALSE(FinalizeAV1TileData(tiles, 1, data).has_value());
}

// A reservation wider than TileSizeBytes would leave padding before the tile
// data; a narrower one has no room for the prefix.
TEST(D3D12VideoEncodeAV1TileDataTest, RejectsReservationNotMatchingTileSize) {
  const std::vector<TileMetadata> tiles = {{.bSize = 10, .bStartOffset = 2},
                                           {.bSize = 7, .bStartOffset = 0}};
  std::vector<uint8_t> data = MakeTileData(17);
  EXPECT_FALSE(FinalizeAV1TileData(tiles, 1, data).has_value());
  EXPECT_FALSE(FinalizeAV1TileData(tiles, 3, data).has_value());
}

// The last tile has no tile_size_minus_1 (spec 5.11.1).
TEST(D3D12VideoEncodeAV1TileDataTest, RejectsOffsetOnLastTile) {
  const std::vector<TileMetadata> tiles = {{.bSize = 10, .bStartOffset = 1},
                                           {.bSize = 7, .bStartOffset = 1}};
  std::vector<uint8_t> data = MakeTileData(17);
  EXPECT_FALSE(FinalizeAV1TileData(tiles, 1, data).has_value());
}

TEST(D3D12VideoEncodeAV1TileDataTest, RejectsTileWithoutData) {
  const std::vector<TileMetadata> tiles = {{.bSize = 1, .bStartOffset = 1},
                                           {.bSize = 7, .bStartOffset = 0}};
  std::vector<uint8_t> data = MakeTileData(8);
  EXPECT_FALSE(FinalizeAV1TileData(tiles, 1, data).has_value());

  const std::vector<TileMetadata> empty_last = {
      {.bSize = 10, .bStartOffset = 1}, {.bSize = 0, .bStartOffset = 0}};
  std::vector<uint8_t> data2 = MakeTileData(10);
  EXPECT_FALSE(FinalizeAV1TileData(empty_last, 1, data2).has_value());
}

// sum(bSize) must equal EncodedBitstreamWrittenBytesCount.
TEST(D3D12VideoEncodeAV1TileDataTest, RejectsSizeMismatch) {
  const std::vector<TileMetadata> tiles = {{.bSize = 10, .bStartOffset = 1},
                                           {.bSize = 7, .bStartOffset = 0}};
  std::vector<uint8_t> longer = MakeTileData(18);
  EXPECT_FALSE(FinalizeAV1TileData(tiles, 1, longer).has_value());
  std::vector<uint8_t> shorter = MakeTileData(16);
  EXPECT_FALSE(FinalizeAV1TileData(tiles, 1, shorter).has_value());
}

// tile_size_minus_1 must fit in TileSizeBytes instead of being truncated.
TEST(D3D12VideoEncodeAV1TileDataTest, RejectsTileTooLargeForTileSizeBytes) {
  // 256 bytes of tile data: tile_size_minus_1 = 255 fits 1 byte.
  const std::vector<TileMetadata> fits = {{.bSize = 257, .bStartOffset = 1},
                                          {.bSize = 1, .bStartOffset = 0}};
  std::vector<uint8_t> data = MakeTileData(258);
  ASSERT_TRUE(FinalizeAV1TileData(fits, 1, data).has_value());
  EXPECT_EQ(data[0], 255);

  // 257 bytes of tile data: tile_size_minus_1 = 256 doesn't.
  const std::vector<TileMetadata> too_large = {
      {.bSize = 258, .bStartOffset = 1}, {.bSize = 1, .bStartOffset = 0}};
  std::vector<uint8_t> data2 = MakeTileData(259);
  EXPECT_FALSE(FinalizeAV1TileData(too_large, 1, data2).has_value());
}

}  // namespace media
