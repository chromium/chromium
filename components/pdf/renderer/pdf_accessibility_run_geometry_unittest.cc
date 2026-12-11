// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/pdf/renderer/pdf_accessibility_run_geometry.h"

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <vector>

#include "base/containers/span.h"
#include "base/test/scoped_feature_list.h"
#include "pdf/accessibility_structs.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/gfx/geometry/rect_f.h"

namespace pdf {

namespace {

using chrome_pdf::AccessibilityTextRunInfo;

constexpr float kBodyFontSize = 12.0f;
constexpr uint32_t kBodyCharCount = 10;
constexpr float kMarkerFontSize = 8.0f;

// Returns a text run with `bounds`, `font_size` and `len` characters.
AccessibilityTextRunInfo CreateTextRun(const gfx::RectF& bounds,
                                       float font_size,
                                       uint32_t len) {
  AccessibilityTextRunInfo run;
  run.bounds = bounds;
  run.len = len;
  run.style.font_size = font_size;
  return run;
}

// Returns a run of body text with `bounds`.
AccessibilityTextRunInfo CreateBodyRun(const gfx::RectF& bounds) {
  return CreateTextRun(bounds, kBodyFontSize, kBodyCharCount);
}

// Returns a one-character run with `bounds`, set smaller than body text like
// a footnote marker.
AccessibilityTextRunInfo CreateMarkerRun(const gfx::RectF& bounds) {
  return CreateTextRun(bounds, kMarkerFontSize, /*len=*/1);
}

class PdfAccessibilityRunGeometryTest : public testing::Test {
 private:
  base::test::ScopedFeatureList feature_list_{
      ::features::kPdfAccessibilityHeuristicEnhancements};
};

class PdfAccessibilityRunGeometryFlagDisabledTest : public testing::Test {
 public:
  PdfAccessibilityRunGeometryFlagDisabledTest() {
    feature_list_.InitAndDisableFeature(
        ::features::kPdfAccessibilityHeuristicEnhancements);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// `DoBoundsOverlapOnLine()` takes the top and height of each span:
// `top1, height1, top2, height2`.
TEST_F(PdfAccessibilityRunGeometryTest, DoBoundsOverlapOnLine) {
  // A 25% overlap of the shorter span counts, including floating point noise.
  EXPECT_TRUE(DoBoundsOverlapOnLine(0, 20, 15, 20));
  EXPECT_TRUE(DoBoundsOverlapOnLine(0, 20, 14.999f, 20));
  EXPECT_FALSE(DoBoundsOverlapOnLine(0, 20, 16, 20));

  // Measured against the shorter span, so a small span at the bottom of a tall
  // one still counts.
  EXPECT_TRUE(DoBoundsOverlapOnLine(36, 8, 0, 40));

  // Spans that only touch or don't meet aren't on the same line.
  EXPECT_FALSE(DoBoundsOverlapOnLine(0, 20, 20, 20));
  EXPECT_FALSE(DoBoundsOverlapOnLine(0, 20, 30, 20));

  // Empty spans aren't on any line.
  EXPECT_FALSE(DoBoundsOverlapOnLine(0, 0, 0, 20));
  EXPECT_FALSE(DoBoundsOverlapOnLine(0, 20, 0, 0));
}

TEST_F(PdfAccessibilityRunGeometryTest,
       ClassifySuperOrSubScriptRelativeToHost) {
  // The host spans x from 20 to 120 and y from 100 to 120.
  const AccessibilityTextRunInfo host =
      CreateBodyRun(gfx::RectF(20, 100, 100, 20));

  // Raised runs after or before the host, like "word¹" or "¹Note".
  EXPECT_EQ(ax::mojom::TextPosition::kSuperscript,
            ClassifySuperOrSubScriptRelativeToHost(
                CreateMarkerRun(gfx::RectF(120, 96, 10, 10)), host));
  EXPECT_EQ(ax::mojom::TextPosition::kSuperscript,
            ClassifySuperOrSubScriptRelativeToHost(
                CreateMarkerRun(gfx::RectF(10, 96, 10, 10)), host));

  // A marker that ends at the host's top doesn't overlap it, but is still
  // raised on its line.
  EXPECT_EQ(ax::mojom::TextPosition::kSuperscript,
            ClassifySuperOrSubScriptRelativeToHost(
                CreateMarkerRun(gfx::RectF(120, 92, 6, 8)), host));

  // A lowered run that drops past the host's bottom.
  EXPECT_EQ(ax::mojom::TextPosition::kSubscript,
            ClassifySuperOrSubScriptRelativeToHost(
                CreateMarkerRun(gfx::RectF(120, 112, 10, 10)), host));

  // Smaller text on the host's baseline isn't raised, and small caps that share
  // the host's bottom edge aren't lowered.
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            ClassifySuperOrSubScriptRelativeToHost(
                CreateMarkerRun(gfx::RectF(120, 106, 10, 10)), host));
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            ClassifySuperOrSubScriptRelativeToHost(
                CreateMarkerRun(gfx::RectF(120, 112, 10, 8)), host));

