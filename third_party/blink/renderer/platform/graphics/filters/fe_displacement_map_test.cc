// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/filters/fe_displacement_map.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/graphics/filters/fe_convolve_matrix.h"
#include "third_party/blink/renderer/platform/graphics/filters/fe_drop_shadow.h"
#include "third_party/blink/renderer/platform/graphics/filters/fe_flood.h"
#include "third_party/blink/renderer/platform/graphics/filters/fe_gaussian_blur.h"
#include "third_party/blink/renderer/platform/graphics/filters/fe_offset.h"
#include "third_party/blink/renderer/platform/graphics/filters/fe_tile.h"
#include "third_party/blink/renderer/platform/graphics/filters/filter.h"
#include "third_party/blink/renderer/platform/graphics/filters/paint_filter_builder.h"
#include "third_party/blink/renderer/platform/graphics/filters/source_graphic.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkPaint.h"

namespace blink {

namespace {

constexpr int kSize = 64;
// The primitive values below are in objectBoundingBox units, so they are
// multiplied by the 64px reference box: 3e38 overflows float to +Inf
constexpr float kOverflowingValue = 3e38f;
// 0.25 * 64px = 16px displacement, i.e. up to 8px in each direction
constexpr float kDisplacementScale = 0.25f;

enum class DisplacementInput {
  kSourceGraphic,
  kNonFiniteBlur,
  kNonFiniteOffset,
  kNonFiniteDisplacement,
  kNonFiniteDropShadow,
  kNonFiniteTileSource,
  kOversizedConvolveKernel,
  // Opaque floods that never read the source: R = G = 1 shifts by +8px,
  // R = G = 0.5 does not shift
  kShiftingFlood,
  kNeutralFlood,
};

enum class SourceKind { kUntainted, kBackdrop, kOriginTainted };

class FEDisplacementMapTest : public testing::Test {
 protected:
  // Renders feDisplacementMap(in = green flood, in2 = input) over a solid
  // source image of source_color
  SkBitmap Render(DisplacementInput input,
                  SourceKind source_kind,
                  SkColor source_color) {
    gfx::RectF box(0, 0, kSize, kSize);
    auto* filter =
        MakeGarbageCollected<Filter>(box, box, 1, Filter::kBoundingBox);
    SourceGraphic* source = filter->GetSourceGraphic();
    if (source_kind == SourceKind::kBackdrop) {
      source->SetContainsBackdrop();
    } else if (source_kind == SourceKind::kOriginTainted) {
      source->SetOriginTainted();
    }
    paint_filter_builder::PopulateSourceGraphicImageFilters(
        source, kInterpolationSpaceSRGB);

    auto* displacement = MakeGarbageCollected<FEDisplacementMap>(
        filter, CHANNEL_R, CHANNEL_G, kDisplacementScale);
    Prepare(displacement, box);
    displacement->InputEffects().push_back(
        Flood(filter, box, SkColors::kGreen));
    displacement->InputEffects().push_back(
        DisplacementSource(input, filter, box, source));

    sk_sp<PaintFilter> paint_filter =
        paint_filter_builder::Build(displacement, kInterpolationSpaceSRGB);
    SkPaint paint;
    paint.setImageFilter(PaintFilter::GetSkFilter(paint_filter.get()));

    SkBitmap source_bitmap;
    source_bitmap.allocN32Pixels(kSize, kSize);
    source_bitmap.eraseColor(source_color);
    SkBitmap result;
    result.allocN32Pixels(kSize, kSize);
    result.eraseColor(SK_ColorTRANSPARENT);
    SkCanvas canvas(result);
    canvas.drawImage(source_bitmap.asImage(), 0, 0, SkSamplingOptions(),
                     &paint);
    return result;
  }

  static testing::AssertionResult SamePixels(const SkBitmap& a,
                                             const SkBitmap& b) {
    for (int y = 0; y < kSize; ++y) {
      for (int x = 0; x < kSize; ++x) {
        if (a.getColor(x, y) != b.getColor(x, y)) {
          return testing::AssertionFailure()
                 << "first mismatch at (" << x << ", " << y << "): 0x"
                 << std::hex << a.getColor(x, y) << " vs 0x"
                 << b.getColor(x, y);
        }
      }
    }
    return testing::AssertionSuccess()
           << "all " << kSize * kSize << " pixels match";
  }

 private:
  static void Prepare(FilterEffect* effect, const gfx::RectF& box) {
    effect->SetOperatingInterpolationSpace(kInterpolationSpaceSRGB);
    effect->SetFilterPrimitiveSubregion(box);
  }

  static FilterEffect* Flood(Filter* filter,
                             const gfx::RectF& box,
                             const SkColor4f& color) {
    auto* flood = MakeGarbageCollected<FEFlood>(filter, color, 1);
    Prepare(flood, box);
    return flood;
  }

