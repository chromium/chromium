// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SKIA_EXT_SKIA_UTILS_BASE_H_
#define SKIA_EXT_SKIA_UTILS_BASE_H_

#include <optional>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkColorType.h"
#include "third_party/skia/include/core/SkFlattenable.h"
#include "third_party/skia/include/ports/SkFontConfigInterface.h"

namespace base {
class Pickle;
class PickleIterator;
}

class SkBitmap;
class SkFlattenable;
class SkColorSpace;
class SkPixmap;
struct SkImageInfo;
struct skcms_Matrix3x3;
struct skcms_TransferFunction;

namespace skia {

// Return true if the pickle/iterator contains a string. If so, and if str
// is not null, copy that string into str.
SK_API bool ReadSkString(base::PickleIterator* iter, SkString* str);

// Return true if the pickle/iterator contains a FontIdentity. If so, and if
// identity is not null, copy it into identity.
SK_API bool ReadSkFontIdentity(base::PickleIterator* iter,
                               SkFontConfigInterface::FontIdentity* identity);

// Return true if the pickle/iterator contains a SkFontStyle. If so, and if
// style is not null, copy it into style.
SK_API bool ReadSkFontStyle(base::PickleIterator* iter, SkFontStyle* style);

// Writes str into the request pickle.
SK_API void WriteSkString(base::Pickle* pickle, const SkString& str);

// Writes identity into the request pickle.
SK_API void WriteSkFontIdentity(
    base::Pickle* pickle,
    const SkFontConfigInterface::FontIdentity& identity);

// Writes style into the request pickle.
SK_API void WriteSkFontStyle(base::Pickle* pickle, SkFontStyle style);

// Converts an SkBitmap to an Opaque or Premul N32 SkBitmap with stride matching
// the width of each row. If the input is has the right format (N32 Opaque or
// Premul) without stride padding already, this assigns `in` to `out`, sharing
// the backing pixels. `out` may or may not be GPU-backed.
//
// If unsuccessful, returns false, but |out| may be modified.
//
// This should be called as early as possible at IPC endpoints from
// less-privileged contexts (e.g. on a message from the renderer process) if the
// code handling the SkBitmap wants to work with an N32 type, rather than
// delaying this conversion until a later time.
SK_API bool SkBitmapToN32OpaqueOrPremul(const SkBitmap& in, SkBitmap* out);

// Returns hex string representation for the |color| in "#FFFFFF" format.
SK_API std::string SkColorToHexString(SkColor color);

// Return a string representation of an SkColorSpace. Accepts nullptr.
SK_API std::string SkColorSpaceToString(const SkColorSpace* cs);

// Return string representation of skcms matrix and transfer functions.
SK_API std::string SkcmsMatrix3x3ToString(const skcms_Matrix3x3& m);
SK_API std::string SkcmsTransferFunctionToString(
    const skcms_TransferFunction& f);

// Helper for converting a `SkData` into a `base::span<const uint8_t>` (the
// generic `base::as_byte_span` won't accept an `SkData` as input because it
// returns `void*` from `SkData::data` accessor).
SK_API base::span<const uint8_t> as_byte_span(
    const SkData& sk_data LIFETIME_BOUND);

// Helper for getting a writable (byte) span from a `SkData`. Requires that the
// SkData only has a single reference.
SK_API base::span<uint8_t> as_writable_byte_span(SkData& data LIFETIME_BOUND);

// Helpers for getting a byte span of the pixel memory referenced by an
// `SkPixmap`. The `SkPixmap` does not own this memory, so the returned span is
// not bound to the lifetime of `pixmap`. Returns an empty span if `pixmap` has
// no pixels, or if its size overflows.
SK_API base::span<const uint8_t> as_byte_span(const SkPixmap& pixmap);
SK_API base::span<uint8_t> as_writable_byte_span(const SkPixmap& pixmap);

// Returns row `y` of a 4-bytes-per-pixel `pixmap` (e.g. kN32_SkColorType) as a
// span of exactly `width()` pixels. Use `.subspan(x)` to start at column `x`.
// Returns an empty span if `width()` is 0. As with as_byte_span(), the
// returned span is not bound to the lifetime of `pixmap`. For an `SkBitmap`,
// pass `bitmap.pixmap()`.
//
// CHECKs that `pixmap` has 4 bytes per pixel, that 0 <= y < height(), and,
// unless `width()` is 0, that it has 4-byte-aligned pixels, valid row bytes
// and a valid computeByteSize() (no overflow, under 2 GiB).
SK_API base::span<const uint32_t> SkPixmapRow32(const SkPixmap& pixmap, int y);
SK_API base::span<uint32_t> SkPixmapWritableRow32(const SkPixmap& pixmap,
                                                  int y);

// Returns an SkPixmap that references `pixels` using `info` and `row_bytes`
// (which defaults to `info.minRowBytes()`). Returns std::nullopt if `row_bytes`
// is not valid for `info`, or if `pixels` is too small. Note that, as with
// SkPixmap's constructor, `pixels` may be written to via the result's
// writable_addr(), even though `pixels` is const.
SK_API std::optional<SkPixmap> MakeSkPixmap(
    const SkImageInfo& info,
    base::span<const uint8_t> pixels,
    std::optional<size_t> row_bytes = std::nullopt);

// Returns the color type that is `color_type` with its X channel replaced by
// alpha, with all other bits unchanged. Returns `color_type` if it has alpha,
// and std::nullopt if there is no such color type (e.g., for kRGB_565).
SK_API std::optional<SkColorType> SkColorTypeWithAlpha(SkColorType color_type);

}  // namespace skia

#endif  // SKIA_EXT_SKIA_UTILS_BASE_H_