  // A run on another line.
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            ClassifySuperOrSubScriptRelativeToHost(
                CreateMarkerRun(gfx::RectF(120, 130, 10, 10)), host));
}

TEST_F(PdfAccessibilityRunGeometryTest,
       ClassifySuperOrSubScriptRelativeToHostSizeAndDistance) {
  const AccessibilityTextRunInfo host =
      CreateBodyRun(gfx::RectF(20, 100, 100, 20));
  const gfx::RectF raised_bounds(120, 96, 10, 10);

  // The run must be smaller than the host.
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            ClassifySuperOrSubScriptRelativeToHost(
                CreateTextRun(raised_bounds, kBodyFontSize, /*len=*/1), host));

  // The run must be short, up to `kMaxSuperOrSubScriptCharCount` characters.
  EXPECT_EQ(ax::mojom::TextPosition::kSuperscript,
            ClassifySuperOrSubScriptRelativeToHost(
                CreateTextRun(raised_bounds, kMarkerFontSize,
                              kMaxSuperOrSubScriptCharCount),
                host));
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            ClassifySuperOrSubScriptRelativeToHost(
                CreateTextRun(raised_bounds, kMarkerFontSize,
                              kMaxSuperOrSubScriptCharCount + 1),
                host));

  // The gap to the host can be up to 1.5x the host's height, 30.
  EXPECT_EQ(ax::mojom::TextPosition::kSuperscript,
            ClassifySuperOrSubScriptRelativeToHost(
                CreateMarkerRun(gfx::RectF(150, 96, 10, 10)), host));
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            ClassifySuperOrSubScriptRelativeToHost(
                CreateMarkerRun(gfx::RectF(151, 96, 10, 10)), host));

  // Runs without a size are never superscripts or subscripts.
  EXPECT_EQ(
      ax::mojom::TextPosition::kNone,
      ClassifySuperOrSubScriptRelativeToHost(
          CreateTextRun(raised_bounds, /*font_size=*/0, /*len=*/1), host));
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            ClassifySuperOrSubScriptRelativeToHost(
                CreateMarkerRun(gfx::RectF(120, 96, 10, 0)), host));
  EXPECT_EQ(ax::mojom::TextPosition::kNone,
            ClassifySuperOrSubScriptRelativeToHost(
                CreateMarkerRun(raised_bounds),
                CreateTextRun(host.bounds, /*font_size=*/0, kBodyCharCount)));
}

TEST_F(PdfAccessibilityRunGeometryTest, IsSmallRaisedRun) {
  const AccessibilityTextRunInfo host =
      CreateBodyRun(gfx::RectF(20, 100, 100, 20));
  EXPECT_TRUE(
      IsSmallRaisedRun(CreateMarkerRun(gfx::RectF(120, 96, 10, 10)), host));
  EXPECT_FALSE(
      IsSmallRaisedRun(CreateMarkerRun(gfx::RectF(120, 112, 10, 10)), host));
}

TEST_F(PdfAccessibilityRunGeometryTest, AreRunsOnSameLine) {
  const AccessibilityTextRunInfo run =
      CreateBodyRun(gfx::RectF(0, 100, 50, 20));
  EXPECT_TRUE(
      AreRunsOnSameLine(run, CreateBodyRun(gfx::RectF(60, 102, 50, 20))));
  EXPECT_FALSE(
      AreRunsOnSameLine(run, CreateBodyRun(gfx::RectF(0, 130, 50, 20))));

  // A raised footnote marker that ends at the run's top is on its line.
  const AccessibilityTextRunInfo marker =
      CreateMarkerRun(gfx::RectF(50, 92, 6, 8));
  EXPECT_TRUE(AreRunsOnSameLine(run, marker));
  EXPECT_TRUE(AreRunsOnSameLine(marker, run));
}

TEST_F(PdfAccessibilityRunGeometryTest, GetLineRightEdge) {
  const std::vector<AccessibilityTextRunInfo> text_runs = {
      CreateBodyRun(gfx::RectF(0, 0, 50, 12)),
      CreateBodyRun(gfx::RectF(60, 0, 40, 12)),
      CreateBodyRun(gfx::RectF(0, 20, 80, 12)),
  };
  EXPECT_FLOAT_EQ(100, GetLineRightEdge(text_runs, 0));
  EXPECT_FLOAT_EQ(100, GetLineRightEdge(text_runs, 1));
  EXPECT_FLOAT_EQ(80, GetLineRightEdge(text_runs, 2));
}

TEST_F(PdfAccessibilityRunGeometryTest, GetLineRightEdgeStopsAtNextLine) {
  // The third run is back on the first line, but comes after a run on the next
  // line.
  const std::vector<AccessibilityTextRunInfo> text_runs = {
      CreateBodyRun(gfx::RectF(0, 0, 50, 12)),
      CreateBodyRun(gfx::RectF(0, 20, 80, 12)),
      CreateBodyRun(gfx::RectF(60, 0, 90, 12)),
  };
  EXPECT_FLOAT_EQ(50, GetLineRightEdge(text_runs, 0));
}

