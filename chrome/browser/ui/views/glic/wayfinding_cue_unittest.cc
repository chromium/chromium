// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/glic/wayfinding_cue.h"

#include <algorithm>

#include "base/functional/callback_helpers.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/animation/linear_animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/view.h"

namespace glic {
namespace {

constexpr gfx::Size kCanvasSize(140, 40);

// A pill-shaped button, inset from the canvas.
SkRRect PillShape() {
  return SkRRect::MakeRectXY(SkRect::MakeXYWH(10, 6, 120, 28), 14, 14);
}

// A narrow split button whose left corners are wider than half its width.
SkRRect NarrowSplitShape() {
  const SkVector left = {16, 14};
  const SkVector right = {4, 4};
  const SkVector radii[4] = {left, right, right, left};
  SkRRect shape;
  shape.setRectRadii(SkRect::MakeXYWH(50, 6, 28, 28), radii);
  return shape;
}

// A button too narrow for its corners, which Skia scales down to fit.
SkRRect TooNarrowShape() {
  const SkVector left = {17, 17};
  const SkVector right = {2, 2};
  const SkVector radii[4] = {left, right, right, left};
  SkRRect shape;
  shape.setRectRadii(SkRect::MakeXYWH(60, 6, 13, 28), radii);
  return shape;
}

int GetAlpha(const SkBitmap& bitmap, int x, int y) {
  return SkColorGetA(bitmap.getColor(x, y));
}

// Whether the pixel at `x`, `y` lies wholly inside `shape`.
bool IsInside(const SkRRect& shape, int x, int y) {
  return shape.contains(SkRect::MakeXYWH(x, y, 1, 1));
}

// The most opaque pixel at least `from` and less than `to` pixels inside
// `shape`'s edge.
int GetMaxAlphaInBand(const SkBitmap& bitmap,
                      const SkRRect& shape,
                      float from,
                      float to) {
  SkRRect outer;
  SkRRect inner;
  shape.inset(from, from, &outer);
  shape.inset(to, to, &inner);
  int max_alpha = 0;
  for (int y = 0; y < bitmap.height(); ++y) {
    for (int x = 0; x < bitmap.width(); ++x) {
      if (IsInside(outer, x, y) && !IsInside(inner, x, y)) {
        max_alpha = std::max(max_alpha, GetAlpha(bitmap, x, y));
      }
    }
  }
  return max_alpha;
}

struct PaintedPixels {
  int inside = 0;
  int outside = 0;
};

// Whether the center of the pixel at `x`, `y` lies inside `shape`.
bool IsCenterInside(const SkRRect& shape, int x, int y) {
  return shape.contains(SkRect::MakeXYWH(x + 0.49f, y + 0.49f, 0.02f, 0.02f));
}

// Counts painted pixels inside `shape`, and ones beyond its antialiased edge.
PaintedPixels CountPaintedPixels(const SkBitmap& bitmap, const SkRRect& shape) {
  SkRRect edge;
  shape.outset(1, 1, &edge);
  PaintedPixels pixels;
  for (int y = 0; y < bitmap.height(); ++y) {
    for (int x = 0; x < bitmap.width(); ++x) {
      if (GetAlpha(bitmap, x, y) == 0) {
        continue;
      }
      if (IsInside(shape, x, y)) {
        ++pixels.inside;
      } else if (!IsCenterInside(edge, x, y)) {
        ++pixels.outside;
      }
    }
  }
  return pixels;
}

// Counts the paints scheduled on it.
class PaintCountingView : public views::View {
 public:
  int scheduled_paints() const { return scheduled_paints_; }

 private:
  // views::View:
  void OnDidSchedulePaint(const gfx::Rect& rect) override {
    ++scheduled_paints_;
  }

  int scheduled_paints_ = 0;
};

class WayfindingCueTest : public testing::Test {
 public:
  WayfindingCueTest() {
    spark_.SetPaintToLayer();
    open_spark_.SetPaintToLayer();
  }

