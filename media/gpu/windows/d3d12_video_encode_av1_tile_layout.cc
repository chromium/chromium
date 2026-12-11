// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/windows/d3d12_video_encode_av1_tile_layout.h"

#include <algorithm>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/numerics/byte_conversions.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/stringprintf.h"
#include "media/gpu/av1_builder.h"

namespace media {

namespace {

// Fills `out` with the uniform tile sizes of spec 5.9.15 for `total_sb`
// superblocks and `log2`, and returns the tile count, which can be below
// 1 << `log2`.
uint32_t FillUniformTileSizes(int total_sb,
                              int log2,
                              base::span<uint64_t> out) {
  const int size_sb = (total_sb + (1 << log2) - 1) >> log2;
  CHECK_GT(size_sb, 0);
  uint32_t count = 0;
  for (int start_sb = 0; start_sb < total_sb; start_sb += size_sb) {
    out[count++] =
        static_cast<uint64_t>(std::min(size_sb, total_sb - start_sb));
  }
  return count;
}

// Spec Annex A.3 level limits. Levels the spec leaves undefined (e.g. 2.2,
// 7.x) are omitted.
struct AV1LevelLimits {
  uint8_t level_idx;
  uint64_t max_pic_size;  // luma samples
  uint32_t max_h_size;
  uint32_t max_v_size;
  uint32_t max_tiles;
  uint32_t max_tile_cols;
};

constexpr AV1LevelLimits kAV1LevelLimits[] = {
    {0, 147456, 2048, 1152, 8, 4},         // 2.0
    {1, 278784, 2816, 1584, 8, 4},         // 2.1
    {4, 665856, 4352, 2448, 16, 6},        // 3.0
    {5, 1065024, 5504, 3096, 16, 6},       // 3.1
    {8, 2359296, 6144, 3456, 32, 8},       // 4.0
    {9, 2359296, 6144, 3456, 32, 8},       // 4.1
    {12, 8912896, 8192, 4352, 64, 8},      // 5.0
    {13, 8912896, 8192, 4352, 64, 8},      // 5.1
    {14, 8912896, 8192, 4352, 64, 8},      // 5.2
    {15, 8912896, 8192, 4352, 64, 8},      // 5.3
    {16, 35651584, 16384, 8704, 128, 16},  // 6.0
    {17, 35651584, 16384, 8704, 128, 16},  // 6.1
    {18, 35651584, 16384, 8704, 128, 16},  // 6.2
    {19, 35651584, 16384, 8704, 128, 16},  // 6.3
};

}  // namespace

AV1TileLayout ComputeAV1TileLayout(const gfx::Size& coded_size) {
  // D3D12VideoEncodeAV1Delegate only ever uses 64x64 superblocks.
  const AV1BitstreamBuilder::TileInfoLimits limits =
      AV1BitstreamBuilder::GetTileInfoLimits(
          base::checked_cast<uint32_t>(coded_size.width()),
          base::checked_cast<uint32_t>(coded_size.height()),
          /*use_128x128_superblock=*/false);

  // Smallest TileColsLog2, then the smallest TileRowsLog2 for it.
  const int log2_cols = limits.min_log2_tile_cols;
  const int log2_rows = std::max(limits.min_log2_tiles - log2_cols, 0);

  AV1TileLayout layout;
  layout.cols_log2 = static_cast<uint32_t>(log2_cols);
  layout.rows_log2 = static_cast<uint32_t>(log2_rows);
  layout.cols = FillUniformTileSizes(limits.sb_cols, log2_cols,
                                     base::span(layout.col_widths_sb));
  layout.rows = FillUniformTileSizes(limits.sb_rows, log2_rows,
                                     base::span(layout.row_heights_sb));

  CHECK_LE(layout.cols, kAV1MaxTileCols);
  CHECK_LE(layout.rows, kAV1MaxTileRows);
  return layout;
}

uint8_t GetAV1ConformantLevelIdx(uint32_t width,
                                 uint32_t height,
                                 uint32_t tile_cols,
                                 uint32_t tile_rows) {
  const uint64_t pic_size = static_cast<uint64_t>(width) * height;
  for (const AV1LevelLimits& level : kAV1LevelLimits) {
    if (pic_size <= level.max_pic_size && width <= level.max_h_size &&
        height <= level.max_v_size &&
        static_cast<uint64_t>(tile_cols) * tile_rows <= level.max_tiles &&
        tile_cols <= level.max_tile_cols) {
      return level.level_idx;
    }
  }
  // seq_level_idx 31 has no level-based constraints.
  return 31;
}

base::expected<void, std::string> FinalizeAV1TileData(
    base::span<const D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA> tiles,
    size_t tile_size_bytes,
    base::span<uint8_t> data) {
  CHECK_GT(tiles.size(), 1u);
  // tile_size_bytes_minus_1 is 2 bits (spec 5.9.15).
  CHECK_GE(tile_size_bytes, 1u);
  CHECK_LE(tile_size_bytes, 4u);
  const uint64_t max_tile_size = uint64_t{1} << (8 * tile_size_bytes);
  // The first tile decides who writes the size prefixes; all tiles must agree.
  const bool driver_reserved = tiles[0].bStartOffset != 0;

  size_t pos = 0;
  for (size_t i = 0; i < tiles.size(); ++i) {
    const D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA& tile = tiles[i];
    const bool last = i + 1 == tiles.size();
    // The last tile has no tile_size_minus_1 (spec 5.11.1).
    const uint64_t expected_offset =
        driver_reserved && !last ? tile_size_bytes : 0;
    if (tile.bStartOffset != expected_offset) {
      return base::unexpected(
          base::StringPrintf("tile %zu: bStartOffset=%llu, expected %llu.", i,
                             tile.bStartOffset, expected_offset));
    }
    if (tile.bSize > data.size() - pos) {
      return base::unexpected(
          base::StringPrintf("tile %zu: bSize=%llu exceeds the %zu bytes left.",
                             i, tile.bSize, data.size() - pos));
    }
    if (last) {
      if (tile.bSize == 0 || pos + tile.bSize != data.size()) {
        return base::unexpected(
            base::StringPrintf("tiles cover %llu bytes, the driver wrote %zu.",
                               pos + tile.bSize, data.size()));
      }
      break;
    }
    if (tile.bSize <= tile_size_bytes) {
      return base::unexpected(base::StringPrintf(
          "tile %zu: bSize=%llu leaves no tile data.", i, tile.bSize));
    }
    const uint64_t tile_size = tile.bSize - tile_size_bytes;
    if (tile_size > max_tile_size) {
      return base::unexpected(base::StringPrintf(
          "tile %zu: %llu bytes don't fit TileSizeBytes=%zu.", i, tile_size,
          tile_size_bytes));
    }
    // le(TileSizeBytes) tile_size_minus_1 (spec 4.10.4, 5.11.1).
    base::span<uint8_t> prefix = data.subspan(pos, tile_size_bytes);
    if (driver_reserved) {
      prefix.copy_from(base::span(base::U64ToLittleEndian(tile_size - 1))
                           .first(tile_size_bytes));
    } else {
      uint64_t tile_size_minus_1 = 0;
      for (size_t b = 0; b < tile_size_bytes; ++b) {
        tile_size_minus_1 |= uint64_t{prefix[b]} << (8 * b);
      }
      if (tile_size_minus_1 != tile_size - 1) {
        return base::unexpected(base::StringPrintf(
            "tile %zu: tile_size_minus_1=%llu in the bitstream, %llu from "
            "bSize.",
            i, tile_size_minus_1, tile_size - 1));
      }
    }
    pos += base::checked_cast<size_t>(tile.bSize);
  }
  return base::ok();
}

}  // namespace media