TEST_F(PdfAccessibilityRunGeometryTest, GetLineRightEdgeIncludesRaisedMarker) {
  // A footnote marker raised above the line's top still ends the line.
  const std::vector<AccessibilityTextRunInfo> text_runs = {
      CreateBodyRun(gfx::RectF(0, 8, 50, 12)),
      CreateMarkerRun(gfx::RectF(50, 0, 6, 8)),
  };
  EXPECT_FLOAT_EQ(56, GetLineRightEdge(text_runs, 0));
}

TEST_F(PdfAccessibilityRunGeometryTest, GetLineRightEdgeForSubset) {
  // Run 1 sits on the same line as runs 0 and 2, e.g. in a neighboring table
  // cell, so checking only `{0, 2, 3}` skips it and stops at run 3 on the next
  // line.
  const std::vector<AccessibilityTextRunInfo> text_runs = {
      CreateBodyRun(gfx::RectF(0, 0, 50, 12)),
      CreateBodyRun(gfx::RectF(150, 0, 80, 12)),
      CreateBodyRun(gfx::RectF(60, 0, 40, 12)),
      CreateBodyRun(gfx::RectF(0, 20, 120, 12)),
  };
  constexpr auto kCellRuns = std::to_array<size_t>({0, 2, 3});
  EXPECT_FLOAT_EQ(100, GetLineRightEdgeForSubset(text_runs, kCellRuns));
  EXPECT_FLOAT_EQ(120, GetLineRightEdgeForSubset(
                           text_runs, base::span(kCellRuns).subspan<2u>()));
}

TEST_F(PdfAccessibilityRunGeometryTest, OverlapsHorizontally) {
  const gfx::RectF rect(10, 0, 20, 10);
  EXPECT_TRUE(OverlapsHorizontally(rect, gfx::RectF(25, 50, 20, 10)));
  EXPECT_TRUE(OverlapsHorizontally(rect, gfx::RectF(0, 50, 100, 10)));
  // Touching edges and overlaps within `kComparisonEpsilon` don't count.
  EXPECT_FALSE(OverlapsHorizontally(rect, gfx::RectF(30, 0, 10, 10)));
  EXPECT_FALSE(OverlapsHorizontally(rect, gfx::RectF(29.995f, 0, 10, 10)));
  EXPECT_FALSE(OverlapsHorizontally(rect, gfx::RectF(40, 0, 10, 10)));
}

TEST_F(PdfAccessibilityRunGeometryTest, HasTextInGap) {
  // The gap spans x from 50 to 150 and y from 40 to 100.
  const gfx::RectF gap(50, 40, 100, 60);

  // A run fully inside the gap vertically counts, even if it extends past the
  // gap's sides.
  EXPECT_TRUE(HasTextInGap(
      std::vector{CreateBodyRun(gfx::RectF(50, 60, 40, 12))}, gap));
  EXPECT_TRUE(HasTextInGap(
      std::vector{CreateBodyRun(gfx::RectF(0, 60, 200, 12))}, gap));

  // Runs touching the gap's top or bottom still count.
  EXPECT_TRUE(HasTextInGap(
      std::vector{CreateBodyRun(gfx::RectF(50, 40, 40, 12))}, gap));
  EXPECT_TRUE(HasTextInGap(
      std::vector{CreateBodyRun(gfx::RectF(50, 88, 40, 12))}, gap));

  // Runs above, below or beside the gap don't count, and neither does a run
  // that only reaches into the gap from above.
  EXPECT_FALSE(
      HasTextInGap(std::vector{CreateBodyRun(gfx::RectF(50, 20, 100, 12)),
                               CreateBodyRun(gfx::RectF(50, 110, 100, 12)),
                               CreateBodyRun(gfx::RectF(200, 60, 40, 12)),
                               CreateBodyRun(gfx::RectF(50, 35, 40, 12))},
                   gap));
}

TEST_F(PdfAccessibilityRunGeometryFlagDisabledTest, DoBoundsOverlapOnLine) {
  // Without enhancements, the overlap must exceed 25% of the second span.
  EXPECT_FALSE(DoBoundsOverlapOnLine(0, 20, 15, 20));
  EXPECT_TRUE(DoBoundsOverlapOnLine(0, 20, 14, 20));
  EXPECT_FALSE(DoBoundsOverlapOnLine(36, 8, 0, 40));
}

TEST_F(PdfAccessibilityRunGeometryFlagDisabledTest, AreRunsOnSameLine) {
  // Without enhancements, a raised footnote marker that ends at the run's top
  // isn't on its line.
  const AccessibilityTextRunInfo run =
      CreateBodyRun(gfx::RectF(0, 100, 50, 20));
  const AccessibilityTextRunInfo marker =
      CreateMarkerRun(gfx::RectF(50, 92, 6, 8));
  EXPECT_FALSE(IsSmallRaisedRun(marker, run));
  EXPECT_FALSE(AreRunsOnSameLine(run, marker));
  EXPECT_FALSE(AreRunsOnSameLine(marker, run));
}

}  // namespace

}  // namespace pdf
