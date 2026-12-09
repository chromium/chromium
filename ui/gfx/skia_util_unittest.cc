// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gfx/skia_util.h"

#include <stddef.h>

#include <optional>

#include "base/check.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkColorSpace.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkRect.h"

namespace gfx {

TEST(SkiaUtilTest, BitmapsAreEqual) {
  SkBitmap a, b;
  EXPECT_TRUE(gfx::BitmapsAreEqual(a, b));  // Both bitmaps are null.

  a.allocN32Pixels(0, 0);
  EXPECT_FALSE(gfx::BitmapsAreEqual(a, b));  // isNull() differs.
  b.allocN32Pixels(10, 0);
  EXPECT_FALSE(gfx::BitmapsAreEqual(a, b));  // Dimensions differ.
  a.allocN32Pixels(0, 10);
  EXPECT_FALSE(gfx::BitmapsAreEqual(a, b));  // Dimensions still differ.
  b.allocN32Pixels(0, 10);
  EXPECT_TRUE(gfx::BitmapsAreEqual(a, b));  // Dimensions equal (but empty).
  a.allocN32Pixels(10, 10);
  EXPECT_FALSE(gfx::BitmapsAreEqual(a, b));  // Dimensions differ.
  b.allocN32Pixels(10, 10);
  EXPECT_TRUE(gfx::BitmapsAreEqual(a, b));  // Dimensions equal (non-empty).

  a.eraseColor(SK_ColorRED);
  EXPECT_FALSE(gfx::BitmapsAreEqual(a, b));  // Contents differ.
  b.eraseColor(SK_ColorGREEN);
  EXPECT_FALSE(gfx::BitmapsAreEqual(a, b));  // Contents still differ.
  b.eraseColor(SK_ColorRED);
  EXPECT_TRUE(gfx::BitmapsAreEqual(a, b));  // Contents equal.

  a.eraseColor(SK_ColorBLUE);
  EXPECT_FALSE(gfx::BitmapsAreEqual(a, b));  // Contents differ.
  b = a;
  EXPECT_TRUE(gfx::BitmapsAreEqual(a, b));  // Generation ids equal.

  a.reset();
  EXPECT_FALSE(gfx::BitmapsAreEqual(a, b));  // isNull() differs.
  b.reset();
  EXPECT_TRUE(gfx::BitmapsAreEqual(a, b));  // Both bitmaps are null.
}

TEST(SkiaUtilTest, FastHashBitmapRejectsEmptyAndUnallocatedBitmaps) {
  EXPECT_FALSE(gfx::FastHashBitmap(SkBitmap()).has_value());

  SkBitmap unallocated;
  unallocated.setInfo(SkImageInfo::MakeN32Premul(4, 4));
  EXPECT_FALSE(gfx::FastHashBitmap(unallocated).has_value());
}

TEST(SkiaUtilTest, FastHashBitmapIgnoresRowPaddingAndDetectsPixelChanges) {
  const SkImageInfo kInfo4x4 = SkImageInfo::MakeN32Premul(4, 4);
  constexpr SkColor kActiveColor = SkColorSetARGB(255, 12, 34, 56);
  constexpr SkColor kMutatedColor = SkColorSetARGB(255, 78, 90, 12);

  SkBitmap packed;
  ASSERT_TRUE(packed.tryAllocPixels(kInfo4x4));
  packed.eraseColor(kActiveColor);

  // Create two 4x4 subsets from 8x4 parents whose right-hand stride-padding
  // regions [4, 8) hold distinct pixel bytes.
  auto make_padded_subset = [&](SkColor padding_color) {
    SkBitmap parent;
    EXPECT_TRUE(parent.tryAllocPixels(SkImageInfo::MakeN32Premul(8, 4)));
    parent.eraseArea(SkIRect::MakeXYWH(0, 0, 4, 4), kActiveColor);
    parent.eraseArea(SkIRect::MakeXYWH(4, 0, 4, 4), padding_color);
    SkBitmap subset;
    EXPECT_TRUE(parent.extractSubset(&subset, SkIRect::MakeWH(4, 4)));
    return subset;
  };

  std::optional<size_t> packed_hash = gfx::FastHashBitmap(packed);
  ASSERT_TRUE(packed_hash.has_value());
  SkBitmap padded_black = make_padded_subset(SK_ColorBLACK);
  SkBitmap padded_white = make_padded_subset(SK_ColorWHITE);
  EXPECT_EQ(packed_hash, gfx::FastHashBitmap(padded_black));
  EXPECT_EQ(packed_hash, gfx::FastHashBitmap(padded_white));

  // Mutating a pixel in a non-zero row must change the hash for both packed
  // and row-padded bitmaps, and keep their hashes equal.
  packed.eraseArea(SkIRect::MakeXYWH(3, 3, 1, 1), kMutatedColor);
  padded_black.eraseArea(SkIRect::MakeXYWH(3, 3, 1, 1), kMutatedColor);
  std::optional<size_t> mutated_hash = gfx::FastHashBitmap(packed);
  ASSERT_TRUE(mutated_hash.has_value());
  EXPECT_NE(packed_hash, mutated_hash);
  EXPECT_EQ(mutated_hash, gfx::FastHashBitmap(padded_black));
}

TEST(SkiaUtilTest,
     FastHashBitmapDistinguishesDimensionsColorTypeAndColorSpace) {
  const SkImageInfo kInfo4x4 = SkImageInfo::MakeN32Premul(4, 4);
  SkBitmap packed;
  ASSERT_TRUE(packed.tryAllocPixels(kInfo4x4));
  packed.eraseColor(SkColorSetARGB(255, 12, 34, 56));

  std::optional<size_t> packed_hash = gfx::FastHashBitmap(packed);
  ASSERT_TRUE(packed_hash.has_value());

  auto reinterpret = [&](const SkImageInfo& info, size_t row_bytes) {
    SkBitmap result;
    CHECK(result.installPixels(info, packed.getPixels(), row_bytes));
    return result;
  };

  // Reshaping the same 64 pixel bytes from 4x4 to 8x2, changing color type,
  // changing alpha type, or changing color space must produce distinct hashes.
  std::optional<size_t> reshaped_hash =
      gfx::FastHashBitmap(reinterpret(SkImageInfo::MakeN32Premul(8, 2), 32));
  ASSERT_TRUE(reshaped_hash.has_value());
  EXPECT_NE(packed_hash, reshaped_hash);

  std::optional<size_t> rgba_hash = gfx::FastHashBitmap(reinterpret(
      SkImageInfo::Make(4, 4, kRGBA_8888_SkColorType, kPremul_SkAlphaType),
      16));
  std::optional<size_t> bgra_hash = gfx::FastHashBitmap(reinterpret(
      SkImageInfo::Make(4, 4, kBGRA_8888_SkColorType, kPremul_SkAlphaType),
      16));
  ASSERT_TRUE(rgba_hash.has_value());
  ASSERT_TRUE(bgra_hash.has_value());
  EXPECT_NE(rgba_hash, bgra_hash);

  std::optional<size_t> unpremul_hash = gfx::FastHashBitmap(
      reinterpret(SkImageInfo::MakeN32(4, 4, kUnpremul_SkAlphaType), 16));
  ASSERT_TRUE(unpremul_hash.has_value());
  EXPECT_NE(packed_hash, unpremul_hash);

  std::optional<size_t> srgb_hash = gfx::FastHashBitmap(
      reinterpret(kInfo4x4.makeColorSpace(SkColorSpace::MakeSRGB()), 16));
  std::optional<size_t> linear_hash = gfx::FastHashBitmap(
      reinterpret(kInfo4x4.makeColorSpace(SkColorSpace::MakeSRGBLinear()), 16));
  ASSERT_TRUE(srgb_hash.has_value());
  ASSERT_TRUE(linear_hash.has_value());
  EXPECT_NE(srgb_hash, linear_hash);
}

}  // namespace gfx