 protected:
  // Plays the cue and moves it to `elapsed` after it started.
  void PlayTo(base::TimeDelta elapsed) {
    cue_.Play();
    gfx::AnimationTestApi animation(&cue_.animation_for_testing());
    animation.SetStartTime(start_);
    animation.Step(start_ + elapsed);
  }

  SkBitmap Paint(const SkRRect& shape) {
    gfx::Canvas canvas(kCanvasSize, /*image_scale=*/1.0f, /*is_opaque=*/false);
    cue_.Paint(canvas, shape);
    return canvas.GetBitmap();
  }

  WayfindingCue& cue() { return cue_; }
  const PaintCountingView& host() const { return host_; }

 private:
  base::test::TaskEnvironment task_environment_;
  PaintCountingView host_;
  views::View spark_;
  views::View open_spark_;
  WayfindingCue cue_{&host_, &spark_, &open_spark_, base::DoNothing(),
                     base::DoNothing()};
  const base::TimeTicks start_ = base::TimeTicks::Now();
};

TEST_F(WayfindingCueTest, GlowStaysInsideShape) {
  PlayTo(base::Milliseconds(400));
  const PaintedPixels pixels =
      CountPaintedPixels(Paint(PillShape()), PillShape());
  EXPECT_GT(pixels.inside, 0);
  EXPECT_EQ(pixels.outside, 0);
}

TEST_F(WayfindingCueTest, GlowWithReducedMotionStaysInsideShape) {
  auto reduced_motion =
      gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(true);
  PlayTo(base::Milliseconds(500));
  const PaintedPixels pixels =
      CountPaintedPixels(Paint(PillShape()), PillShape());
  EXPECT_GT(pixels.inside, 0);
  EXPECT_EQ(pixels.outside, 0);
}

TEST_F(WayfindingCueTest, GlowIsBrightestAtTheEdge) {
  PlayTo(base::Milliseconds(400));
  const SkBitmap bitmap = Paint(PillShape());
  EXPECT_GT(GetMaxAlphaInBand(bitmap, PillShape(), 0, 1),
            GetMaxAlphaInBand(bitmap, PillShape(), 3, 4));
}

TEST_F(WayfindingCueTest, NarrowSplitShapeGlowStaysInside) {
  PlayTo(base::Milliseconds(400));
  const PaintedPixels pixels =
      CountPaintedPixels(Paint(NarrowSplitShape()), NarrowSplitShape());
  EXPECT_GT(pixels.inside, 0);
  EXPECT_EQ(pixels.outside, 0);
}

TEST_F(WayfindingCueTest, TooNarrowShapeGlowStaysInside) {
  PlayTo(base::Milliseconds(400));
  const PaintedPixels pixels =
      CountPaintedPixels(Paint(TooNarrowShape()), TooNarrowShape());
  EXPECT_GT(pixels.inside, 0);
  EXPECT_EQ(pixels.outside, 0);
}

TEST_F(WayfindingCueTest, NothingPaintedWhenIdle) {
  const PaintedPixels pixels =
      CountPaintedPixels(Paint(PillShape()), PillShape());
  EXPECT_EQ(pixels.inside + pixels.outside, 0);
}

TEST_F(WayfindingCueTest, NothingPaintedAfterTraceEnds) {
  PlayTo(base::Milliseconds(900));
  ASSERT_TRUE(cue().is_animating());
  const PaintedPixels pixels =
      CountPaintedPixels(Paint(PillShape()), PillShape());
  EXPECT_EQ(pixels.inside + pixels.outside, 0);
}

TEST_F(WayfindingCueTest, StopRepaintsToClearTheGlow) {
  PlayTo(base::Milliseconds(400));
  const int paints = host().scheduled_paints();
  cue().Stop();
  EXPECT_GT(host().scheduled_paints(), paints);
}

TEST_F(WayfindingCueTest, NothingPaintedAfterStop) {
  PlayTo(base::Milliseconds(400));
  cue().Stop();
  const PaintedPixels pixels =
      CountPaintedPixels(Paint(PillShape()), PillShape());
  EXPECT_EQ(pixels.inside + pixels.outside, 0);
}

}  // namespace
}  // namespace glic
