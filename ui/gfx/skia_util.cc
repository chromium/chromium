// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gfx/skia_util.h"

#include <stddef.h>
#include <stdint.h>

#include <optional>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/hash/hash.h"
#include "base/numerics/safe_conversions.h"
#include "skia/ext/skia_utils_base.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColorSpace.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkPixmap.h"

namespace gfx {

bool BitmapsAreEqual(const SkBitmap& bitmap1, const SkBitmap& bitmap2) {
  if (bitmap1.isNull() != bitmap2.isNull() ||
      bitmap1.dimensions() != bitmap2.dimensions())
    return false;

  if (bitmap1.getGenerationID() == bitmap2.getGenerationID() ||
      (bitmap1.empty() && bitmap2.empty()))
    return true;

  // Calling getPixels() on null or empty bitmaps will assert. The conditions
  // above should return early if either bitmap is empty or null.
  DCHECK(!bitmap1.isNull() && !bitmap2.isNull());
  DCHECK(!bitmap1.empty() && !bitmap2.empty());

  base::span<const uint8_t> bitmap_span1 = skia::as_byte_span(bitmap1.pixmap());
  base::span<const uint8_t> bitmap_span2 = skia::as_byte_span(bitmap2.pixmap());
  // Both bitmaps are non-null and non-empty here, so an empty span means that
  // the pixel address is null or that computeByteSize() overflowed (or is
  // 2 GiB or more).
  CHECK(!bitmap_span1.empty());
  CHECK(!bitmap_span2.empty());

  return bitmap_span1 == bitmap_span2;
}

std::optional<size_t> FastHashBitmap(const SkBitmap& bitmap) {
  if (bitmap.drawsNothing() || !bitmap.getPixels()) {
    return std::nullopt;
  }

  const SkPixmap& pixmap = bitmap.pixmap();
  const size_t min_row_bytes = pixmap.info().minRowBytes();
  const size_t row_stride = pixmap.rowBytes();
  base::span<const uint8_t> bytes = skia::as_byte_span(pixmap);
  if (bytes.empty()) {
    return std::nullopt;
  }

  // Combine dimensions and pixel format metadata so reshaped or reformatted
  // bitmaps with identical raw bytes do not collide, then hash only the active
  // pixels in each row so row-padded buffers never read uninitialized padding.
  const uint64_t color_space_hash =
      pixmap.colorSpace() ? pixmap.colorSpace()->hash() : 0;
  size_t hash = base::HashCombine(
      pixmap.width(), pixmap.height(), static_cast<int>(pixmap.colorType()),
      static_cast<int>(pixmap.alphaType()), color_space_hash);
  for (int y = 0; y < pixmap.height(); ++y) {
    const size_t row_offset = static_cast<size_t>(y) * row_stride;
    hash = base::HashCombine(
        hash, base::FastHash(bytes.subspan(row_offset, min_row_bytes)));
  }
  return hash;
}

// We treat HarfBuzz ints as 16.16 fixed-point.
static const int kHbUnit1 = 1 << 16;

int SkiaScalarToHarfBuzzUnits(SkScalar value) {
  return base::saturated_cast<int>(value * kHbUnit1);
}

SkScalar HarfBuzzUnitsToSkiaScalar(int value) {
  static const SkScalar kSkToHbRatio = SK_Scalar1 / kHbUnit1;
  return kSkToHbRatio * value;
}

float HarfBuzzUnitsToFloat(int value) {
  static const float kFloatToHbRatio = 1.0f / kHbUnit1;
  return kFloatToHbRatio * value;
}

}  // namespace gfx
