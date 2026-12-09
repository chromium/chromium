// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_GFX_SKIA_UTIL_H_
#define UI_GFX_SKIA_UTIL_H_

#include <stddef.h>

#include <optional>

#include "third_party/skia/include/core/SkScalar.h"
#include "ui/gfx/gfx_skia_export.h"

class SkBitmap;

namespace gfx {

// Returns true if the two bitmaps contain the same pixels.
GFX_SKIA_EXPORT bool BitmapsAreEqual(const SkBitmap& bitmap1,
                                     const SkBitmap& bitmap2);

// Computes a non-cryptographic, process-local / non-persistent hash of
// `bitmap`'s dimensions, pixel/alpha format, color space, and active per-row
// pixel bytes, ignoring row-stride padding. Backed by `base::FastHash` and
// `base::HashCombine`, so values may change across builds/runs and are randomly
// scrambled per process when `DCHECK_IS_ON()`; do not use for persistence or
// security. Returns `std::nullopt` if `bitmap` is empty, has no allocated
// pixel buffer, or `computeByteSize()` overflows (>= 2 GiB).
GFX_SKIA_EXPORT std::optional<size_t> FastHashBitmap(const SkBitmap& bitmap);

// Converts a Skia floating-point value to an int appropriate for hb_position_t.
GFX_SKIA_EXPORT int SkiaScalarToHarfBuzzUnits(SkScalar value);

// Converts an hb_position_t to a Skia floating-point value.
GFX_SKIA_EXPORT SkScalar HarfBuzzUnitsToSkiaScalar(int value);

// Converts an hb_position_t to a float.
GFX_SKIA_EXPORT float HarfBuzzUnitsToFloat(int value);

}  // namespace gfx

#endif  // UI_GFX_SKIA_UTIL_H_
