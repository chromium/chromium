// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_GPU_WINDOWS_D3D12_VIDEO_ENCODE_AV1_TILE_LAYOUT_H_
#define MEDIA_GPU_WINDOWS_D3D12_VIDEO_ENCODE_AV1_TILE_LAYOUT_H_

#include <array>
#include <cstdint>
#include <string>

#include "base/containers/span.h"
#include "base/types/expected.h"
#include "media/gpu/media_gpu_export.h"
#include "third_party/microsoft_dxheaders/src/include/directx/d3d12video.h"
#include "ui/gfx/geometry/size.h"

namespace media {

// AV1 MAX_TILE_ROWS / MAX_TILE_COLS (spec section 3).
inline constexpr uint32_t kAV1MaxTileRows = 64;
inline constexpr uint32_t kAV1MaxTileCols = 64;

// Uniform AV1 tile grid in 64x64 superblocks. `row_heights_sb[i]` /
// `col_widths_sb[i]` are valid for i < `rows` / `cols`. `cols_log2` /
// `rows_log2` are signalled in tile_info(); `cols` / `rows` can be below
// 1 << `cols_log2` / `rows_log2`.
struct MEDIA_GPU_EXPORT AV1TileLayout {
  uint32_t rows = 1;
  uint32_t cols = 1;
  uint32_t rows_log2 = 0;
  uint32_t cols_log2 = 0;
  std::array<uint64_t, kAV1MaxTileRows> row_heights_sb{};
  std::array<uint64_t, kAV1MaxTileCols> col_widths_sb{};
};

// Minimal tile grid satisfying MAX_TILE_WIDTH and MAX_TILE_AREA for
// `coded_size`; 1x1 if a single tile fits.
MEDIA_GPU_EXPORT AV1TileLayout
ComputeAV1TileLayout(const gfx::Size& coded_size);

// Lowest seq_level_idx (spec Annex A.3) whose MaxPicSize, MaxHSize,
// MaxVSize, MaxTiles and MaxTileCols allow a `width` x `height` frame with
// a `tile_cols` x `tile_rows` grid, or 31 if none does.
MEDIA_GPU_EXPORT uint8_t GetAV1ConformantLevelIdx(uint32_t width,
                                                  uint32_t height,
                                                  uint32_t tile_cols,
                                                  uint32_t tile_rows);

// Turns the driver's output for a frame of `tiles.size()` (> 1) tiles into the
// tile data of a tile_group_obu() (spec 5.11.1). `data` is the driver's
// EncodedBitstreamWrittenBytesCount bytes. Each tile but the last must start
// with le(`tile_size_bytes`) tile_size_minus_1, either in `bStartOffset` ==
// `tile_size_bytes` bytes the driver reserved, which are filled in here, or
// written by the driver with `bStartOffset` == 0, which are checked against
// `bSize`. Returns an error for any other layout.
MEDIA_GPU_EXPORT base::expected<void, std::string> FinalizeAV1TileData(
    base::span<const D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA> tiles,
    size_t tile_size_bytes,
    base::span<uint8_t> data);

}  // namespace media

#endif  // MEDIA_GPU_WINDOWS_D3D12_VIDEO_ENCODE_AV1_TILE_LAYOUT_H_
