// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "skia/ext/skia_utils_base.h"

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <limits>

#include "base/containers/span.h"
#include "base/strings/string_view_util.h"
#include "base/test/gtest_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkData.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkPixmap.h"

namespace skia {
namespace {

#define EXPECT_EQ_BITMAP(a, b)                               \
  do {                                                       \
    EXPECT_EQ(a.pixmap().addr(), b.pixmap().addr());         \
    EXPECT_EQ(a.pixmap().rowBytes(), b.pixmap().rowBytes()); \
    EXPECT_EQ(a.pixmap().info(), b.pixmap().info());         \
  } while (false)

TEST(SkiaUtilsBase, ConvertNullToN32) {
  SkBitmap bitmap;
  SkBitmap out;
  EXPECT_TRUE(SkBitmapToN32OpaqueOrPremul(bitmap, &out));
  // Returned a copy of the input bitmap.
  EXPECT_EQ_BITMAP(bitmap, out);
}

TEST(SkiaUtilsBase, ConvertValidToN32) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(10, 12);
  SkBitmap out;
  EXPECT_TRUE(SkBitmapToN32OpaqueOrPremul(bitmap, &out));
  // Returned a copy of the input bitmap.
  EXPECT_EQ_BITMAP(bitmap, out);
}

TEST(SkiaUtilsBase, ConvertWeirdStrideToN32) {
  int width = 10;
  int height = 12;

  SkBitmap bitmap;
  // Stride is > 4 * width.
  bitmap.allocPixels(SkImageInfo::MakeN32(width, height, kPremul_SkAlphaType),
                     width * 4 + 4);

  SkBitmap out;
  EXPECT_TRUE(SkBitmapToN32OpaqueOrPremul(bitmap, &out));
  // The stride was converted.
  EXPECT_NE(bitmap.rowBytes(), out.rowBytes());
  EXPECT_EQ(out.rowBytes(), width * 4u);
}

TEST(SkiaUtilsBase, ConvertWeirdFormatToN32) {
  int width = 10;
  int height = 12;

  // A format smaller than N32.
  {
    SkBitmap bitmap;
    bitmap.allocPixels(SkImageInfo::MakeA8(width, height));

    SkBitmap out;
    EXPECT_TRUE(SkBitmapToN32OpaqueOrPremul(bitmap, &out));
    // The format was converted.
    EXPECT_NE(bitmap.rowBytes(), out.rowBytes());
    EXPECT_NE(bitmap.info().colorType(), out.info().colorType());
    EXPECT_EQ(out.rowBytes(), width * 4u);
    EXPECT_EQ(out.info().colorType(), kN32_SkColorType);
  }

  // A format larger than N32.
  {
    SkBitmap bitmap;
    bitmap.allocPixels(SkImageInfo::Make(width, height, kRGBA_F16_SkColorType,
                                         kPremul_SkAlphaType));

    SkBitmap out;
    EXPECT_TRUE(SkBitmapToN32OpaqueOrPremul(bitmap, &out));
    // The format was converted.
    EXPECT_NE(bitmap.rowBytes(), out.rowBytes());
    EXPECT_NE(bitmap.info().colorType(), out.info().colorType());
    EXPECT_EQ(out.rowBytes(), width * 4u);
    EXPECT_EQ(out.info().colorType(), kN32_SkColorType);
  }
}

TEST(SkiaUtilsBase, ConvertSkColorToHexString) {
  EXPECT_EQ(SkColorToHexString(SK_ColorBLUE), "#0000FF");
  EXPECT_EQ(SkColorToHexString(SK_ColorRED), "#FF0000");
  EXPECT_EQ(SkColorToHexString(SK_ColorGREEN), "#00FF00");
  EXPECT_EQ(SkColorToHexString(SK_ColorWHITE), "#FFFFFF");
}

TEST(SkiaUtilsBase, ConvertSkDataToByteSpan) {
  sk_sp<SkData> sk_data = SkData::MakeWithCString("foobar");
  base::span<const uint8_t> span = as_byte_span(*sk_data);
  EXPECT_EQ(span.size(), 6u /* "foobar" */ + 1u /* NUL character */);
  EXPECT_EQ(0, span[6]);
  EXPECT_EQ("foobar", base::as_string_view(span.first(6u)));
}

TEST(SkiaUtilsBase, ConvertSkDataToWritableByteSpan) {
  sk_sp<SkData> sk_data = SkData::MakeWithCString("foobar");
  base::span<uint8_t> span = as_writable_byte_span(*sk_data);
  EXPECT_EQ(span.size(), 6u /* "foobar" */ + 1u /* NUL character */);
  EXPECT_EQ(0, span[6]);
  span[3] = 't';
  span[4] = 'e';
  EXPECT_EQ("footer", base::as_string_view(as_byte_span(*sk_data).first(6u)));
}

TEST(SkiaUtilsBase, ConvertSkPixmapToByteSpan) {
  // A 3x2 kRGBA_8888 image with 16 bytes per row. The span ends after the last
  // pixel of the last row, excluding that row's padding.
  constexpr size_t kRowBytes = 16;
  std::array<uint8_t, 2 * kRowBytes> pixels = {};
  const SkPixmap pixmap(
      SkImageInfo::Make(3, 2, kRGBA_8888_SkColorType, kPremul_SkAlphaType),
      pixels.data(), kRowBytes);

  base::span<const uint8_t> span = as_byte_span(pixmap);
  EXPECT_EQ(span.data(), pixels.data());
  EXPECT_EQ(span.size(), kRowBytes + 3 * 4);

  base::span<uint8_t> writable_span = as_writable_byte_span(pixmap);
  EXPECT_EQ(writable_span.data(), pixels.data());
  EXPECT_EQ(writable_span.size(), kRowBytes + 3 * 4);
  writable_span[kRowBytes] = 42;
  EXPECT_EQ(pixels[kRowBytes], 42);
}

TEST(SkiaUtilsBase, ConvertEmptySkPixmapToByteSpan) {
  EXPECT_TRUE(as_byte_span(SkPixmap()).empty());
  EXPECT_TRUE(as_writable_byte_span(SkPixmap()).empty());

  // A pixmap with dimensions but no pixels.
  const SkPixmap no_pixels(SkImageInfo::MakeN32Premul(3, 2), nullptr, 12);
  EXPECT_TRUE(as_byte_span(no_pixels).empty());
  EXPECT_TRUE(as_writable_byte_span(no_pixels).empty());
}

TEST(SkiaUtilsBase, MakeSkPixmap) {
  const SkImageInfo info =
      SkImageInfo::Make(3, 2, kRGBA_8888_SkColorType, kPremul_SkAlphaType);
  constexpr size_t kRowBytes = 16;
  std::array<uint8_t, 2 * kRowBytes> pixels = {};

  // Default row bytes.
  std::optional<SkPixmap> pixmap = MakeSkPixmap(info, pixels);
  ASSERT_TRUE(pixmap);
  EXPECT_EQ(pixmap->info(), info);
  EXPECT_EQ(pixmap->addr(), pixels.data());
  EXPECT_EQ(pixmap->rowBytes(), info.minRowBytes());

  // Explicit row bytes. The last row's padding need not be present.
  pixmap = MakeSkPixmap(info, base::span(pixels).first(kRowBytes + 3 * 4),
                        kRowBytes);
  ASSERT_TRUE(pixmap);
  EXPECT_EQ(pixmap->addr(), pixels.data());
  EXPECT_EQ(pixmap->rowBytes(), kRowBytes);

  // The span is too small.
  EXPECT_FALSE(MakeSkPixmap(
      info, base::span(pixels).first(kRowBytes + 3 * 4 - 1), kRowBytes));

  // Row bytes smaller than the width.
  EXPECT_FALSE(MakeSkPixmap(info, pixels, 3 * 4 - 4));

  // Row bytes that are not a multiple of the pixel size.
  EXPECT_FALSE(MakeSkPixmap(info, pixels, 13));

  // Row bytes so large that the size overflows.
  EXPECT_FALSE(MakeSkPixmap(info, pixels, SIZE_MAX / 4 * 4));
}

constexpr int kRow32Width = 5;
constexpr int kRow32Height = 3;

uint32_t Row32PixelValue(int x, int y) {
  return static_cast<uint32_t>(y * 1000 + x);
}

// Allocates an N32 bitmap whose pixel (x, y) holds Row32PixelValue(x, y). Rows
// are padded by `extra_row_bytes` bytes.
SkBitmap MakeRow32Bitmap(size_t extra_row_bytes = 0) {
  const SkImageInfo info =
      SkImageInfo::MakeN32Premul(kRow32Width, kRow32Height);
  SkBitmap bitmap;
  bitmap.allocPixels(info, info.minRowBytes() + extra_row_bytes);
  for (int y = 0; y < kRow32Height; ++y) {
    for (int x = 0; x < kRow32Width; ++x) {
      *bitmap.getAddr32(x, y) = Row32PixelValue(x, y);
    }
  }
  return bitmap;
}

void ExpectRow32(base::span<const uint32_t> row, int y) {
  std::array<uint32_t, kRow32Width> expected;
  for (size_t x = 0; x < expected.size(); ++x) {
    expected[x] = Row32PixelValue(static_cast<int>(x), y);
  }
  EXPECT_EQ(row, base::span(expected));
}

TEST(SkiaUtilsBase, SkPixmapRow32) {
  // Padded rows check that each row holds `width()` pixels, not `rowBytes()`.
  for (size_t extra_row_bytes : {0u, 12u}) {
    SkBitmap bitmap = MakeRow32Bitmap(extra_row_bytes);
    const SkPixmap& pixmap = bitmap.pixmap();
    for (int y = 0; y < kRow32Height; ++y) {
      base::span<const uint32_t> row = SkPixmapRow32(pixmap, y);
      EXPECT_EQ(row.data(), pixmap.addr32(0, y));
      ExpectRow32(row, y);

      base::span<uint32_t> writable_row = SkPixmapWritableRow32(pixmap, y);
      EXPECT_EQ(writable_row.data(), row.data());
      EXPECT_EQ(writable_row.size(), row.size());
    }
  }
}

TEST(SkiaUtilsBase, SkPixmapRow32LastRowAndColumnOffset) {
  SkBitmap bitmap = MakeRow32Bitmap();
  base::span<const uint32_t> row =
      SkPixmapRow32(bitmap.pixmap(), kRow32Height - 1);
  base::span<const uint32_t> tail = row.subspan(2u);
  EXPECT_EQ(tail.data(), bitmap.getAddr32(2, kRow32Height - 1));
  EXPECT_EQ(tail.size(), static_cast<size_t>(kRow32Width - 2));
  EXPECT_EQ(tail[0], Row32PixelValue(2, kRow32Height - 1));
  EXPECT_EQ(tail.back(), Row32PixelValue(kRow32Width - 1, kRow32Height - 1));
  EXPECT_TRUE(row.subspan(static_cast<size_t>(kRow32Width)).empty());
}

TEST(SkiaUtilsBase, SkPixmapWritableRow32) {
  SkBitmap bitmap = MakeRow32Bitmap(/*extra_row_bytes=*/8);
  SkPixmapWritableRow32(bitmap.pixmap(), 1)[3] = 0x12345678u;
  EXPECT_EQ(*bitmap.getAddr32(3, 1), 0x12345678u);
  SkPixmapWritableRow32(bitmap.pixmap(), kRow32Height - 1)[kRow32Width - 1] =
      0xCAFEu;
  EXPECT_EQ(*bitmap.getAddr32(kRow32Width - 1, kRow32Height - 1), 0xCAFEu);
}

TEST(SkiaUtilsBase, SkPixmapRow32ZeroWidthIsEmpty) {
  SkBitmap bitmap;
  bitmap.setInfo(SkImageInfo::MakeN32Premul(0, kRow32Height));
  EXPECT_TRUE(SkPixmapRow32(bitmap.pixmap(), 0).empty());
  EXPECT_TRUE(SkPixmapWritableRow32(bitmap.pixmap(), kRow32Height - 1).empty());
}

TEST(SkiaUtilsBaseDeathTest, SkPixmapRow32OutOfRange) {
  SkBitmap bitmap = MakeRow32Bitmap();
  EXPECT_CHECK_DEATH(SkPixmapRow32(bitmap.pixmap(), -1));
  EXPECT_CHECK_DEATH(SkPixmapRow32(bitmap.pixmap(), kRow32Height));
  EXPECT_CHECK_DEATH(SkPixmapWritableRow32(bitmap.pixmap(), -1));
  EXPECT_CHECK_DEATH(SkPixmapWritableRow32(bitmap.pixmap(), kRow32Height));
}

TEST(SkiaUtilsBaseDeathTest, SkPixmapRow32OutOfRangeWrapsToValidOffset) {
  // computeByteSize() ignores rowBytes() for the last row, so a 1-row pixmap
  // accepts any aligned rowBytes() >= width() * 4. With 4 * kRowBytes =
  // 2^(bits in size_t), `y * rowBytes()` is 0 for y = 4 and y = -4, which
  // would alias row 0.
  SkBitmap bitmap;
  bitmap.allocPixels(SkImageInfo::MakeN32Premul(kRow32Width, 1));
  constexpr size_t kRowBytes = std::numeric_limits<size_t>::max() / 4 + 1;
  const SkPixmap one_row(bitmap.info(), bitmap.getPixels(), kRowBytes);
  EXPECT_EQ(SkPixmapRow32(one_row, 0).data(), one_row.addr32());
  EXPECT_CHECK_DEATH(SkPixmapRow32(one_row, 4));
  EXPECT_CHECK_DEATH(SkPixmapWritableRow32(one_row, -4));
}

TEST(SkiaUtilsBaseDeathTest, SkPixmapRow32WrongBytesPerPixel) {
  SkBitmap alpha8;
  alpha8.allocPixels(SkImageInfo::MakeA8(kRow32Width, kRow32Height));
  EXPECT_CHECK_DEATH(SkPixmapRow32(alpha8.pixmap(), 0));

  SkBitmap f16;
  f16.allocPixels(SkImageInfo::Make(
      kRow32Width, kRow32Height, kRGBA_F16_SkColorType, kPremul_SkAlphaType));
  EXPECT_CHECK_DEATH(SkPixmapWritableRow32(f16.pixmap(), 0));

  // kUnknown_SkColorType: 0 bytes per pixel.
  EXPECT_CHECK_DEATH(SkPixmapRow32(SkPixmap(), 0));
}

TEST(SkiaUtilsBaseDeathTest, SkPixmapRow32NoPixels) {
  const SkPixmap no_pixels(
      SkImageInfo::MakeN32Premul(kRow32Width, kRow32Height), nullptr,
      kRow32Width * 4);
  EXPECT_CHECK_DEATH(SkPixmapRow32(no_pixels, 0));
  EXPECT_CHECK_DEATH(SkPixmapWritableRow32(no_pixels, kRow32Height - 1));
}

TEST(SkiaUtilsBaseDeathTest, SkPixmapRow32InvalidRowBytes) {
  SkBitmap bitmap = MakeRow32Bitmap();
  // Row bytes smaller than `width() * 4` would make rows overlap.
  const SkPixmap too_small(bitmap.info(), bitmap.getPixels(),
                           bitmap.rowBytes() - 4);
  EXPECT_CHECK_DEATH(SkPixmapRow32(too_small, 0));

  // Row bytes must be a multiple of the pixel size.
  SkBitmap padded = MakeRow32Bitmap(/*extra_row_bytes=*/4);
  const SkPixmap misaligned(padded.info(), padded.getPixels(),
                            padded.info().minRowBytes() + 2);
  EXPECT_CHECK_DEATH(SkPixmapRow32(misaligned, 0));
}

TEST(SkiaUtilsBaseDeathTest, SkPixmapRow32InvalidByteSize) {
  SkBitmap bitmap = MakeRow32Bitmap();

  // Row bytes are aligned and large enough, but 2 * kWrappingRowBytes is
  // 2^(bits in size_t), so the last row's offset wraps around to 0 and would
  // alias row 0.
  static_assert(kRow32Height == 3);
  constexpr size_t kWrappingRowBytes =
      std::numeric_limits<size_t>::max() / 2 + 1;
  const SkPixmap wrapping(bitmap.info(), bitmap.getPixels(), kWrappingRowBytes);
  EXPECT_CHECK_DEATH(SkPixmapRow32(wrapping, 0));
  EXPECT_CHECK_DEATH(SkPixmapRow32(wrapping, kRow32Height - 1));

  // Skia's computeByteSize() rejects images of 2 GiB or more.
  const SkPixmap too_large(bitmap.info(), bitmap.getPixels(), size_t{1} << 30);
  EXPECT_CHECK_DEATH(SkPixmapWritableRow32(too_large, 0));
}

}  // namespace
}  // namespace skia
