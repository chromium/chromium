// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.


#include "skia/ext/skia_utils_base.h"

#include <stdint.h>

#include <string_view>

#include "base/check.h"
#include "base/check_op.h"
#include "base/numerics/safe_conversions.h"
#include "base/pickle.h"
#include "base/strings/stringprintf.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColorSpace.h"
#include "third_party/skia/include/core/SkData.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/core/SkSerialProcs.h"
#include "third_party/skia/modules/skcms/skcms.h"

namespace skia {

bool ReadSkString(base::PickleIterator* iter, SkString* str) {
  std::string_view reply;
  if (!iter->ReadStringPiece(&reply)) {
    return false;
  }

  if (str)
    str->set(reply);
  return true;
}

bool ReadSkFontIdentity(base::PickleIterator* iter,
                        SkFontConfigInterface::FontIdentity* identity) {
  uint32_t reply_id;
  uint32_t reply_ttcIndex;
  std::string_view reply;

  if (!iter->ReadUInt32(&reply_id) || !iter->ReadUInt32(&reply_ttcIndex) ||
      !iter->ReadStringPiece(&reply)) {
    return false;
  }

  if (identity) {
    identity->fID = reply_id;
    identity->fTTCIndex = reply_ttcIndex;
    identity->fString.set(reply);
  }
  return true;
}

bool ReadSkFontStyle(base::PickleIterator* iter, SkFontStyle* style) {
  uint16_t reply_weight;
  uint16_t reply_width;
  uint16_t reply_slant;

  if (!iter->ReadUInt16(&reply_weight) ||
      !iter->ReadUInt16(&reply_width) ||
      !iter->ReadUInt16(&reply_slant))
    return false;

  if (style) {
    *style = SkFontStyle(reply_weight,
                         reply_width,
                         static_cast<SkFontStyle::Slant>(reply_slant));
  }
  return true;
}

void WriteSkString(base::Pickle* pickle, const SkString& str) {
  pickle->WriteData(str.c_str(), str.size());
}

void WriteSkFontIdentity(base::Pickle* pickle,
                         const SkFontConfigInterface::FontIdentity& identity) {
  pickle->WriteUInt32(identity.fID);
  pickle->WriteUInt32(identity.fTTCIndex);
  WriteSkString(pickle, identity.fString);
}

void WriteSkFontStyle(base::Pickle* pickle, SkFontStyle style) {
  pickle->WriteUInt16(style.weight());
  pickle->WriteUInt16(style.width());
  pickle->WriteUInt16(style.slant());
}

bool SkBitmapToN32OpaqueOrPremul(const SkBitmap& in, SkBitmap* out) {
  DCHECK(out);
  if (in.colorType() == kUnknown_SkColorType &&
      in.alphaType() == kUnknown_SkAlphaType && in.empty() && in.isNull()) {
    // Default-initialized bitmaps convert to the same.
    *out = SkBitmap();
    return true;
  }
  const SkImageInfo& info = in.info();
  const bool stride_matches_width = in.rowBytes() == info.minRowBytes();
  if (stride_matches_width && info.colorType() == kN32_SkColorType &&
      (info.alphaType() == kPremul_SkAlphaType ||
       info.alphaType() == kOpaque_SkAlphaType)) {
    // Shallow copy if the data is already in the right format.
    *out = in;
    return true;
  }

  SkImageInfo new_info =
      info.makeColorType(kN32_SkColorType)
          .makeAlphaType(info.alphaType() == kOpaque_SkAlphaType
                             ? kOpaque_SkAlphaType
                             : kPremul_SkAlphaType);
  if (!out->tryAllocPixels(new_info, 0)) {
    return false;
  }
  if (!in.readPixels(out->pixmap())) {
    return false;
  }
  return true;
}

std::string SkColorToHexString(SkColor color) {
  if (SkColorGetA(color) == 0xFF) {
    return base::StringPrintf("#%02X%02X%02X", SkColorGetR(color),
                              SkColorGetG(color), SkColorGetB(color));
  } else {
    return base::StringPrintf("#%02X%02X%02X%02X", SkColorGetR(color),
                              SkColorGetG(color), SkColorGetB(color),
                              SkColorGetA(color));
  }
}

std::string SkColorSpaceToString(const SkColorSpace* cs) {
  if (!cs) {
    return "null";
  }
  skcms_TransferFunction trfn;
  skcms_Matrix3x3 to_xyzd50;
  cs->toXYZD50(&to_xyzd50);
  cs->transferFn(&trfn);
  return base::StringPrintf("{trfn:%s, toXYZD50:%s}",
                            SkcmsTransferFunctionToString(trfn).c_str(),
                            SkcmsMatrix3x3ToString(to_xyzd50).c_str());
}

std::string SkcmsTransferFunctionToString(const skcms_TransferFunction& fn) {
  return base::StringPrintf(
      "{%1.4f*x + %1.4f if abs(x) < %1.4f else "
      "sign(x)*((%1.4f*abs(x) + %1.4f)**%1.4f + %1.4f)}",
      fn.c, fn.f, fn.d, fn.a, fn.b, fn.g, fn.e);
}

std::string SkcmsMatrix3x3ToString(const skcms_Matrix3x3& m) {
  return base::StringPrintf(
      "{rows:[[%1.4f,%1.4f,%1.4f],[%1.4f,%1.4f,%1.4f],[%1.4f,%1.4f,%1.4f]]}",
      m.vals[0][0], m.vals[0][1], m.vals[0][2], m.vals[1][0], m.vals[1][1],
      m.vals[1][2], m.vals[2][0], m.vals[2][1], m.vals[2][2]);
}

base::span<const uint8_t> as_byte_span(const SkData& sk_data LIFETIME_BOUND) {
  // This useless local dodges an issue (false positive?) with the
  // checker for `LIFETIME_BOUND`, which will complain that this is
  // "returning address of local temporary object
  // [-Werror,-Wreturn-stack-address]." It might be some strange
  // interaction with the function `base::as_byte_span()`?
  //
  // The returned value is bounded by the same lifetime as `sk_data`.
  SkSpan<const uint8_t> skspan = sk_data.byteSpan();
  return base::span(skspan);
}

base::span<uint8_t> as_writable_byte_span(SkData& data LIFETIME_BOUND) {
  // An empty SkData may be shared.
  CHECK(data.empty() || data.unique());
  // SAFETY: `data` is not null. `writable_data` and `size` come from the same
  // container.
  return UNSAFE_BUFFERS(
      base::span(static_cast<uint8_t*>(data.writable_data()), data.size()));
}

base::span<const uint8_t> as_byte_span(const SkPixmap& pixmap) {
  return as_writable_byte_span(pixmap);
}

std::optional<SkPixmap> MakeSkPixmap(const SkImageInfo& info,
                                     base::span<const uint8_t> pixels,
                                     std::optional<size_t> row_bytes) {
  const size_t actual_row_bytes = row_bytes.value_or(info.minRowBytes());
  if (!info.validRowBytes(actual_row_bytes)) {
    return std::nullopt;
  }
  const size_t size = info.computeByteSize(actual_row_bytes);
  if (SkImageInfo::ByteSizeOverflowed(size) || size > pixels.size()) {
    return std::nullopt;
  }
  return SkPixmap(info, pixels.data(), actual_row_bytes);
}

base::span<uint8_t> as_writable_byte_span(const SkPixmap& pixmap) {
  const size_t size = pixmap.computeByteSize();
  if (!pixmap.addr() || SkImageInfo::ByteSizeOverflowed(size)) {
    return {};
  }
  // SAFETY: `SkPixmap` guarantees that `writable_addr()` points to at least
  // `computeByteSize()` bytes.
  return UNSAFE_BUFFERS(
      base::span(static_cast<uint8_t*>(pixmap.writable_addr()), size));
}

base::span<const uint32_t> SkPixmapRow32(const SkPixmap& pixmap, int y) {
  return SkPixmapWritableRow32(pixmap, y);
}

base::span<uint32_t> SkPixmapWritableRow32(const SkPixmap& pixmap, int y) {
  CHECK_EQ(pixmap.info().bytesPerPixel(), 4);
  // These checks are needed even with subspan() below: `y * rowBytes()` is
  // not checked for overflow and could wrap to a valid offset.
  CHECK_GE(y, 0);
  CHECK_LT(y, pixmap.height());
  const size_t width = base::checked_cast<size_t>(pixmap.width());
  if (width == 0) {
    return {};
  }
  CHECK(pixmap.info().validRowBytes(pixmap.rowBytes()));
  // Empty if there are no pixels, or if computeByteSize() overflowed size_t or
  // is 2 GiB or more.
  base::span<uint8_t> bytes = as_writable_byte_span(pixmap);
  CHECK(!bytes.empty());
  // computeByteSize() = (height() - 1) * rowBytes() + width() * 4 did not
  // overflow and 0 <= y < height(), so neither `offset` nor `width * 4`
  // overflows. subspan() bounds-checks the row against the pixel memory.
  const size_t offset = static_cast<size_t>(y) * pixmap.rowBytes();
  return base::subtle::reinterpret_span<uint32_t>(
      bytes.subspan(offset, width * sizeof(uint32_t)));
}

std::optional<SkColorType> SkColorTypeWithAlpha(SkColorType color_type) {
  switch (color_type) {
    case kRGB_888x_SkColorType:
      return kRGBA_8888_SkColorType;
    case kBGR_888x_SkColorType:
      return kBGRA_8888_SkColorType;
    case kRGB_101010x_SkColorType:
      return kRGBA_1010102_SkColorType;
    case kBGR_101010x_SkColorType:
      return kBGRA_1010102_SkColorType;
    case kRGB_F16F16F16x_SkColorType:
      return kRGBA_F16_SkColorType;
    default:
      if (SkColorTypeIsAlwaysOpaque(color_type)) {
        return std::nullopt;
      }
      return color_type;
  }
}

}  // namespace skia
