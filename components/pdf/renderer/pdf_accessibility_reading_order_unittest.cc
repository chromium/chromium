// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Unit tests for image sorting, image placement, and vertical-band block
// reordering in `pdf_accessibility_reading_order.h`.

#include "components/pdf/renderer/pdf_accessibility_reading_order.h"

#include <array>
#include <cstddef>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/test/scoped_feature_list.h"
#include "components/pdf/renderer/pdf_accessibility_layout_heuristics.h"
#include "components/pdf/renderer/pdf_accessibility_run_geometry.h"
#include "pdf/accessibility_structs.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/gfx/geometry/rect_f.h"

namespace pdf {

namespace {

using chrome_pdf::AccessibilityImageInfo;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

constexpr gfx::RectF kPageBounds(0, 0, 800, 1000);

ui::AXNodeData MakeBlock(ui::AXNodeID id,
                         const gfx::RectF& bounds,
                         ax::mojom::Role role = ax::mojom::Role::kParagraph) {
  ui::AXNodeData node;
  node.id = id;
  node.role = role;
  node.relative_bounds.bounds = bounds;
  return node;
}

size_t ImageInsertionIndexOnPage(const gfx::RectF& image,
                                 base::span<const ui::AXNodeData* const> blocks,
                                 const gfx::RectF& page_bounds) {
  return FindImageBlockInsertionIndex(
      image, blocks, page_bounds,
      ComputeHeuristicPageProperties({}, {}, page_bounds));
}

size_t ImageInsertionIndex(const gfx::RectF& image,
                           base::span<const ui::AXNodeData* const> blocks) {
  return ImageInsertionIndexOnPage(image, blocks, kPageBounds);
}

void ExpectBandOrder(std::vector<ui::AXNodeData*> blocks,
                     const std::vector<ui::AXNodeData*>& expected) {
  auto child_ids = base::ToVector(blocks, &ui::AXNodeData::id);
  SortBlockNodesByVerticalBands(blocks, child_ids);
  EXPECT_EQ(blocks, expected);
  EXPECT_EQ(child_ids, base::ToVector(expected, &ui::AXNodeData::id));
}

void ExpectImageOrder(std::vector<ui::AXNodeData*> blocks,
                      ui::AXNodeData& image,
                      size_t expected_index,
                      const std::vector<ui::AXNodeData*>& expected) {
  const size_t index =
      ImageInsertionIndex(image.relative_bounds.bounds, blocks);
  ASSERT_EQ(index, expected_index);
  blocks.insert(blocks.begin() + index, &image);
  ExpectBandOrder(std::move(blocks), expected);
}

class PdfAccessibilityReadingOrderTest : public testing::Test {
 private:
  base::test::ScopedFeatureList feature_list_{
      features::kPdfAccessibilityHeuristicEnhancements};
};

TEST_F(PdfAccessibilityReadingOrderTest, ImagesSortStablyByRunThenYThenX) {
  std::vector<AccessibilityImageInfo> images = {
      {"later run", 2, {10, 10, 40, 40}, 0},
      {"tie B", 1, {100, 200, 40, 40}, 4},
      {"lower", 1, {10, 300, 40, 40}, 2},
      {"left", 1, {20, 200, 40, 40}, 3},
      {"tie A", 1, {100, 200, 20, 20}, 1},
  };

  SortImagesInReadingOrder(images, /*is_rtl_page=*/false);

  EXPECT_THAT(base::ToVector(images, &AccessibilityImageInfo::alt_text),
              ElementsAre("left", "tie B", "tie A", "lower", "later run"));
}

TEST_F(PdfAccessibilityReadingOrderTest, RtlImagesSortStablyByRightEdge) {
  std::vector<AccessibilityImageInfo> images = {
      {"tie B", 1, {80, 200, 80, 40}, 2},
      {"narrow", 1, {100, 200, 20, 40}, 0},
      {"tie A", 1, {20, 200, 140, 40}, 1},
  };

  SortImagesInReadingOrder(images, /*is_rtl_page=*/true);

  EXPECT_THAT(base::ToVector(images, &AccessibilityImageInfo::alt_text),
              ElementsAre("tie B", "tie A", "narrow"));
}

TEST_F(PdfAccessibilityReadingOrderTest, SameRowImagesFollowRtlPageDirection) {
  auto props = ComputeHeuristicPageProperties({}, {}, kPageBounds);
  props.is_rtl = true;
  auto block = MakeBlock(1, {100, 200, 100, 20});

  EXPECT_EQ(FindImageBlockInsertionIndex({220, 200, 40, 20}, {&block},
                                         kPageBounds, props),
            0u);
  EXPECT_EQ(FindImageBlockInsertionIndex({40, 200, 40, 20}, {&block},
                                         kPageBounds, props),
            1u);
}

TEST_F(PdfAccessibilityReadingOrderTest, ImageOnPageWithoutBlocks) {
  EXPECT_EQ(ImageInsertionIndex({50, 150, 200, 40}, {}), 0u);
}

TEST_F(PdfAccessibilityReadingOrderTest, MarginImagesWithoutMatchingBlocks) {
  // Body text spilling into the margins doesn't anchor a header or footer
  // image.
  auto top = MakeBlock(1, {100, 10, 300, 20});
  auto bottom = MakeBlock(2, {100, 970, 300, 20});
  EXPECT_EQ(ImageInsertionIndex({100, 50, 40, 20}, {&top, &bottom}), 0u);
  EXPECT_EQ(ImageInsertionIndex({100, 930, 40, 20}, {&top, &bottom}), 2u);
}

TEST_F(PdfAccessibilityReadingOrderTest,
       MarginImagesMatchPageEdgeOnOffsetPage) {
  const gfx::RectF page(40, 1000, 800, 1000);
  auto body = MakeBlock(1, gfx::RectF(100, 1400, 600, 20));
  auto header = MakeBlock(2, gfx::RectF(300, 1040, 100, 20),
                          ax::mojom::Role::kSectionHeader);
  auto footer = MakeBlock(3, gfx::RectF(300, 1960, 100, 20),
                          ax::mojom::Role::kSectionFooter);
  const std::array<const ui::AXNodeData*, 3> blocks = {&body, &header, &footer};

  EXPECT_EQ(ImageInsertionIndexOnPage({100, 1040, 40, 20}, blocks, page), 1u);
  EXPECT_EQ(ImageInsertionIndexOnPage({100, 1960, 40, 20}, blocks, page), 2u);
}

TEST_F(PdfAccessibilityReadingOrderTest, FooterImageIgnoresSideMarginFooter) {
  const gfx::RectF page(0, 1000, 800, 1000);
  auto side_note = MakeBlock(1, gfx::RectF(10, 1300, 40, 20),
                             ax::mojom::Role::kSectionFooter);
  auto body = MakeBlock(2, gfx::RectF(100, 1400, 600, 20));

  EXPECT_EQ(
      ImageInsertionIndexOnPage({10, 1960, 40, 20}, {&side_note, &body}, page),
      2u);
}

TEST_F(PdfAccessibilityReadingOrderTest, WideImagePrecedesOffsetColumns) {
  auto left = MakeBlock(1, gfx::RectF(50, 450, 200, 20));
  auto right = MakeBlock(2, gfx::RectF(350, 300, 200, 20));
  const gfx::RectF image(50, 150, 500, 50);

  EXPECT_EQ(ImageInsertionIndex(image, {&left, &right}), 0u);
}

TEST_F(PdfAccessibilityReadingOrderTest, FallsBackWhenNoHorizontalOverlap) {
  auto top = MakeBlock(1, {50, 150, 200, 12});
  auto bottom = MakeBlock(2, {50, 400, 200, 12});

  // Both images are on the first line, to the right and left of `top`.
  EXPECT_EQ(ImageInsertionIndex({300, 150, 20, 20}, {&top, &bottom}), 1u);
  EXPECT_EQ(ImageInsertionIndex({10, 150, 20, 20}, {&top, &bottom}), 0u);
}

TEST_F(PdfAccessibilityReadingOrderTest,
       FallsBackWhenOnlyOverlappingBlockIsEmpty) {
  auto top = MakeBlock(1, {50, 150, 200, 12});
  auto bottom = MakeBlock(2, {50, 400, 200, 12});
  auto empty = MakeBlock(3, {300, 550, 20, 0});

  EXPECT_EQ(ImageInsertionIndex({300, 150, 20, 20}, {&top, &bottom, &empty}),
            1u);
}

TEST_F(PdfAccessibilityReadingOrderTest, ImageFollowsBodyDespiteEarlyFooter) {
  auto footer =
      MakeBlock(1, {50, 960, 200, 12}, ax::mojom::Role::kSectionFooter);
  auto body = MakeBlock(2, {50, 150, 200, 12});
  auto image = MakeBlock(3, {300, 150, 20, 20});
  ExpectImageOrder({&footer, &body}, image, 2u, {&body, &image, &footer});
}

TEST_F(PdfAccessibilityReadingOrderTest, ImagePrecedesHigherBlockInSameColumn) {
  auto left_bottom = MakeBlock(1, {50, 600, 200, 12});
  auto right = MakeBlock(2, {350, 400, 200, 12});
  auto left_top = MakeBlock(3, {50, 400, 200, 12});
  auto image = MakeBlock(4, {50, 200, 200, 40});
  ExpectImageOrder({&left_bottom, &right, &left_top}, image, 2u,
                   {&right, &image, &left_top, &left_bottom});
}

TEST_F(PdfAccessibilityReadingOrderTest, LateTitleDoesNotDisplaceColumnImage) {
  auto top = MakeBlock(1, gfx::RectF(50, 200, 200, 20));
  auto bottom = MakeBlock(2, gfx::RectF(50, 400, 200, 20));
  auto right = MakeBlock(3, gfx::RectF(350, 200, 200, 20));
  auto title =
      MakeBlock(4, gfx::RectF(50, 120, 500, 20), ax::mojom::Role::kHeading);
  const gfx::RectF image(50, 300, 200, 40);

  EXPECT_EQ(ImageInsertionIndex(image, {&top, &bottom, &right, &title}), 1u);
}

TEST_F(PdfAccessibilityReadingOrderTest, WideImageSeparatesTwoColumnSections) {
  auto left_top = MakeBlock(1, gfx::RectF(50, 150, 200, 20));
  auto left_bottom = MakeBlock(2, gfx::RectF(50, 450, 200, 20));
  auto right_top = MakeBlock(3, gfx::RectF(350, 150, 200, 20));
  auto right_bottom = MakeBlock(4, gfx::RectF(350, 450, 200, 20));
  auto image = MakeBlock(5, gfx::RectF(50, 260, 500, 100));
  // Insert after both top blocks in stream order before sorting the bands.
  ExpectImageOrder(
      {&left_top, &left_bottom, &right_top, &right_bottom}, image, 3u,
      {&left_top, &right_top, &image, &left_bottom, &right_bottom});
}

TEST_F(PdfAccessibilityReadingOrderTest, EmptyBlockList) {
  std::vector<ui::AXNodeData*> block_nodes;
  std::vector<ui::AXNodeID> page_child_ids = {100};

  SortBlockNodesByVerticalBands(block_nodes, page_child_ids);

  EXPECT_THAT(block_nodes, IsEmpty());
  EXPECT_THAT(page_child_ids, ElementsAre(100));
}

TEST_F(PdfAccessibilityReadingOrderTest, SingleBlockList) {
  ui::AXNodeData block = MakeBlock(1, gfx::RectF(10, 20, 100, 15));
  ExpectBandOrder({&block}, {&block});
}

TEST_F(PdfAccessibilityReadingOrderTest,
       OverlappingMultiColumnBlocksKeepStreamOrder) {
  // Left column starts slightly lower than right column, but overlaps
  // vertically so both stay in stream order.
  ui::AXNodeData left_col = MakeBlock(1, gfx::RectF(10, 25, 100, 40));
  ui::AXNodeData right_col = MakeBlock(2, gfx::RectF(150, 20, 100, 40));
  ExpectBandOrder({&left_col, &right_col}, {&left_col, &right_col});
}

TEST_F(PdfAccessibilityReadingOrderTest, OutOfOrderTitleMovedAboveBody) {
  // Body is emitted first (id 1), title is emitted last (id 2) but sits above.
  ui::AXNodeData body = MakeBlock(1, gfx::RectF(10, 100, 200, 40));
  ui::AXNodeData title = MakeBlock(2, gfx::RectF(10, 20, 200, 20));
  ExpectBandOrder({&body, &title}, {&title, &body});
}

TEST_F(PdfAccessibilityReadingOrderTest, FindBandCutIndexCutsAtEarlierGap) {
  // Stream indices: 0 (LeftCol), 1 (Heading), 2 (WideBody), 3 (RightCol).
  // [0: LeftCol]   [3: RightCol]   (top band)
  // --- gap ---
  // [1: Heading]                   (stays with WideBody)
  // [2: WideBody               ]
  ui::AXNodeData left_col = MakeBlock(10, gfx::RectF(10, 20, 100, 30));
  ui::AXNodeData heading = MakeBlock(11, gfx::RectF(10, 70, 100, 20));
  ui::AXNodeData wide_body = MakeBlock(12, gfx::RectF(10, 100, 250, 40));
  ui::AXNodeData right_col = MakeBlock(13, gfx::RectF(150, 20, 100, 30));
  ExpectBandOrder({&left_col, &heading, &wide_body, &right_col},
                  {&left_col, &right_col, &heading, &wide_body});
}

TEST_F(PdfAccessibilityReadingOrderTest, VerticalOverlapMustExceedEpsilon) {
  auto lower = MakeBlock(1, {0, kComparisonEpsilon, 1, 1});
  auto upper = MakeBlock(2, {0, 0, 1, 2 * kComparisonEpsilon});
  auto taller = MakeBlock(3, {0, 0, 1, 2 * kComparisonEpsilon + 0.001f});
  ExpectBandOrder({&lower, &upper}, {&upper, &lower});
  ExpectBandOrder({&lower, &taller}, {&lower, &taller});
}

TEST_F(PdfAccessibilityReadingOrderTest, StaggeredColumnsKeepStreamOrder) {
  // Each column heading sits in a gap in the other column. Only the title and
  // footer should move.
  auto footer =
      MakeBlock(1, {50, 950, 150, 14}, ax::mojom::Role::kSectionFooter);
  auto left_intro = MakeBlock(2, {50, 200, 300, 14});
  auto left_heading =
      MakeBlock(3, {50, 300, 150, 18}, ax::mojom::Role::kHeading);
  auto left_body = MakeBlock(4, {50, 330, 300, 14});
  auto right_intro = MakeBlock(5, {450, 200, 300, 14});
  auto right_heading =
      MakeBlock(6, {450, 250, 150, 18}, ax::mojom::Role::kHeading);
  auto right_body = MakeBlock(7, {450, 280, 300, 14});
  auto title = MakeBlock(8, {50, 120, 300, 20}, ax::mojom::Role::kHeading);
  ExpectBandOrder({&footer, &left_intro, &left_heading, &left_body,
                   &right_intro, &right_heading, &right_body, &title},
                  {&title, &left_intro, &left_heading, &left_body, &right_intro,
                   &right_heading, &right_body, &footer});
}

TEST_F(PdfAccessibilityReadingOrderTest, RightColumnFirstKeepsStreamOrder) {
  auto right_top = MakeBlock(1, {450, 200, 300, 14});
  auto right_bottom = MakeBlock(2, {450, 300, 300, 14});
  auto left_top = MakeBlock(3, {50, 250, 300, 14});
  auto left_bottom = MakeBlock(4, {50, 350, 300, 14});
  const std::vector<ui::AXNodeData*> blocks = {&right_top, &right_bottom,
                                               &left_top, &left_bottom};
  ExpectBandOrder(blocks, blocks);
}

TEST_F(PdfAccessibilityReadingOrderTest, NarrowHeadingBelowThreeColumns) {
  auto left = MakeBlock(1, {50, 110, 300, 29});
  auto middle = MakeBlock(2, {450, 110, 300, 29});
  auto heading = MakeBlock(3, {50, 220, 270, 18}, ax::mojom::Role::kHeading);
  auto intro = MakeBlock(4, {50, 255, 1100, 14});
  auto right = MakeBlock(5, {850, 110, 300, 29});
  ExpectBandOrder({&left, &middle, &heading, &intro, &right},
                  {&left, &middle, &right, &heading, &intro});
}

TEST_F(PdfAccessibilityReadingOrderTest,
       CuttingRightColumnKeepsLeftColumnTogether) {
  // The lower left paragraph sits in the gap between the right paragraphs.
  auto left_top = MakeBlock(1, {50, 110, 300, 29});
  auto left_bottom = MakeBlock(2, {50, 170, 300, 29});
  auto right_bottom = MakeBlock(3, {450, 230, 300, 29});
  auto right_top = MakeBlock(4, {450, 110, 300, 29});
  ExpectBandOrder({&left_top, &left_bottom, &right_bottom, &right_top},
                  {&left_top, &left_bottom, &right_top, &right_bottom});
}

TEST_F(PdfAccessibilityReadingOrderTest, NonBlockIdsStayInPlace) {
  ui::AXNodeData body = MakeBlock(1, gfx::RectF(10, 100, 200, 40));
  ui::AXNodeData title = MakeBlock(2, gfx::RectF(10, 20, 200, 20));
  std::vector<ui::AXNodeData*> block_nodes = {&body, &title};
  // IDs 99 and 100 represent non-block nodes (e.g. OCR wrappers).
  std::vector<ui::AXNodeID> page_child_ids = {99, 1, 100, 2};

  SortBlockNodesByVerticalBands(block_nodes, page_child_ids);

  EXPECT_THAT(block_nodes, ElementsAre(&title, &body));
  EXPECT_THAT(page_child_ids, ElementsAre(99, 2, 100, 1));
}

}  // namespace

}  // namespace pdf