  static FilterEffect* DisplacementSource(DisplacementInput input,
                                          Filter* filter,
                                          const gfx::RectF& box,
                                          SourceGraphic* source) {
    FilterEffect* effect = nullptr;
    switch (input) {
      case DisplacementInput::kSourceGraphic:
        return source;
      case DisplacementInput::kShiftingFlood:
        return Flood(filter, box, SkColor4f{1, 1, 0, 1});
      case DisplacementInput::kNeutralFlood:
        return Flood(filter, box, SkColor4f{0.5f, 0.5f, 0, 1});
      case DisplacementInput::kNonFiniteBlur:
        effect = MakeGarbageCollected<FEGaussianBlur>(filter, kOverflowingValue,
                                                      kOverflowingValue);
        break;
      case DisplacementInput::kNonFiniteOffset:
        effect = MakeGarbageCollected<FEOffset>(filter, kOverflowingValue, 0);
        break;
      case DisplacementInput::kNonFiniteDisplacement:
        effect = MakeGarbageCollected<FEDisplacementMap>(
            filter, CHANNEL_R, CHANNEL_G, kOverflowingValue);
        // Its in; the shared grey flood added below becomes its in2
        effect->InputEffects().push_back(
            Flood(filter, box, SkColor4f{0.5f, 0.5f, 0.5f, 1}));
        break;
      case DisplacementInput::kNonFiniteDropShadow:
        effect = MakeGarbageCollected<FEDropShadow>(
            filter, 0, 0, kOverflowingValue, 0, Color::kBlack, 1);
        break;
      case DisplacementInput::kNonFiniteTileSource: {
        effect = MakeGarbageCollected<FETile>(filter);
        Prepare(effect, box);
        // The tile source is this subregion (already in pixels): its right
        // edge overflows, so Skia's Tile keeps only the outer
        // Crop(dst, nullptr), a non-null filter over the dynamic source
        FilterEffect* tile_input =
            Flood(filter, box, SkColor4f{0.5f, 0.5f, 0.5f, 0.5f});
        tile_input->SetFilterPrimitiveSubregion(
            gfx::RectF(kOverflowingValue, 0, kOverflowingValue, kSize));
        effect->InputEffects().push_back(tile_input);
        return effect;
      }
      case DisplacementInput::kOversizedConvolveKernel:
        // Valid for Blink, but 17 * 17 taps exceed Skia's 256-tap limit, so
        // the Skia filter is null
        effect = MakeGarbageCollected<FEConvolveMatrix>(
            filter, gfx::Size(17, 17), 1, 0, gfx::Vector2d(8, 8),
            FEConvolveMatrix::EDGEMODE_NONE, false, Vector<float>(17 * 17, 1));
        break;
    }
    Prepare(effect, box);
    // Half-alpha so a failed shadow Merge(nullptr, input) still exposes the
    // dynamic source underneath input
    effect->InputEffects().push_back(
        Flood(filter, box, SkColor4f{0.5f, 0.5f, 0.5f, 0.5f}));
    return effect;
  }
};

// The harness detects source-driven displacement: an untainted source used as
// in2 legitimately warps black and white sources differently
TEST_F(FEDisplacementMapTest, UntaintedSourceDrivesDisplacement) {
  EXPECT_FALSE(SamePixels(Render(DisplacementInput::kSourceGraphic,
                                 SourceKind::kUntainted, SK_ColorBLACK),
                          Render(DisplacementInput::kSourceGraphic,
                                 SourceKind::kUntainted, SK_ColorWHITE)));
}

// A tainted source must never drive displacement, including when in2 is an
// untainted primitive whose parameters overflow and cannot be lowered
TEST_F(FEDisplacementMapTest, TaintedSourceNeverDrivesDisplacement) {
  for (SourceKind source_kind :
       {SourceKind::kBackdrop, SourceKind::kOriginTainted}) {
    for (DisplacementInput input :
         {DisplacementInput::kSourceGraphic, DisplacementInput::kNonFiniteBlur,
          DisplacementInput::kNonFiniteOffset,
          DisplacementInput::kNonFiniteDisplacement,
          DisplacementInput::kNonFiniteDropShadow,
          DisplacementInput::kNonFiniteTileSource,
          DisplacementInput::kOversizedConvolveKernel}) {
      SCOPED_TRACE(testing::Message()
                   << "source_kind " << static_cast<int>(source_kind)
                   << ", input " << static_cast<int>(input));
      EXPECT_TRUE(SamePixels(Render(input, source_kind, SK_ColorBLACK),
                             Render(input, source_kind, SK_ColorWHITE)));
    }
  }
}

// An in2 that never reads the source still drives displacement over a
// tainted source, exactly as over an untainted one
TEST_F(FEDisplacementMapTest, UntaintedIn2DrivesDisplacementOverTaintedSource) {
  SkBitmap untainted = Render(DisplacementInput::kShiftingFlood,
                              SourceKind::kUntainted, SK_ColorBLACK);
  for (SourceKind source_kind :
       {SourceKind::kBackdrop, SourceKind::kOriginTainted}) {
    SCOPED_TRACE(static_cast<int>(source_kind));
    SkBitmap shifted =
        Render(DisplacementInput::kShiftingFlood, source_kind, SK_ColorBLACK);
    EXPECT_FALSE(SamePixels(shifted, Render(DisplacementInput::kNeutralFlood,
                                            source_kind, SK_ColorBLACK)));
    EXPECT_TRUE(SamePixels(shifted, untainted));
  }
}

}  // namespace

}  // namespace blink
