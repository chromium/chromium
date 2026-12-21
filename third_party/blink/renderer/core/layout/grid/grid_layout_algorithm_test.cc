// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/grid/grid_layout_algorithm.h"

#include "build/build_config.h"
#include "third_party/blink/renderer/core/css/resolver/style_resolver.h"
#include "third_party/blink/renderer/core/layout/base_layout_algorithm_test.h"
#include "third_party/blink/renderer/core/layout/gap/grid_gap_geometry.h"
#include "third_party/blink/renderer/core/layout/grid/grid_layout_utils.h"
#include "third_party/blink/renderer/core/layout/grid/grid_track_sizing_algorithm.h"
#include "third_party/blink/renderer/core/layout/length_utils.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/layout/tree_traversal_utils.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"

namespace blink {

namespace {

#define EXPECT_RANGE(expected_start, expected_count, range) \
  EXPECT_EQ(expected_start, range.start_line);              \
  EXPECT_EQ(expected_count, range.track_count);             \
  EXPECT_FALSE(range.IsCollapsed());
#define EXPECT_GRID_AREA(area, expected_column_start, expected_column_end, \
                         expected_row_start, expected_row_end)             \
  EXPECT_EQ(area.columns.StartLine(), expected_column_start);              \
  EXPECT_EQ(area.columns.EndLine(), expected_column_end);                  \
  EXPECT_EQ(area.rows.StartLine(), expected_row_start);                    \
  EXPECT_EQ(area.rows.EndLine(), expected_row_end);

}  // namespace

class GridLayoutAlgorithmTest : public BaseLayoutAlgorithmTest {
 protected:
  void SetUp() override { BaseLayoutAlgorithmTest::SetUp(); }

  GridSizingTree BuildGridGeometry(const GridLayoutAlgorithm& algorithm) {
    auto grid_sizing_tree = BuildGridSizingTree<GridLayoutAlgorithm>(
        algorithm, algorithm.BuildGridLineResolver());

    algorithm.InitializeTrackSizes(&grid_sizing_tree);
    algorithm.CompleteTrackSizingAlgorithm(
        kForColumns, SizingConstraint::kLayout, &grid_sizing_tree);
    algorithm.CompleteTrackSizingAlgorithm(kForRows, SizingConstraint::kLayout,
                                           &grid_sizing_tree);

    layout_data_ = &grid_sizing_tree.LayoutData();
    for (const auto& grid_item : grid_sizing_tree.GetGridItems()) {
      GridItemCachedData item_data;

      item_data.available_row_size =
          grid_item.CalculateAvailableSize(layout_data_->Rows());
      item_data.column_span_properties = grid_item.column_span_properties;
      item_data.row_span_properties = grid_item.row_span_properties;
      item_data.resolved_position = grid_item.resolved_position;
      grid_items_data_.emplace_back(std::move(item_data));
    }
    return grid_sizing_tree;
  }

  GridSizingTree BuildSizingTreeForElement(const char* id) {
    BlockNode node(GetLayoutBoxByElementId(id));
    const auto space = ConstructBlockLayoutTestConstraintSpace(
        {WritingMode::kHorizontalTb, TextDirection::kLtr},
        LogicalSize(LayoutUnit(1000), kIndefiniteSize),
        /*stretch_inline_size_if_auto=*/true,
        /*is_new_formatting_context=*/true);
    const auto geometry =
        CalculateInitialFragmentGeometry(space, node, /*break_token=*/nullptr);
    GridLayoutAlgorithm algorithm({node, geometry, space});
    return BuildGridSizingTree<GridLayoutAlgorithm>(
        algorithm, algorithm.BuildGridLineResolver());
  }

  const GridSizingTrackCollection& TrackCollection(
      GridTrackSizingDirection track_direction) {
    const auto& track_collection = (track_direction == kForColumns)
                                       ? layout_data_->Columns()
                                       : layout_data_->Rows();
    return To<GridSizingTrackCollection>(track_collection);
  }

  const GridRangeVector& Ranges(GridTrackSizingDirection track_direction) {
    return TrackCollection(track_direction).ranges_;
  }

  // Helper methods to access private data on `GridLayoutAlgorithm`. This class
  // is a friend of `GridLayoutAlgorithm` but the individual tests are not.
  wtf_size_t GridItemCount() { return grid_items_data_.size(); }

  Vector<LayoutUnit> GridItemsAvailableRowSize() {
    Vector<LayoutUnit> results;
    for (const auto& item_data : grid_items_data_) {
      results.push_back(item_data.available_row_size);
    }
    return results;
  }

  Vector<GridArea> GridItemGridAreas() {
    Vector<GridArea> results;
    for (const auto& item_data : grid_items_data_) {
      results.push_back(item_data.resolved_position);
    }
    return results;
  }

  Vector<wtf_size_t> GridItemsWithColumnSpanProperty(
      TrackSpanProperties::PropertyId property) {
    Vector<wtf_size_t> results;
    for (wtf_size_t i = 0; i < grid_items_data_.size(); ++i) {
      if (grid_items_data_[i].column_span_properties.HasProperty(property)) {
        results.push_back(i);
      }
    }
    return results;
  }

  Vector<wtf_size_t> GridItemsWithRowSpanProperty(
      TrackSpanProperties::PropertyId property) {
    Vector<wtf_size_t> results;
    for (wtf_size_t i = 0; i < grid_items_data_.size(); ++i) {
      if (grid_items_data_[i].row_span_properties.HasProperty(property)) {
        results.push_back(i);
      }
    }
    return results;
  }

  Vector<LayoutUnit> BaseSizes(GridTrackSizingDirection track_direction) {
    const auto& collection = TrackCollection(track_direction);

    Vector<LayoutUnit> base_sizes;
    for (auto set_iterator = collection.GetConstSetIterator();
         !set_iterator.IsAtEnd(); set_iterator.MoveToNextSet()) {
      base_sizes.push_back(set_iterator.CurrentSet().BaseSize());
    }
    return base_sizes;
  }

  Vector<LayoutUnit> GrowthLimits(GridTrackSizingDirection track_direction) {
    const auto& collection = TrackCollection(track_direction);

    Vector<LayoutUnit> growth_limits;
    for (auto set_iterator = collection.GetConstSetIterator();
         !set_iterator.IsAtEnd(); set_iterator.MoveToNextSet()) {
      growth_limits.push_back(set_iterator.CurrentSet().GrowthLimit());
    }
    return growth_limits;
  }

  const PhysicalBoxFragment* RunBlockLayoutAlgorithm(Element* element) {
    BlockNode container(element->GetLayoutBox());
    ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
        {WritingMode::kHorizontalTb, TextDirection::kLtr},
        LogicalSize(LayoutUnit(1000), kIndefiniteSize));
    return BaseLayoutAlgorithmTest::RunBlockLayoutAlgorithm(container, space);
  }

  String DumpFragmentTree(Element* element) {
    auto* fragment = RunBlockLayoutAlgorithm(element);
    return DumpFragmentTree(fragment);
  }

  String DumpFragmentTree(const blink::PhysicalBoxFragment* fragment) {
    PhysicalFragment::DumpFlags flags = {
        PhysicalFragment::DumpFlag::kHeaderText,
        PhysicalFragment::DumpFlag::kSubtree,
        PhysicalFragment::DumpFlag::kIndentation,
        PhysicalFragment::DumpFlag::kOffset, PhysicalFragment::DumpFlag::kSize};

    return fragment->DumpFragmentTree(flags);
  }

 private:
  struct GridItemCachedData {
    LayoutUnit available_row_size;
    TrackSpanProperties column_span_properties;
    TrackSpanProperties row_span_properties;
    GridArea resolved_position;
  };

  Vector<GridItemCachedData> grid_items_data_;
  Persistent<GridLayoutData> layout_data_;
};

TEST_F(GridLayoutAlgorithmTest, CollectGridLanesSubgridItemGroups) {
  SetBodyInnerHTML(R"HTML(
    <div id="grid" style="display:grid;grid-template-columns:repeat(5,auto)">
      <div id="subgrid" style="display:grid-lanes;
          grid-template-columns:subgrid;grid-column:2 / span 3">
        <div></div>
        <div style="grid-column:1"></div>
        <div style="grid-column:1 / 4"></div>
        <div style="grid-column:span 3"></div>
        <div style="grid-column:span 3 / 4"></div>
        <div></div>
      </div>
    </div>
  )HTML");
  auto tree = BuildSizingTreeForElement("grid");
  const auto& grid_items = tree.GetGridItems();
  ASSERT_EQ(grid_items.Size(), 7u);
  EXPECT_TRUE(grid_items.At(0).IsSubgrid());
  for (const auto& item : grid_items.ItemsSubgriddedToParent()) {
    EXPECT_FALSE(item.IsConsideredForSizing(kForColumns));
  }
  const auto& item_groups = tree.GetGridLanesSubgriddedItemGroups();
  for (const auto& group : item_groups) {
    EXPECT_EQ(group->Direction(), kForColumns);
    EXPECT_TRUE(group->contribution_sizes);
    const auto& items = group->items;
    ASSERT_FALSE(items.empty());
    const auto& first = *items.front();
    const auto span =
        first.is_auto_placed
            ? GridSpan::IndefiniteGridSpan(first.SpanSize(kForColumns))
            : first.Span(kForColumns);
    if (span == GridSpan::IndefiniteGridSpan(1)) {
      EXPECT_EQ(items.size(), 2u);
    } else if (span == GridSpan::TranslatedDefiniteGridSpan(1, 2)) {
      EXPECT_EQ(items.size(), 1u);
    } else if (span == GridSpan::TranslatedDefiniteGridSpan(1, 4)) {
      EXPECT_EQ(items.size(), 2u);
    } else {
      EXPECT_EQ(span, GridSpan::IndefiniteGridSpan(3));
      EXPECT_EQ(items.size(), 1u);
    }
  }
}

TEST_F(GridLayoutAlgorithmTest, ExplicitlyPlacedVirtualItems) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <style>body { font: 10px/1 Ahem }</style>
    <div id="grid" style="display:grid;grid-template-columns:repeat(5,auto)">
      <div style="display:grid-lanes;
          grid-template-columns:subgrid;grid-column:2 / span 3">
        <div style="grid-column:1;height:10px">XX XX</div>
        <div style="grid-column:span 1 / 2;height:20px">XXX</div>
        <div style="grid-column:2 / 4;height:30px">X XX X</div>
        <div style="grid-column:span 2 / 4;height:40px">XXXX</div>
      </div>
    </div>
  )HTML");
  BlockNode node(GetLayoutBoxByElementId("grid"));
  const auto space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(1000), kIndefiniteSize),
      /*stretch_inline_size_if_auto=*/true,
      /*is_new_formatting_context=*/true);
  const auto geometry =
      CalculateInitialFragmentGeometry(space, node, /*break_token=*/nullptr);
  GridLayoutAlgorithm algorithm({node, geometry, space});
  auto tree = BuildGridGeometry(algorithm);
  ASSERT_TRUE(tree.HasVirtualItems());
  EXPECT_EQ(tree.GetVirtualItems().Size(), 2u);

  for (const auto& item : tree.GetVirtualItems()) {
    const auto& span = item.resolved_position.columns;
    LayoutUnit expected_min_size, expected_max_size;
    if (span == GridSpan::TranslatedDefiniteGridSpan(1, 2)) {
      expected_min_size = LayoutUnit(30);
      expected_max_size = LayoutUnit(50);
    } else {
      ASSERT_EQ(span, GridSpan::TranslatedDefiniteGridSpan(2, 4));
      expected_min_size = LayoutUnit(40);
      expected_max_size = LayoutUnit(60);
    }
    const auto& contribution_sizes =
        item.contribution_sizes->min_max_contribution;
    EXPECT_EQ(contribution_sizes.min_size, expected_min_size);
    EXPECT_EQ(contribution_sizes.max_size, expected_max_size);
  }
}

TEST_F(GridLayoutAlgorithmTest, AutoPlacedVirtualItems) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <style>body { font: 10px/1 Ahem }</style>
    <div id="grid" style="display:grid;grid-template-columns:repeat(5,auto)">
      <div style="display:grid-lanes;
          grid-template-columns:subgrid;grid-column:2 / span 3">
        <div style="height:10px">X X X X X</div>
        <div style="grid-column:span 2;height:20px">XXX X</div>
        <div style="height:30px">XX XX XX XX XX</div>
        <div style="grid-column:span 2;height:40px">X XX X</div>
        <div style="height:50px">X XX XXX XX X</div>
      </div>
    </div>
  )HTML");
  BlockNode node(GetLayoutBoxByElementId("grid"));
  const auto space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(1000), kIndefiniteSize),
      /*stretch_inline_size_if_auto=*/true,
      /*is_new_formatting_context=*/true);
  const auto geometry =
      CalculateInitialFragmentGeometry(space, node, /*break_token=*/nullptr);
  GridLayoutAlgorithm algorithm({node, geometry, space});
  auto tree = BuildGridGeometry(algorithm);
  ASSERT_TRUE(tree.HasVirtualItems());
  EXPECT_EQ(tree.GetVirtualItems().Size(), 5u);

  for (const auto& item : tree.GetVirtualItems()) {
    const auto& span = item.resolved_position.columns;
    LayoutUnit expected_min_size, expected_max_size;
    if (span.IntegerSpan() == 1) {
      expected_min_size = LayoutUnit(30);
      expected_max_size = LayoutUnit(140);
    } else {
      ASSERT_EQ(span.IntegerSpan(), 2u);
      expected_min_size = LayoutUnit(30);
      expected_max_size = LayoutUnit(60);
    }
    const auto& contribution_sizes =
        item.contribution_sizes->min_max_contribution;
    EXPECT_EQ(contribution_sizes.min_size, expected_min_size);
    EXPECT_EQ(contribution_sizes.max_size, expected_max_size);
  }
}

TEST_F(GridLayoutAlgorithmTest,
       CollectGridLanesSubgridItemGroupsAcrossDifferentSubgrids) {
  SetBodyInnerHTML(R"HTML(
    <div id="grid" style="display:grid;grid-template-columns:repeat(6,auto)">
      <div style="display:grid-lanes;grid-template-columns:subgrid;
          grid-column:2 / span 3">
        <div style="width:70px"></div>
        <div style="width:30px"></div>
        <div style="grid-column:span 2;width:50px"></div>
        <div style="justify-self:end;width:40px"></div>
        <div style="writing-mode:vertical-rl;width:20px"></div>
        <div style="grid-column:1"></div>
        <div style="grid-column:1"></div>
        <div style="grid-column:2"></div>
      </div>
      <div style="display:grid-lanes;grid-template-columns:subgrid;
          grid-column:4 / span 2">
        <div style="width:60px"></div>
      </div>
      <div style="display:grid-lanes;grid-template-columns:subgrid;
          grid-column:2 / span 3">
        <div style="width:80px"></div>
      </div>
    </div>
  )HTML");
  auto tree = BuildSizingTreeForElement("grid");
  EXPECT_EQ(tree.GetGridItems().Size(), 13u);
  const auto& item_groups = tree.GetGridLanesSubgriddedItemGroups();
  ASSERT_EQ(item_groups.size(), 5u);
  EXPECT_EQ(tree.GetVirtualItems().Size(), 9u);
  for (const auto& group : item_groups) {
    const auto& items = group->items;
    ASSERT_FALSE(items.empty());
    const auto& first = *items.front();
    const auto& span = first.Span(kForColumns);
    if (first.is_auto_placed) {
      if (span == GridSpan::TranslatedDefiniteGridSpan(1, 2)) {
        EXPECT_EQ(items.size(), 5u);
      } else if (span == GridSpan::TranslatedDefiniteGridSpan(1, 3)) {
        EXPECT_EQ(items.size(), 1u);
      } else {
        EXPECT_EQ(span, GridSpan::TranslatedDefiniteGridSpan(3, 4));
        EXPECT_EQ(items.size(), 1u);
      }
    } else if (span == GridSpan::TranslatedDefiniteGridSpan(1, 2)) {
      EXPECT_EQ(items.size(), 2u);
    } else {
      EXPECT_EQ(span, GridSpan::TranslatedDefiniteGridSpan(2, 3));
      EXPECT_EQ(items.size(), 1u);
    }
  }
}

TEST_F(GridLayoutAlgorithmTest, GridLayoutAlgorithmAvailableRowSizes) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #grid1 {
      display: grid;
      grid-gap: 10px;
      grid-template-columns: 100px;
      grid-template-rows: auto auto 100px 100px auto 100px;
    }
    </style>
    <div id="grid1">
      <div style="grid-row: 1/2;"></div>
      <div style="grid-row: 2/4;"></div>
      <div style="grid-row: 3/5;"></div>
      <div style="grid-row: 6/7;"></div>
      <div style="grid-row: 4/6;"></div>
    </div>
  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid1"));

  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(100), LayoutUnit(100)),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);

  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);

  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});
  BuildGridGeometry(algorithm);

  EXPECT_EQ(GridItemsAvailableRowSize(),
            Vector<LayoutUnit>({LayoutUnit(0), LayoutUnit(110), LayoutUnit(210),
                                LayoutUnit(100), LayoutUnit(110)}));
}

TEST_F(GridLayoutAlgorithmTest, GridLayoutAlgorithmGapGeometry) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #grid1 {
      display: grid;
      column-gap: 14px;
      row-gap: 12px;
      grid-template-columns: 80px 120px 90px;
      grid-template-rows: 90px 130px 110px 140px;
      column-rule-color: red;
      column-rule-style: solid;
    }
    .item {
      /* Intentionally not matching track sizes to ensure geometry comes from tracks. */
      width: 70px;
      height: 60px;
      background: red;
    }
    </style>
    <div id="grid1">
      <div class="item"></div>
      <div class="item"></div>
      <div class="item"></div>
      <div class="item"></div>
      <div class="item"></div>
      <div class="item"></div>
      <div class="item"></div>
      <div class="item"></div>
      <div class="item"></div>
      <div class="item"></div>
      <div class="item"></div>
      <div class="item"></div>
    </div>
  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid1"));

  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(100), LayoutUnit(100)),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);

  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);
  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});

  BuildGridGeometry(algorithm);
  algorithm.Layout();
  const GapGeometry* gap_geometry = algorithm.GetGapGeometry();
  ASSERT_NE(gap_geometry, nullptr);
  EXPECT_EQ(gap_geometry->GetContainerType(),
            GapGeometry::ContainerType::kGrid);
  EXPECT_EQ(gap_geometry->GetInlineGapSize(), LayoutUnit(14));
  EXPECT_EQ(gap_geometry->GetBlockGapSize(), LayoutUnit(12));

  // With 12 items (3 columns), we have 4 rows and 3 row (main) gaps.
  const auto& main_gaps = gap_geometry->GetMainGaps();
  ASSERT_EQ(main_gaps.size(), 3u);
  // Row midpoints based on grid-template-rows [90,130,110,140] and row-gap 12:
  // row track lines: [0, 102, 244, 366, 506]; midpoints: [96, 238, 360].
  EXPECT_EQ(main_gaps[0].GetGapOffset(), LayoutUnit(96));
  EXPECT_EQ(main_gaps[1].GetGapOffset(), LayoutUnit(238));
  EXPECT_EQ(main_gaps[2].GetGapOffset(), LayoutUnit(360));

  // CrossGaps are column gap midpoints stored as LogicalOffsets.
  const auto& cross_gaps = gap_geometry->GetCrossGaps();
  ASSERT_EQ(cross_gaps.size(), 2u);  // 3 columns -> 2 column gaps
  // Column midpoints based on grid-template-columns [80,120,90] and column-gap 14:
  // column track lines: [0, 94, 228, 318]; midpoints: [87, 221].
  EXPECT_EQ(cross_gaps[0].GetGapOffset().inline_offset, LayoutUnit(87));
  EXPECT_EQ(cross_gaps[1].GetGapOffset().inline_offset, LayoutUnit(221));

  // Content edges should span the content box of the grid:
  // Inline: 0 -> 318 (80+14+120+14+90), Block: 0 -> 506 (90+12+130+12+110+12+140).
  EXPECT_EQ(gap_geometry->GetContentInlineStart(), LayoutUnit());
  EXPECT_EQ(gap_geometry->GetContentBlockStart(), LayoutUnit());
  EXPECT_EQ(gap_geometry->GetContentInlineEnd(), LayoutUnit(318));
  EXPECT_EQ(gap_geometry->GetContentBlockEnd(), LayoutUnit(506));
}

TEST_F(GridLayoutAlgorithmTest,
       GapDecorationsInkOverflowWithFragmentGapOffsets) {
  auto* geometry = MakeGarbageCollected<GridGapGeometry>();
  geometry->SetContentInlineOffsets(LayoutUnit(20), LayoutUnit(100));
  geometry->SetContentBlockOffsets(LayoutUnit(), LayoutUnit(500));
  geometry->AddMainGap(LayoutUnit(450));
  geometry->AddCrossGap(LogicalOffset(LayoutUnit(60), LayoutUnit()));

  MainGaps fragment_gaps = {MainGap(LayoutUnit(-30)), MainGap(LayoutUnit(140))};
  auto* fragment_geometry = MakeGarbageCollected<GridGapGeometry>(
      *geometry, std::move(fragment_gaps), LayoutUnit(), LayoutUnit(100));
  EXPECT_EQ(fragment_geometry->ComputeInkOverflowForGaps(
                {WritingMode::kHorizontalTb, TextDirection::kLtr},
                PhysicalSize(100, 100), LayoutUnit(10), LayoutUnit(10), {}),
            PhysicalRect(15, -35, 90, 180));
}

TEST_F(GridLayoutAlgorithmTest, GapDecorationsInkOverflowSaturatedRtl) {
  auto* geometry = MakeGarbageCollected<GridGapGeometry>();
  geometry->SetContentInlineOffsets(LayoutUnit(-20000000),
                                    LayoutUnit(20000000));
  geometry->SetContentBlockOffsets(LayoutUnit(), LayoutUnit(100));
  geometry->AddCrossGap(LogicalOffset(LayoutUnit(-20000000), LayoutUnit()));

  const PhysicalRect overflow = geometry->ComputeInkOverflowForGaps(
      {WritingMode::kHorizontalTb, TextDirection::kRtl}, PhysicalSize(100, 100),
      LayoutUnit(4), LayoutUnit(), {});

  // In RTL, the column rule's physical center is 100 - (-20000000).
  const PhysicalRect painted_rule(LayoutUnit(20000098), LayoutUnit(),
                                  LayoutUnit(4), LayoutUnit(100));
  EXPECT_TRUE(overflow.Contains(painted_rule));
}

TEST_F(GridLayoutAlgorithmTest, GapGeomoetryWithSpanningItems) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #grid1 {
      display: grid;
      grid-gap: 10px;
      grid-template-columns: 100px 100px 100px;
      column-rule: red solid;
      width: 320px;
      height: 320px;
    }
    .item {
      background: red;
    }
    .item1 {
      grid-column: 1 / 3;
      grid-row: 1 / 2;
    }
    .item3 {
      grid-column: 3 / 4;
      grid-row: 1 / 3;
    }
    .item8 {
      grid-column: 2 / 4;
      grid-row: 3 / 4;
    }
    </style>
    <div id="grid1">
      <div class="item item1"></div>
      <div class="item item3"></div>
      <div class="item"></div>
      <div class="item"></div>
      <div class="item"></div>
      <div class="item item8"></div>
    </div>
  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid1"));

  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(100), LayoutUnit(100)),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);

  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);
  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});

  BuildGridGeometry(algorithm);
  algorithm.Layout();
  const GapGeometry* gap_geometry = algorithm.GetGapGeometry();
  ASSERT_NE(gap_geometry, nullptr);

  // Verify basic gap geometry properties.
  EXPECT_EQ(gap_geometry->GetContainerType(),
            GapGeometry::ContainerType::kGrid);
  EXPECT_EQ(gap_geometry->GetInlineGapSize(), LayoutUnit(10));
  EXPECT_EQ(gap_geometry->GetBlockGapSize(), LayoutUnit(10));

  // The rendered version of this grid looks like:
  // +---+---+---+
  // |       |   |
  // +---+---+   +
  // |   |   |   |
  // +---+---+---+
  // |   |       |
  // +---+---+---+

  // Main Gaps (row gaps in the MC model).
  // Grid has 3 rows and so 2 row gaps.
  // Row track lines: [0, 110, 220, 330]; gap midpoints: [105, 215].
  const auto& main_gaps = gap_geometry->GetMainGaps();
  ASSERT_EQ(main_gaps.size(), 2u);
  EXPECT_EQ(main_gaps[0].GetGapOffset(), LayoutUnit(105));
  EXPECT_EQ(main_gaps[1].GetGapOffset(), LayoutUnit(215));

  // Test Cross Gaps (column gaps in the MC model).
  // With 3 columns, we have 2 column gaps.
  // Column track lines: [0, 110, 220, 320]; gap midpoints: [105, 215].
  const auto& cross_gaps = gap_geometry->GetCrossGaps();
  ASSERT_EQ(cross_gaps.size(), 2u);
  EXPECT_EQ(cross_gaps[0].GetGapOffset().inline_offset,
            LayoutUnit(105));  // gap between cols 1-2
  EXPECT_EQ(cross_gaps[1].GetGapOffset().inline_offset,
            LayoutUnit(215));  // gap between cols 2-3

  // Test Content Start/End Edges
  // Inline: 0 -> 320 (column track sizes + column gaps).
  // Block: 0 -> 320 (row track sizes + row gaps).
  EXPECT_EQ(gap_geometry->GetContentInlineStart(), LayoutUnit(0));
  EXPECT_EQ(gap_geometry->GetContentBlockStart(), LayoutUnit(0));
  EXPECT_EQ(gap_geometry->GetContentInlineEnd(), LayoutUnit(320));
  EXPECT_EQ(gap_geometry->GetContentBlockEnd(), LayoutUnit(320));

  // Expected column gap blocked ranges:
  // Cross gap 0 (between cols 0-1): spanned by item1 covering row tracks [0,1].
  {
    ASSERT_TRUE(cross_gaps[0].HasGapSegmentStateRanges());
    const auto& ranges = cross_gaps[0].GetGapSegmentStateRanges();
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 0u);
    EXPECT_EQ(ranges[0].end, 1u);
    // Ensure the recorded segment is marked blocked.
    EXPECT_TRUE(ranges[0].state.HasGapStatus(GapSegmentState::kBlocked));
  }
  // Cross gap 1 (between cols 1-2): spanned by item8 covering row tracks [2,3].
  {
    ASSERT_TRUE(cross_gaps[1].HasGapSegmentStateRanges());
    const auto& ranges = cross_gaps[1].GetGapSegmentStateRanges();
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 2u);
    EXPECT_EQ(ranges[0].end, 3u);
    EXPECT_TRUE(ranges[0].state.HasGapStatus(GapSegmentState::kBlocked));
  }

  // Expected row gap blocked ranges:
  // Main gap 0 (between rows 0-1): spanned by item3 covering column tracks
  // [2,3].
  {
    ASSERT_TRUE(main_gaps[0].HasGapSegmentStateRanges());
    const auto& ranges = main_gaps[0].GetGapSegmentStateRanges();
    ASSERT_EQ(ranges.size(), 1u);
    EXPECT_EQ(ranges[0].start, 2u);
    EXPECT_EQ(ranges[0].end, 3u);
    EXPECT_TRUE(ranges[0].state.HasGapStatus(GapSegmentState::kBlocked));
  }
  // Main gap 1 should have no blocked column ranges.
  EXPECT_FALSE(main_gaps[1].HasGapSegmentStateRanges());
}

TEST_F(GridLayoutAlgorithmTest, GapGeometryWithEmptyCellsAndSpanningItems) {
  SetBodyInnerHTML(R"HTML(
  <style>
    #grid1 {
      display: grid;
      grid-gap: 10px;
      grid-template-columns: 100px 100px 100px;
      column-rule: red solid;
      width: 320px;
      height: 320px;
    }
    .item {
      background: red;
    }
    .item1 {
      grid-column: 1 / 3;
      grid-row: 1 / 2;
    }
    .item3 {
      grid-column: 3 / 4;
      grid-row: 1 / 4;
    }
    </style>
    <div id="grid1">
      <div class="item item1"></div>
      <div class="item item3"></div>
      <div class="item"></div>
    </div>
  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid1"));

  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(100), LayoutUnit(100)),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);

  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);
  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});

  BuildGridGeometry(algorithm);
  algorithm.Layout();
  const GapGeometry* gap_geometry = algorithm.GetGapGeometry();
  ASSERT_NE(gap_geometry, nullptr);

  // Verify basic gap geometry properties.
  EXPECT_EQ(gap_geometry->GetContainerType(),
            GapGeometry::ContainerType::kGrid);
  EXPECT_EQ(gap_geometry->GetInlineGapSize(), LayoutUnit(10));
  EXPECT_EQ(gap_geometry->GetBlockGapSize(), LayoutUnit(10));

  // The rendered version of this grid looks like, empty cell marked 'E':
  // +---+---+---+
  // |       |   |
  // +---+---+   +
  // |   | E |   |
  // +---+---+   +
  // | E | E |   |
  // +---+---+---+

  // Main Gaps (row gaps in the MC model).
  // Grid has 3 rows and so 2 row gaps.
  // Row track lines: [0, 110, 220, 330]; gap midpoints: [105, 215].
  const auto& main_gaps = gap_geometry->GetMainGaps();
  ASSERT_EQ(main_gaps.size(), 2u);
  EXPECT_EQ(main_gaps[0].GetGapOffset(), LayoutUnit(105));
  EXPECT_EQ(main_gaps[1].GetGapOffset(), LayoutUnit(215));

  // Test Cross Gaps (column gaps in the MC model).
  // With 3 columns, we have 2 column gaps.
  // Column track lines: [0, 110, 220, 320]; gap midpoints: [105, 215].
  const auto& cross_gaps = gap_geometry->GetCrossGaps();
  ASSERT_EQ(cross_gaps.size(), 2u);
  EXPECT_EQ(cross_gaps[0].GetGapOffset().inline_offset,
            LayoutUnit(105));  // gap between cols 1-2
  EXPECT_EQ(cross_gaps[1].GetGapOffset().inline_offset,
            LayoutUnit(215));  // gap between cols 2-3

  // Test Content Start/End Edges
  // Inline: 0 -> 320 (column track sizes + column gaps).
  // Block: 0 -> 320 (row track sizes + row gaps).
  EXPECT_EQ(gap_geometry->GetContentInlineStart(), LayoutUnit(0));
  EXPECT_EQ(gap_geometry->GetContentBlockStart(), LayoutUnit(0));
  EXPECT_EQ(gap_geometry->GetContentInlineEnd(), LayoutUnit(320));
  EXPECT_EQ(gap_geometry->GetContentBlockEnd(), LayoutUnit(320));

  // Expected column gap segment state ranges:
  // Cross gap 0 (between cols 0-1):
  // Row 0: item1 spans both sides → kBlocked
  // Row 1: occupied vs empty → kEmptyAfter
  // Row 2: empty vs empty → kEmptyBoth
  {
    ASSERT_TRUE(cross_gaps[0].HasGapSegmentStateRanges());
    const auto& ranges = cross_gaps[0].GetGapSegmentStateRanges();
    ASSERT_EQ(ranges.size(), 3u);

    // Row 0: blocked by item1 spanning
    EXPECT_EQ(ranges[0].start, 0u);
    EXPECT_EQ(ranges[0].end, 1u);
    EXPECT_TRUE(ranges[0].state.HasGapStatus(GapSegmentState::kBlocked));

    // Row 1: occupied before, empty after
    EXPECT_EQ(ranges[1].start, 1u);
    EXPECT_EQ(ranges[1].end, 2u);
    EXPECT_FALSE(ranges[1].state.HasGapStatus(GapSegmentState::kEmptyBefore));
    EXPECT_TRUE(ranges[1].state.HasGapStatus(GapSegmentState::kEmptyAfter));

    // Row 2: empty on both sides
    EXPECT_EQ(ranges[2].start, 2u);
    EXPECT_EQ(ranges[2].end, 3u);
    EXPECT_TRUE(ranges[2].state.HasGapStatus(GapSegmentState::kEmptyBefore));
    EXPECT_TRUE(ranges[2].state.HasGapStatus(GapSegmentState::kEmptyAfter));
  }

  // Cross gap 1 (between cols 1-2):
  // Row 0: item1 vs item3 → kNone (different items, not included)
  // Row 1: empty vs item3 → kEmptyBefore
  // Row 2: empty vs item3 → kEmptyBefore
  {
    ASSERT_TRUE(cross_gaps[1].HasGapSegmentStateRanges());
    const auto& ranges = cross_gaps[1].GetGapSegmentStateRanges();
    ASSERT_EQ(ranges.size(), 1u);

    // Rows 1-2: empty before, spanner after
    EXPECT_EQ(ranges[0].start, 1u);
    EXPECT_EQ(ranges[0].end, 3u);
    EXPECT_TRUE(ranges[0].state.HasGapStatus(GapSegmentState::kEmptyBefore));
    EXPECT_FALSE(ranges[0].state.HasGapStatus(GapSegmentState::kEmptyAfter));
  }

  // Expected row gap segment state ranges:
  // Main gap 0 (between rows 0-1):
  // Column 0: item1 vs occupied → kNone (no empty states)
  // Column 1: item1 vs empty → kEmptyAfter
  // Column 2: item3 vs item3 → kBlocked
  {
    ASSERT_TRUE(main_gaps[0].HasGapSegmentStateRanges());
    const auto& ranges = main_gaps[0].GetGapSegmentStateRanges();
    ASSERT_EQ(ranges.size(), 2u);

    // Column 1: spanner before, empty after
    EXPECT_EQ(ranges[0].start, 1u);
    EXPECT_EQ(ranges[0].end, 2u);
    EXPECT_FALSE(ranges[0].state.HasGapStatus(GapSegmentState::kEmptyBefore));
    EXPECT_TRUE(ranges[0].state.HasGapStatus(GapSegmentState::kEmptyAfter));

    // Column 2: blocked by item3 spanning
    EXPECT_EQ(ranges[1].start, 2u);
    EXPECT_EQ(ranges[1].end, 3u);
    EXPECT_TRUE(ranges[1].state.HasGapStatus(GapSegmentState::kBlocked));
  }

  // Main gap 1 (between rows 1-2):
  // Column 0: occupied vs empty → kEmptyAfter
  // Column 1: empty vs empty → kEmptyBoth
  // Column 2: item3 vs item3 → kBlocked
  {
    ASSERT_TRUE(main_gaps[1].HasGapSegmentStateRanges());
    const auto& ranges = main_gaps[1].GetGapSegmentStateRanges();
    ASSERT_EQ(ranges.size(), 3u);

    // Column 0: occupied before, empty after
    EXPECT_EQ(ranges[0].start, 0u);
    EXPECT_EQ(ranges[0].end, 1u);
    EXPECT_FALSE(ranges[0].state.HasGapStatus(GapSegmentState::kEmptyBefore));
    EXPECT_TRUE(ranges[0].state.HasGapStatus(GapSegmentState::kEmptyAfter));

    // Column 1: empty on both sides
    EXPECT_EQ(ranges[1].start, 1u);
    EXPECT_EQ(ranges[1].end, 2u);
    EXPECT_TRUE(ranges[1].state.HasGapStatus(GapSegmentState::kEmptyBefore));
    EXPECT_TRUE(ranges[1].state.HasGapStatus(GapSegmentState::kEmptyAfter));

    // Column 2: blocked by item3 spanning
    EXPECT_EQ(ranges[2].start, 2u);
    EXPECT_EQ(ranges[2].end, 3u);
    EXPECT_TRUE(ranges[2].state.HasGapStatus(GapSegmentState::kBlocked));
  }
}

TEST_F(GridLayoutAlgorithmTest, GridLayoutAlgorithmRanges) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #grid1 {
      display: grid;
      grid-template-columns: repeat(2, 100px 100px 200px 200px);
      grid-template-rows: repeat(1000, 100px);
    }
    </style>
    <div id="grid1">
      <div id="cell1">Cell 1</div>
      <div id="cell2">Cell 2</div>
      <div id="cell3">Cell 3</div>
      <div id="cell4">Cell 4</div>
    </div>
  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid1"));

  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(100), LayoutUnit(100)),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);

  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);

  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});
  EXPECT_EQ(GridItemCount(), 0U);
  BuildGridGeometry(algorithm);
  EXPECT_EQ(GridItemCount(), 4U);

  const auto& row_ranges = Ranges(kForRows);
  EXPECT_EQ(2u, row_ranges.size());
  EXPECT_RANGE(0u, 1u, row_ranges[0]);
  EXPECT_RANGE(1u, 999u, row_ranges[1]);

  const auto& column_ranges = Ranges(kForColumns);
  EXPECT_EQ(5u, column_ranges.size());
  EXPECT_RANGE(0u, 1u, column_ranges[0]);
  EXPECT_RANGE(1u, 1u, column_ranges[1]);
  EXPECT_RANGE(2u, 1u, column_ranges[2]);
  EXPECT_RANGE(3u, 1u, column_ranges[3]);
  EXPECT_RANGE(4u, 4u, column_ranges[4]);
}

TEST_F(GridLayoutAlgorithmTest, GridLayoutAlgorithmRangesWithAutoRepeater) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #grid1 {
      display: grid;
      grid-template-columns: 5px repeat(auto-fit, 150px) repeat(3, 10px) 10px 10px;
      grid-template-rows: repeat(20, 100px) 10px 10px;
    }
    </style>
    <div id="grid1">
      <div id="cell1">Cell 1</div>
      <div id="cell2">Cell 2</div>
      <div id="cell3">Cell 3</div>
      <div id="cell4">Cell 4</div>
    </div>
  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid1"));

  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(100), LayoutUnit(100)),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);

  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);

  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});
  EXPECT_EQ(GridItemCount(), 0U);
  BuildGridGeometry(algorithm);
  EXPECT_EQ(GridItemCount(), 4U);

  const auto& row_ranges = Ranges(kForRows);
  EXPECT_EQ(4u, row_ranges.size());
  EXPECT_RANGE(0u, 1u, row_ranges[0]);
  EXPECT_RANGE(1u, 19u, row_ranges[1]);
  EXPECT_RANGE(20u, 1u, row_ranges[2]);
  EXPECT_RANGE(21u, 1u, row_ranges[3]);

  const auto& column_ranges = Ranges(kForColumns);
  EXPECT_EQ(7u, column_ranges.size());
  EXPECT_RANGE(0u, 1u, column_ranges[0]);
  EXPECT_RANGE(1u, 1u, column_ranges[1]);
  EXPECT_RANGE(2u, 1u, column_ranges[2]);
  EXPECT_RANGE(3u, 1u, column_ranges[3]);
  EXPECT_RANGE(4u, 1u, column_ranges[4]);
  EXPECT_RANGE(5u, 1u, column_ranges[5]);
  EXPECT_RANGE(6u, 1u, column_ranges[6]);
}

TEST_F(GridLayoutAlgorithmTest, GridLayoutAlgorithmRangesImplicit) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #grid1 {
      display: grid;
    }
    #cell1 {
      grid-column: 1 / 2;
      grid-row: 1 / 2;
      width: 50px;
    }
    #cell2 {
      grid-column: 2 / 3;
      grid-row: 1 / 2;
      width: 50px;
    }
    #cell3 {
      grid-column: 1 / 2;
      grid-row: 2 / 3;
      width: 50px;
    }
    #cell4 {
      grid-column: 2 / 5;
      grid-row: 2 / 3;
      width: 50px;
    }
    </style>
    <div id="grid1">
      <div id="cell1">Cell 1</div>
      <div id="cell2">Cell 2</div>
      <div id="cell3">Cell 3</div>
      <div id="cell4">Cell 4</div>
    </div>
  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid1"));

  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(100), LayoutUnit(100)),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);

  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);

  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});
  EXPECT_EQ(GridItemCount(), 0U);
  BuildGridGeometry(algorithm);
  EXPECT_EQ(GridItemCount(), 4U);

  const auto& column_ranges = Ranges(kForColumns);
  EXPECT_EQ(3u, column_ranges.size());
  EXPECT_RANGE(0u, 1u, column_ranges[0]);
  EXPECT_RANGE(1u, 1u, column_ranges[1]);
  EXPECT_RANGE(2u, 2u, column_ranges[2]);

  const auto& row_ranges = Ranges(kForRows);
  EXPECT_EQ(2u, row_ranges.size());
  EXPECT_RANGE(0u, 1u, row_ranges[0]);
  EXPECT_RANGE(1u, 1u, row_ranges[1]);
}

TEST_F(GridLayoutAlgorithmTest, GridLayoutAlgorithmRangesImplicitAutoColumns) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #grid1 {
      display: grid;
    }
    #cell1 {
      grid-row: 1 / 2;
      width: 50px;
    }
    #cell2 {
      grid-row: 1 / 2;
      width: 50px;
    }
    #cell3 {
      grid-row: 2 / 3;
      width: 50px;
    }
    #cell4 {
      grid-row: 2 / 3;
      width: 50px;
    }
    </style>
    <div id="grid1">
      <div id="cell1">Cell 1</div>
      <div id="cell2">Cell 2</div>
      <div id="cell3">Cell 3</div>
      <div id="cell4">Cell 4</div>
    </div>
  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid1"));

  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(100), LayoutUnit(100)),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);

  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);

  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});
  EXPECT_EQ(GridItemCount(), 0U);
  BuildGridGeometry(algorithm);
  EXPECT_EQ(GridItemCount(), 4U);

  const auto& column_ranges = Ranges(kForColumns);
  EXPECT_EQ(2u, column_ranges.size());
  EXPECT_RANGE(0u, 1u, column_ranges[0]);
  EXPECT_RANGE(1u, 1u, column_ranges[1]);

  const auto& row_ranges = Ranges(kForRows);
  EXPECT_EQ(2u, row_ranges.size());
  EXPECT_RANGE(0u, 1u, row_ranges[0]);
  EXPECT_RANGE(1u, 1u, row_ranges[1]);
}

TEST_F(GridLayoutAlgorithmTest, GridLayoutAlgorithmRangesImplicitAutoRows) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #grid1 {
      display: grid;
    }
    #cell1 {
      grid-column: 1 / 2;
      width: 50px;
    }
    #cell2 {
      grid-column: 2 / 3;
      width: 50px;
    }
    #cell3 {
      grid-column: 1 / 2;
      width: 50px;
    }
    #cell4 {
      grid-column: 2 / 5;
      width: 50px;
    }
    </style>
    <div id="grid1">
      <div id="cell1">Cell 1</div>
      <div id="cell2">Cell 2</div>
      <div id="cell3">Cell 3</div>
      <div id="cell4">Cell 4</div>
    </div>
  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid1"));

  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(100), LayoutUnit(100)),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);

  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);

  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});
  EXPECT_EQ(GridItemCount(), 0U);
  BuildGridGeometry(algorithm);
  EXPECT_EQ(GridItemCount(), 4U);

  const auto& column_ranges = Ranges(kForColumns);
  EXPECT_EQ(3u, column_ranges.size());
  EXPECT_RANGE(0u, 1u, column_ranges[0]);
  EXPECT_RANGE(1u, 1u, column_ranges[1]);
  EXPECT_RANGE(2u, 2u, column_ranges[2]);

  const auto& row_ranges = Ranges(kForRows);
  EXPECT_EQ(2u, row_ranges.size());
  EXPECT_RANGE(0u, 1u, row_ranges[0]);
  EXPECT_RANGE(1u, 1u, row_ranges[1]);
}

TEST_F(GridLayoutAlgorithmTest, GridLayoutAlgorithmRangesImplicitMixed) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #grid1 {
      display: grid;
    }
    #cell1 {
      grid-column: 2;
      grid-row: 1;
    }
    </style>
    <div id="grid1">
      <div id="cell1">Cell 1</div>
      <div id="cell2">Cell 2</div>
      <div id="cell3">Cell 3</div>
      <div id="cell4">Cell 4</div>
      <div id="cell4">Cell 5</div>
    </div>
  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid1"));

  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(100), LayoutUnit(100)),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);

  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);

  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});
  EXPECT_EQ(GridItemCount(), 0U);
  BuildGridGeometry(algorithm);
  EXPECT_EQ(GridItemCount(), 5U);

  const auto& column_ranges = Ranges(kForColumns);
  EXPECT_EQ(2u, column_ranges.size());
  EXPECT_RANGE(0u, 1u, column_ranges[0]);
  EXPECT_RANGE(1u, 1u, column_ranges[1]);

  const auto& row_ranges = Ranges(kForRows);
  EXPECT_EQ(3u, row_ranges.size());
  EXPECT_RANGE(0u, 1u, row_ranges[0]);
  EXPECT_RANGE(1u, 1u, row_ranges[1]);
  EXPECT_RANGE(2u, 1u, row_ranges[2]);
}

TEST_F(GridLayoutAlgorithmTest, GridLayoutAlgorithmAutoGridPositions) {
  SetBodyInnerHTML(R"HTML(
  <style>
      body {
        font: 10px/1 Ahem;
      }
      #grid {
        display: grid;
        width: 400px;
        height: 400px;
        grid-template-columns: 100px 100px;
        grid-template-rows: 100px 100px;
      }
      .grid_item1 {
        display: block;
        width: 100px;
        height: 100px;
        grid-row: 2;
        grid-column: 2;
      }
      .grid_item2 {
        display: block;
        width: 90px;
        height: 90px;
      }
      .grid_item3 {
        display: block;
        width: 80px;
        height: 80px;
      }
      .grid_item4 {
        display: block;
        width: 70px;
        height: 70px;
        grid-row: 1;
        grid-column: 1;
      }
    </style>
    <div id="wrapper">
      <div id="grid">
        <div class="grid_item1">1</div>
        <div class="grid_item2">2</div>
        <div class="grid_item3">3</div>
        <div class="grid_item4">4</div>
      </div>
    </div>

  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid"));

  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(500), LayoutUnit(500)),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);

  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);

  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});
  EXPECT_EQ(GridItemCount(), 0U);
  BuildGridGeometry(algorithm);
  EXPECT_EQ(GridItemCount(), 4U);

  const Vector<GridArea> grid_positions = GridItemGridAreas();
  EXPECT_EQ(grid_positions.size(), 4U);

  EXPECT_GRID_AREA(grid_positions[0], 1U, 2U, 1U, 2U);
  EXPECT_GRID_AREA(grid_positions[1], 1U, 2U, 0U, 1U);
  EXPECT_GRID_AREA(grid_positions[2], 0U, 1U, 1U, 2U);
  EXPECT_GRID_AREA(grid_positions[3], 0U, 1U, 0U, 1U);
}

TEST_F(GridLayoutAlgorithmTest, GridLayoutAlgorithmAutoDense) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #grid {
        display: grid;
        grid-auto-flow: dense;
        grid-template-columns: repeat(10, 40px);
        grid-template-rows: repeat(10, 40px);
      }

      .item {
        display: block;
        font: 40px/1 Ahem;
        border: 2px solid black;
        width: 100%;
        height: 100%;
      }
      .auto-one {
        border: 2px solid red;
      }
      .auto-both {
        border: 2px solid blue;
      }
      .a {
        grid-column: 1 / 3;
        grid-row: 1 / 3;
      }
      .b {
        grid-column: 4 / 8;
        grid-row: 1 / 4;
      }
      .c {
        grid-column: 9 / 11;
        grid-row: 1 / 2;
      }
      .d {
        grid-column: 1 / 3;
        grid-row: 4 / 6;
      }
      .e {
        grid-column: 4 / 6;
        grid-row: 4 / 5;
      }
      .f {
        grid-column: 7 / 10;
        grid-row: 5 / 6;
      }
      .g {
        grid-column: 6 / 7;
        grid-row: 8 / 9;
      }
      .h {
        grid-column: 6 / 8;
        grid-row-end: span 2;
      }
      .i {
        grid-row: 4 / 5;
        grid-column-end: span 2;
      }
      .j {
        grid-column: 6 / 7;
      }
      .u {
        grid-column-end: span 5;
        grid-row-end: span 5;
      }
      .v {
        grid-row-end: span 9;
      }
      .w {
        grid-column-end: span 2;
        grid-row-end: span 3;
      }
      .x {
        grid-row-end: span 5;
      }

    </style>
    <div id="wrapper">
      <div id="grid">
        <div class="item a">a</div>
        <div class="item b">b</div>
        <div class="item c">c</div>
        <div class="item d">d</div>
        <div class="item e">e</div>
        <div class="item f">f</div>
        <div class="item g">g</div>
        <div class="auto-one item h">h</div>
        <div class="auto-one item i">i</div>
        <div class="auto-one item j">j</div>
        <div class="auto-both item u">u</div>
        <div class="auto-both item v">v</div>
        <div class="auto-both item w">w</div>
        <div class="auto-both item x">x</div>
        <div class="auto-both item y">y</div>
        <div class="auto-both item z">z</div>
      </div>
    </div>

  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid"));

  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(500), LayoutUnit(500)),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);

  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);

  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});
  EXPECT_EQ(GridItemCount(), 0U);
  BuildGridGeometry(algorithm);
  EXPECT_EQ(GridItemCount(), 16U);

  const Vector<GridArea> grid_positions = GridItemGridAreas();
  EXPECT_EQ(grid_positions.size(), 16U);

  // Expected placements:
  //   0 1 2 3 4 5 6 7 8 9
  // 0 a a x b b b b y c c
  // 1 a a x b b b b w w v
  // 2 z * x b b b b w w v
  // 3 d d x e e i i w w v
  // 4 d d x * * j f f f v
  // 5 u u u u u h h * * v
  // 6 u u u u u h h * * v
  // 7 u u u u u g * * * v
  // 8 u u u u u * * * * v
  // 9 u u u u u * * * * v

  // Fixed positions: a-g
  EXPECT_GRID_AREA(grid_positions[0], 0U, 2U, 0U, 2U);
  EXPECT_GRID_AREA(grid_positions[1], 3U, 7U, 0U, 3U);
  EXPECT_GRID_AREA(grid_positions[2], 8U, 10U, 0U, 1U);
  EXPECT_GRID_AREA(grid_positions[3], 0U, 2U, 3U, 5U);
  EXPECT_GRID_AREA(grid_positions[4], 3U, 5U, 3U, 4U);
  EXPECT_GRID_AREA(grid_positions[5], 6U, 9U, 4U, 5U);
  EXPECT_GRID_AREA(grid_positions[6], 5U, 6U, 7U, 8U);

  // Fixed on single axis positions: h-j
  EXPECT_GRID_AREA(grid_positions[7], 5U, 7U, 5U, 7U);
  EXPECT_GRID_AREA(grid_positions[8], 5U, 7U, 3U, 4U);
  EXPECT_GRID_AREA(grid_positions[9], 5U, 6U, 4U, 5U);

  // Auto on both axis: u-z
  EXPECT_GRID_AREA(grid_positions[10], 0U, 5U, 5U, 10U);
  EXPECT_GRID_AREA(grid_positions[11], 9U, 10U, 1U, 10U);
  EXPECT_GRID_AREA(grid_positions[12], 7U, 9U, 1U, 4U);
  EXPECT_GRID_AREA(grid_positions[13], 2U, 3U, 0U, 5U);
  EXPECT_GRID_AREA(grid_positions[14], 7U, 8U, 0U, 1U);
  EXPECT_GRID_AREA(grid_positions[15], 0U, 1U, 2U, 3U);
}

TEST_F(GridLayoutAlgorithmTest, GridLayoutAlgorithmGridPositions) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #grid {
        display: grid;
        height: 200px;
        grid-template-columns: 200px;
        grid-template-rows: repeat(6, 1fr);
      }

      #item2 {
        background-color: yellow;
        grid-row: -2 / 4;
      }

      #item3 {
        background-color: blue;
        grid-row: span 2 / 7;
      }
    </style>
    <div id="grid">
      <div id="item1"></div>
      <div id="item2"></div>
      <div id="item3"></div>
    </div>
  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid"));

  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(500), LayoutUnit(500)),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);

  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);

  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});
  EXPECT_EQ(GridItemCount(), 0U);
  BuildGridGeometry(algorithm);
  EXPECT_EQ(GridItemCount(), 3U);

  const auto& column_ranges = Ranges(kForColumns);
  EXPECT_EQ(2u, column_ranges.size());
  EXPECT_RANGE(0u, 1u, column_ranges[0]);
  EXPECT_RANGE(1u, 1u, column_ranges[1]);

  const auto& row_ranges = Ranges(kForRows);
  EXPECT_EQ(5u, row_ranges.size());
  EXPECT_RANGE(0u, 1u, row_ranges[0]);
  EXPECT_RANGE(1u, 2u, row_ranges[1]);
  EXPECT_RANGE(3u, 1u, row_ranges[2]);
  EXPECT_RANGE(4u, 1u, row_ranges[3]);
  EXPECT_RANGE(5u, 1u, row_ranges[4]);
}

TEST_F(GridLayoutAlgorithmTest, GridLayoutAlgorithmResolveFixedTrackSizes) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #grid {
      width: 100px;
      height: 200px;
      display: grid;
      grid-template-columns: 25px repeat(3, 20px) minmax(15px, 10%);
      grid-template-rows: minmax(0px, 100px) 25% repeat(2, minmax(10%, 35px));
    }
    </style>
    <div id="grid"></div>
  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid"));
  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(100), kIndefiniteSize),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);
  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);

  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});
  BuildGridGeometry(algorithm);

  Vector<LayoutUnit> expected_column_base_sizes = {
      LayoutUnit(25), LayoutUnit(60), LayoutUnit(15)};
  Vector<LayoutUnit> expected_column_growth_limits = {
      LayoutUnit(25), LayoutUnit(60), LayoutUnit(15)};

  Vector<LayoutUnit> base_sizes = BaseSizes(kForColumns);
  EXPECT_EQ(expected_column_base_sizes.size(), base_sizes.size());
  for (wtf_size_t i = 0; i < base_sizes.size(); ++i)
    EXPECT_EQ(expected_column_base_sizes[i], base_sizes[i]);

  Vector<LayoutUnit> growth_limits = GrowthLimits(kForColumns);
  EXPECT_EQ(expected_column_growth_limits.size(), growth_limits.size());
  for (wtf_size_t i = 0; i < growth_limits.size(); ++i)
    EXPECT_EQ(expected_column_growth_limits[i], growth_limits[i]);

  Vector<LayoutUnit> expected_row_base_sizes = {LayoutUnit(80), LayoutUnit(50),
                                                LayoutUnit(70)};
  Vector<LayoutUnit> expected_row_growth_limits = {
      LayoutUnit(100), LayoutUnit(50), LayoutUnit(70)};

  base_sizes = BaseSizes(kForRows);
  EXPECT_EQ(expected_row_base_sizes.size(), base_sizes.size());
  for (wtf_size_t i = 0; i < base_sizes.size(); ++i)
    EXPECT_EQ(expected_row_base_sizes[i], base_sizes[i]);

  growth_limits = GrowthLimits(kForRows);
  EXPECT_EQ(expected_row_growth_limits.size(), growth_limits.size());
  for (wtf_size_t i = 0; i < growth_limits.size(); ++i)
    EXPECT_EQ(expected_row_growth_limits[i], growth_limits[i]);
}

TEST_F(GridLayoutAlgorithmTest,
       GridLayoutAlgorithmDetermineGridItemsSpanningIntrinsicOrFlexTracks) {
  SetBodyInnerHTML(R"HTML(
    <style>
    #grid {
      display: grid;
      grid-template-columns: repeat(2, min-content 1fr 2px 3px);
      grid-template-rows: max-content 1fr 50px fit-content(100px);
    }
    #item0 {
      grid-column: 4 / 6;
      grid-row: -3 / -2;
    }
    #item1 {
      grid-column: 6 / 8;
      grid-row: -2 / -1;
    }
    #item2 {
      grid-column: 3 / 5;
      grid-row: -4 / -3;
    }
    #item3 {
      grid-column: 8 / 11;
      grid-row: -5 / -4;
    }
    </style>
    <div id="grid">
      <div id="item0"></div>
      <div id="item1"></div>
      <div id="item2"></div>
      <div id="item3"></div>
    </div>
  )HTML");

  BlockNode node(GetLayoutBoxByElementId("grid"));
  ConstraintSpace space = ConstructBlockLayoutTestConstraintSpace(
      {WritingMode::kHorizontalTb, TextDirection::kLtr},
      LogicalSize(LayoutUnit(100), kIndefiniteSize),
      /* stretch_inline_size_if_auto */ true,
      /* is_new_formatting_context */ true);
  FragmentGeometry fragment_geometry =
      CalculateInitialFragmentGeometry(space, node, /* break_token */ nullptr);

  GridLayoutAlgorithm algorithm({node, fragment_geometry, space});
  BuildGridGeometry(algorithm);

  // Test grid items spanning intrinsic/flexible columns.
  Vector<wtf_size_t> expected_grid_items_spanning_intrinsic_track = {0, 1, 3};
  Vector<wtf_size_t> expected_grid_items_spanning_flex_track = {1};

  Vector<wtf_size_t> actual_items =
      GridItemsWithColumnSpanProperty(TrackSpanProperties::kHasIntrinsicTrack);
  EXPECT_EQ(expected_grid_items_spanning_intrinsic_track.size(),
            actual_items.size());
  for (wtf_size_t i = 0; i < actual_items.size(); ++i)
    EXPECT_EQ(expected_grid_items_spanning_intrinsic_track[i], actual_items[i]);

  actual_items =
      GridItemsWithColumnSpanProperty(TrackSpanProperties::kHasFlexibleTrack);
  EXPECT_EQ(expected_grid_items_spanning_flex_track.size(),
            actual_items.size());
  for (wtf_size_t i = 0; i < actual_items.size(); ++i)
    EXPECT_EQ(expected_grid_items_spanning_flex_track[i], actual_items[i]);

  // Test grid items spanning intrinsic/flexible rows.
  expected_grid_items_spanning_intrinsic_track = {1, 2, 3};
  expected_grid_items_spanning_flex_track = {2};

  actual_items =
      GridItemsWithRowSpanProperty(TrackSpanProperties::kHasIntrinsicTrack);
  EXPECT_EQ(expected_grid_items_spanning_intrinsic_track.size(),
            actual_items.size());
  for (wtf_size_t i = 0; i < actual_items.size(); ++i)
    EXPECT_EQ(expected_grid_items_spanning_intrinsic_track[i], actual_items[i]);

  actual_items =
      GridItemsWithRowSpanProperty(TrackSpanProperties::kHasFlexibleTrack);
  EXPECT_EQ(expected_grid_items_spanning_flex_track.size(),
            actual_items.size());
  for (wtf_size_t i = 0; i < actual_items.size(); ++i)
    EXPECT_EQ(expected_grid_items_spanning_flex_track[i], actual_items[i]);
}

TEST_F(GridLayoutAlgorithmTest, FixedSizePositioning) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <style>
      body {
        font: 10px/1 Ahem;
      }

      #grid {
        display: grid;
        width: 200px;
        height: 200px;
        grid-template-columns: 100px 100px;
        grid-template-rows: 100px 100px;
      }

      .grid_item {
        width: 100px;
        height: 100px;
        background-color: gray;
      }

    </style>
    <div id="wrapper">
      <div id="grid">
        <div class="grid_item">1</div>
        <div class="grid_item">2</div>
        <div class="grid_item">3</div>
        <div class="grid_item">4</div>
      </div>
    </div>
  )HTML");
  String dump = DumpFragmentTree(GetElementById("wrapper"));

  String expectation = R"DUMP(.:: LayoutNG Physical Fragment Tree ::.
  offset:unplaced size:1000x200
    offset:0,0 size:200x200
      offset:0,0 size:100x100
        offset:0,0 size:10x10
      offset:100,0 size:100x100
        offset:0,0 size:10x10
      offset:0,100 size:100x100
        offset:0,0 size:10x10
      offset:100,100 size:100x100
        offset:0,0 size:10x10
)DUMP";
  EXPECT_EQ(expectation, dump);
}

TEST_F(GridLayoutAlgorithmTest, FixedSizePositioningAutoRows) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <style>
    body {
      font: 10px/1 Ahem;
    }

    #grid {
      display: grid;
      width: 200px;
      height: 200px;
      grid-auto-columns: 100px;
      grid-auto-rows: 100px;
    }

    .grid_item {
      width: 100px;
      height: 100px;
      background-color: gray;
    }

    .cell2 {
      width: 100px;
      height: 100px;
      grid-column: 2;
      background-color: gray;
    }

  </style>
  <div id="wrapper">
    <div id="grid">
      <div class="grid_item">1</div>
      <div class="cell2">2</div>
      <div class="grid_item">3</div>
      <div class="grid_item">4</div>
    </div>
  </div>

  )HTML");
  String dump = DumpFragmentTree(GetElementById("wrapper"));

  String expectation = R"DUMP(.:: LayoutNG Physical Fragment Tree ::.
  offset:unplaced size:1000x200
    offset:0,0 size:200x200
      offset:0,0 size:100x100
        offset:0,0 size:10x10
      offset:100,0 size:100x100
        offset:0,0 size:10x10
      offset:0,100 size:100x100
        offset:0,0 size:10x10
      offset:100,100 size:100x100
        offset:0,0 size:10x10
)DUMP";
  EXPECT_EQ(expectation, dump);
}

TEST_F(GridLayoutAlgorithmTest, SpecifiedPositionsOutOfOrder) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <style>
      body {
        font: 10px/1 Ahem;
      }

      #grid {
        display: grid;
        width: 400px;
        height: 400px;
        grid-template-columns: 100px 100px;
        grid-template-rows: 100px 100px;
      }

      .grid_item1 {
        display: block;
        width: 100px;
        height: 100px;
        grid-row: 2;
        grid-column: 2;
      }

      .grid_item2 {
        display: block;
        width: 90px;
        height: 90px;
        grid-row: 1;
        grid-column: 1;
      }

      .grid_item3 {
        display: block;
        width: 80px;
        height: 80px;
        grid-row: 1;
        grid-column: 2;
      }

      .grid_item4 {
        display: block;
        width: 70px;
        height: 70px;
        grid-row: 2;
        grid-column: 1;
      }
    </style>
    <div id="wrapper">
      <div id="grid">
        <div class="grid_item1">1</div>
        <div class="grid_item2">2</div>
        <div class="grid_item3">3</div>
        <div class="grid_item4">4</div>
      </div>
    </div>
  )HTML");
  String dump = DumpFragmentTree(GetElementById("wrapper"));

  String expectation = R"DUMP(.:: LayoutNG Physical Fragment Tree ::.
  offset:unplaced size:1000x400
    offset:0,0 size:400x400
      offset:100,100 size:100x100
        offset:0,0 size:10x10
      offset:0,0 size:90x90
        offset:0,0 size:10x10
      offset:100,0 size:80x80
        offset:0,0 size:10x10
      offset:0,100 size:70x70
        offset:0,0 size:10x10
)DUMP";
  EXPECT_EQ(expectation, dump);
}

TEST_F(GridLayoutAlgorithmTest, GridWithGap) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <style>
      body {
        font: 10px/1 Ahem;
      }

      #grid {
        display: grid;
        width: 200px;
        height: 200px;
        grid-template-columns: 100px 100px;
        grid-template-rows: 100px 100px;
        grid-gap: 10px;
      }

      .grid_item {
        width: 100px;
        height: 100px;
        background-color: gray;
      }

    </style>
    <div id="wrapper">
      <div id="grid">
        <div class="grid_item">1</div>
        <div class="grid_item">2</div>
        <div class="grid_item">3</div>
        <div class="grid_item">4</div>
      </div>
    </div>
  )HTML");
  String dump = DumpFragmentTree(GetElementById("wrapper"));

  String expectation = R"DUMP(.:: LayoutNG Physical Fragment Tree ::.
  offset:unplaced size:1000x200
    offset:0,0 size:200x200
      offset:0,0 size:100x100
        offset:0,0 size:10x10
      offset:110,0 size:100x100
        offset:0,0 size:10x10
      offset:0,110 size:100x100
        offset:0,0 size:10x10
      offset:110,110 size:100x100
        offset:0,0 size:10x10
)DUMP";
  EXPECT_EQ(expectation, dump);
}

TEST_F(GridLayoutAlgorithmTest, GridWithPercentGap) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <style>
      body {
        font: 10px/1 Ahem;
      }

      #grid {
        display: grid;
        width: 100px;
        height: 50px;
        grid-column-gap: 50%;
        grid-row-gap: 75%;
        grid-template-columns: 100px 200px;
        grid-template-rows: 100px 100px;
      }
      .grid-item-odd {
        width: 100px;
        height: 100px;
        background: gray;
      }
      .grid-item-even {
        width: 200px;
        height: 100px;
        background: green;
      }
    </style>
    <div id="wrapper">
      <div id="grid">
        <div class="grid-item-odd">1</div>
         <div class="grid-item-even">2</div>
         <div class="grid-item-odd">3</div>
         <div class="grid-item-even">4</div>
     </div>
    </div>
  )HTML");
  String dump = DumpFragmentTree(GetElementById("wrapper"));

  String expectation = R"DUMP(.:: LayoutNG Physical Fragment Tree ::.
  offset:unplaced size:1000x50
    offset:0,0 size:100x50
      offset:0,0 size:100x100
        offset:0,0 size:10x10
      offset:150,0 size:200x100
        offset:0,0 size:10x10
      offset:0,137.5 size:100x100
        offset:0,0 size:10x10
      offset:150,137.5 size:200x100
        offset:0,0 size:10x10
)DUMP";
  EXPECT_EQ(expectation, dump);
}

TEST_F(GridLayoutAlgorithmTest, AutoSizedGridWithGap) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <style>
      body {
        font: 10px/1 Ahem;
      }

      #grid {
        display: grid;
        width: auto;
        height: auto;
        grid-column-gap: 50px;
        grid-row-gap: 75px;
        grid-template-columns: 100px 200px;
        grid-template-rows: 100px 100px;
      }
      .grid-item-odd {
        width: 100px;
        height: 100px;
        background: gray;
      }
      .grid-item-even {
        width: 200px;
        height: 100px;
        background: green;
      }
    </style>
    <div id="wrapper">
      <div id="grid">
        <div class="grid-item-odd">1</div>
         <div class="grid-item-even">2</div>
         <div class="grid-item-odd">3</div>
         <div class="grid-item-even">4</div>
     </div>
    </div>
  )HTML");
  String dump = DumpFragmentTree(GetElementById("wrapper"));

  String expectation = R"DUMP(.:: LayoutNG Physical Fragment Tree ::.
  offset:unplaced size:1000x275
    offset:0,0 size:1000x275
      offset:0,0 size:100x100
        offset:0,0 size:10x10
      offset:150,0 size:200x100
        offset:0,0 size:10x10
      offset:0,175 size:100x100
        offset:0,0 size:10x10
      offset:150,175 size:200x100
        offset:0,0 size:10x10
)DUMP";
  EXPECT_EQ(expectation, dump);
}

TEST_F(GridLayoutAlgorithmTest, AutoSizedGridWithPercentageGap) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #grid {
        display: grid;
        width: auto;
        height: auto;
        grid-template-columns: 100px 100px 100px;
        grid-template-rows: 100px 100px;
        gap: 5%;
      }

    </style>
    <div id="wrapper">
     <div id="grid">
        <div style="background: orange;"></div>
        <div style="background: green;"></div>
        <div style="background: blueviolet;"></div>
        <div style="background: orange;"></div>
        <div style="background: green;"></div>
        <div style="background: blueviolet;"></div>
      </div>
    </div>
  )HTML");
  String dump = DumpFragmentTree(GetElementById("wrapper"));

  // TODO(ansollan): Change this expectation string as it is currently
  // incorrect. The 'auto' inline size of the second node should be resolved to
  // 300, based on the column definitions. After that work is implemented, the
  // first two nodes in the output should look like this:
  // offset:unplaced size:1000x200
  //   offset:0,0 size:300x200
  String expectation = R"DUMP(.:: LayoutNG Physical Fragment Tree ::.
  offset:unplaced size:1000x200
    offset:0,0 size:1000x200
      offset:0,0 size:100x100
      offset:150,0 size:100x100
      offset:300,0 size:100x100
      offset:0,110 size:100x100
      offset:150,110 size:100x100
      offset:300,110 size:100x100
)DUMP";
  EXPECT_EQ(expectation, dump);
}

TEST_F(GridLayoutAlgorithmTest, ItemsSizeWithGap) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <style>
      body {
        font: 10px/1 Ahem;
      }

      #grid {
        display: grid;
        width: 340px;
        height: 100px;
        grid-template-columns: 100px 100px 100px;
        grid-template-rows: 100px;
        column-gap: 20px;
      }

      .grid_item {
        width: 100%;
        height: 100%;
      }

      #cell1 {
        grid-row: 1 / 2;
        grid-column: 1 / 2;
      }

      #cell2 {
        grid-row: 1 / 2;
        grid-column: 2 / 3;
      }

      #cell3 {
        grid-row: 1 / 2;
        grid-column: 3 / 4;
      }

    </style>
    <div id="wrapper">
     <div id="grid">
        <div class="grid_item" id="cell1" style="background: orange;">1</div>
        <div class="grid_item" id="cell2" style="background: green;">3</div>
        <div class="grid_item" id="cell3" style="background: blueviolet;">5</div>
      </div>
    </div>
  )HTML");
  String dump = DumpFragmentTree(GetElementById("wrapper"));

  String expectation = R"DUMP(.:: LayoutNG Physical Fragment Tree ::.
  offset:unplaced size:1000x100
    offset:0,0 size:340x100
      offset:0,0 size:100x100
        offset:0,0 size:10x10
      offset:120,0 size:100x100
        offset:0,0 size:10x10
      offset:240,0 size:100x100
        offset:0,0 size:10x10
)DUMP";
  EXPECT_EQ(expectation, dump);
}

TEST_F(GridLayoutAlgorithmTest, PositionedOutOfFlowItems) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #grid {
        display: grid;
        grid: 100px 100px 100px / 100px 100px 100px;
        width: 300px;
        height: auto;
        background-color: gray;
        padding: 5px;
        border: 5px solid black;
        position: relative;
      }

      .absolute {
        position: absolute;
        width: 50px;
        height: 50px;
      }

      .item {
        background-color: gainsboro;
      }

      #firstItem {
        background: magenta;
        grid-column-start: 2;
        grid-column-end: 3;
        grid-row-start: 2;
        grid-row-end: 3;
        align-self: center;
        justify-self: end;
      }

      #secondItem {
        background: cyan;
        grid-column-start: auto;
        grid-column-end: 2;
        grid-row-start: 3;
        grid-row-end: auto;
        bottom: 30px;
      }

      #thirdItem {
        background: yellow;
        left: 200px;
      }

      #fourthItem {
        background: lime;
        grid-column-start: 5;
        grid-column-end: 6;
      }

      #fifthItem {
        grid-column-start: auto;
        grid-column-end: 1;
        grid-row-start: 2;
        grid-row-end: 3;
        background-color: hotpink;
      }

      #sixthItem {
        grid-column-start: 4;
        grid-column-end: auto;
        grid-row-start: 2;
        grid-row-end: 3;
        background-color: purple;
      }

      #seventhItem {
        grid-column: -5 / 1;
        grid-row: 3 / -1;
        background-color: darkgreen;
      }

      .descendant {
        background: blue;
        grid-column: 3;
        grid-row: 3;
      }

      #positioned {
        left: 0;
        top: 0;
      }

    </style>
    <div id="wrapper">
      <div id="grid">
        <div class="absolute" id="firstItem"></div>
        <div class="absolute" id="secondItem"></div>
        <div class="absolute" id="thirdItem"></div>
        <div class="absolute" id="fourthItem"></div>
        <div class="absolute" id="fifthItem"></div>
        <div class="absolute" id="sixthItem"></div>
        <div class="absolute" id="seventhItem"></div>
        <div class="item">
          <div class="absolute descendant"></div>
        </div>
        <div class="item">
          <div class="absolute descendant" id="positioned"></div>
        </div>
        <div class="item"></div>
        <div class="item"></div>
        <div class="item"></div>
        <div class="item"></div>
        <div class="item"></div>
        <div class="item"></div>
        <div class="item"></div>
      </div>
    </div>
  )HTML");
  String dump = DumpFragmentTree(GetElementById("wrapper"));

  String expectation = R"DUMP(.:: LayoutNG Physical Fragment Tree ::.
  offset:unplaced size:1000x320
    offset:0,0 size:320x320
      offset:10,10 size:100x100
      offset:110,10 size:100x100
      offset:210,10 size:100x100
      offset:10,110 size:100x100
      offset:110,110 size:100x100
      offset:210,110 size:100x100
      offset:10,210 size:100x100
      offset:110,210 size:100x100
      offset:210,210 size:100x100
      offset:10,10 size:50x50
      offset:210,210 size:50x50
      offset:160,135 size:50x50
      offset:5,235 size:50x50
      offset:205,5 size:50x50
      offset:5,5 size:50x50
      offset:5,110 size:50x50
      offset:310,110 size:50x50
      offset:5,210 size:50x50
)DUMP";
  EXPECT_EQ(expectation, dump);
}

TEST_F(GridLayoutAlgorithmTest, NGGridAxisType) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #grid {
        display: grid;
      }

      #subgrid {
        grid-template-columns: subgrid;
        grid-template-rows: subgrid [a];
      }

    </style>
    <div id="grid">
      <div id="subgrid"></div>
    </div>
  )HTML");

  BlockNode grid_node(GetLayoutBoxByElementId("grid"));
  BlockNode subgrid_node(GetLayoutBoxByElementId("subgrid"));
  const ComputedStyle& grid_style = grid_node.Style();
  const ComputedStyle& subgrid_style = subgrid_node.Style();

  EXPECT_EQ(grid_style.GridTemplateColumns().GetGridAxisType(),
            GridAxisType::kStandaloneAxis);
  EXPECT_EQ(grid_style.GridTemplateRows().GetGridAxisType(),
            GridAxisType::kStandaloneAxis);
  EXPECT_EQ(subgrid_style.GridTemplateColumns().GetGridAxisType(),
            GridAxisType::kSubgriddedAxis);
  EXPECT_EQ(subgrid_style.GridTemplateRows().GetGridAxisType(),
            GridAxisType::kSubgriddedAxis);
}

TEST_F(GridLayoutAlgorithmTest, SubgridLineNameList) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #grid {
        display: grid;
      }

      #subgrid {
        grid-template-columns: subgrid;
        grid-template-rows: subgrid [a] [b] [c];
      }

    </style>
    <div id="grid">
      <div id="subgrid"></div>
    </div>
  )HTML");

  BlockNode subgrid_node(GetLayoutBoxByElementId("subgrid"));
  const ComputedStyle& subgrid_style = subgrid_node.Style();
  const ComputedGridTrackList& computed_grid_column_track_list =
      subgrid_style.GridTemplateColumns();
  const ComputedGridTrackList& computed_grid_row_track_list =
      subgrid_style.GridTemplateRows();

  EXPECT_EQ(computed_grid_column_track_list.GetGridAxisType(),
            GridAxisType::kSubgriddedAxis);
  EXPECT_EQ(computed_grid_row_track_list.GetGridAxisType(),
            GridAxisType::kSubgriddedAxis);

  EXPECT_TRUE(
      computed_grid_column_track_list.GetOrderedNamedGridLines().empty());

  const OrderedNamedGridLines& ordered_named_grid_row_lines =
      computed_grid_row_track_list.GetOrderedNamedGridLines();
  EXPECT_EQ(ordered_named_grid_row_lines.size(), 3u);

  const Vector<NamedGridLine> row_named_lines = {
      NamedGridLine(AtomicString("a")), NamedGridLine(AtomicString("b")),
      NamedGridLine(AtomicString("c"))};
  for (wtf_size_t i = 0; i < 3; ++i) {
    EXPECT_EQ(ordered_named_grid_row_lines.find(i)->value[0],
              row_named_lines[i]);
  }
}

TEST_F(GridLayoutAlgorithmTest, SubgridLineNameListWithRepeaters) {
  SetBodyInnerHTML(R"HTML(
    <style>
      #grid {
        display: grid;
      }

      #subgrid {
        grid-template-columns: subgrid [a] repeat(auto-fill, [b] [c]) [d];
        grid-template-rows: subgrid [a] repeat(2, [b] [c]) [d];
      }

    </style>
    <div id="grid">
      <div id="subgrid"></div>
    </div>
  )HTML");

  BlockNode subgrid_node(GetLayoutBoxByElementId("subgrid"));
  const ComputedStyle& subgrid_style = subgrid_node.Style();
  const ComputedGridTrackList& computed_grid_column_track_list =
      subgrid_style.GridTemplateColumns();
  const ComputedGridTrackList& computed_grid_row_track_list =
      subgrid_style.GridTemplateRows();

  EXPECT_EQ(computed_grid_column_track_list.GetGridAxisType(),
            GridAxisType::kSubgriddedAxis);
  EXPECT_EQ(computed_grid_row_track_list.GetGridAxisType(),
            GridAxisType::kSubgriddedAxis);

  const OrderedNamedGridLines& ordered_named_grid_column_lines =
      computed_grid_column_track_list.GetOrderedNamedGridLines();
  const OrderedNamedGridLines& auto_repeat_ordered_named_grid_column_lines =
      computed_grid_column_track_list.GetOrderedAutoRepeatNamedGridLines();

  EXPECT_EQ(ordered_named_grid_column_lines.size(), 2u);
  EXPECT_EQ(auto_repeat_ordered_named_grid_column_lines.size(), 2u);

  const Vector<NamedGridLine> column_named_lines = {
      NamedGridLine(AtomicString("a")), NamedGridLine(AtomicString("b")),
      NamedGridLine(AtomicString("c")), NamedGridLine(AtomicString("d"))};

  EXPECT_EQ(ordered_named_grid_column_lines.find(0)->value[0],
            column_named_lines[0]);
  EXPECT_EQ(ordered_named_grid_column_lines.find(2)->value[0],
            column_named_lines[3]);
  for (wtf_size_t i = 0; i < 2; ++i) {
    EXPECT_EQ(auto_repeat_ordered_named_grid_column_lines.find(i)->value[0],
              column_named_lines[i + 1]);
  }

  const OrderedNamedGridLines& ordered_named_grid_row_lines =
      computed_grid_row_track_list.GetOrderedNamedGridLines();
  EXPECT_EQ(ordered_named_grid_row_lines.size(), 6u);

  const Vector<NamedGridLine> row_named_lines = {
      NamedGridLine(AtomicString("a")),
      NamedGridLine(AtomicString("b"), /* is_in_repeat */ true,
                    /* is_first_repeat */ true),
      NamedGridLine(AtomicString("c"), /* is_in_repeat */ true,
                    /* is_first_repeat */ true),
      NamedGridLine(AtomicString("b"), /* is_in_repeat */ true),
      NamedGridLine(AtomicString("c"), /* is_in_repeat */ true),
      NamedGridLine(AtomicString("d"))};

  for (wtf_size_t i = 0; i < 6; ++i) {
    EXPECT_EQ(ordered_named_grid_row_lines.find(i)->value[0],
              row_named_lines[i]);
  }
}

TEST_F(GridLayoutAlgorithmTest, SingleAxisScrollerAutoMinSizeUseCount) {
  ScopedSingleAxisScrollContainersForTest single_axis_scroll_containers(true);

  SetBodyInnerHTML(R"HTML(
    <div style='display: grid'>
      <div style='overflow-x: auto; overflow-y: clip; min-height: 0'></div>
    </div>
  )HTML");
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kSingleAxisScrollerAutoMinSize));
  GetDocument().ClearUseCounterForTesting(
      WebFeature::kSingleAxisScrollerAutoMinSize);

  SetBodyInnerHTML(R"HTML(
    <div style='display: grid'>
      <div style='overflow-x: clip; overflow-y: auto'></div>
    </div>
  )HTML");
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kSingleAxisScrollerAutoMinSize));
  GetDocument().ClearUseCounterForTesting(
      WebFeature::kSingleAxisScrollerAutoMinSize);

  SetBodyInnerHTML(R"HTML(
    <div style='display: grid'>
      <div style='writing-mode: vertical-rl;
                  overflow-x: clip; overflow-y: auto'></div>
    </div>
  )HTML");
  EXPECT_TRUE(
      GetDocument().IsUseCounted(WebFeature::kSingleAxisScrollerAutoMinSize));
  GetDocument().ClearUseCounterForTesting(
      WebFeature::kSingleAxisScrollerAutoMinSize);

  SetBodyInnerHTML(R"HTML(
    <div style='display: grid'>
      <div style='overflow-y: auto'></div>
    </div>
  )HTML");
  EXPECT_FALSE(
      GetDocument().IsUseCounted(WebFeature::kSingleAxisScrollerAutoMinSize));
}

// Check that placing items (`PlaceItems()` in
// `GridLayoutAlgorithm::PlaceGridItemsForFragmentation()`) twice doesn't
// duplicate OOF fragments.
TEST_F(GridLayoutAlgorithmTest, FragmentedOofInGridPlaceItemsTwice) {
  ScopedFragmentedOofInCbForTest enable_flag(true);
  SetBodyInnerHTML(R"HTML(
    <div id="multicol" style="columns:4; column-fill:auto; height:100px;">
      <div style="display:grid; position:relative;">
        <div id="elm" style="position:absolute; width:100%; height:500px;"></div>
        <div style="height:100px;"></div>
        <div style="height:50px;"></div>
        <div style="break-before:column;"></div>
      </div>
    </div>
  )HTML");
  const auto* elm = GetLayoutBoxByElementId("elm");
  EXPECT_EQ(elm->PhysicalFragmentCount(), 5u);

  const auto* multicol = GetLayoutBoxByElementId("multicol");
  ASSERT_EQ(multicol->PhysicalFragmentCount(), 1u);

  // Count the number of fragment representation for #elm in the tree.
  class FragmentCounter : public PhysicalFragmentTraversalListener {
   public:
    unsigned count = 0;

    NextStep HandleEntry(const PhysicalBoxFragment& fragment,
                         PhysicalOffset,
                         bool) override {
      if (const Element* element = DynamicTo<Element>(fragment.GetNode())) {
        if (element->GetIdAttribute() == "elm") {
          count++;
        }
      }
      return kContinue;
    }
  };
  FragmentCounter counter;
  ForAllBoxFragmentDescendants(*multicol->GetPhysicalFragment(0),
                               kFragmentTraversalOptionNone, counter);
  EXPECT_EQ(counter.count, 5u);
}

}  // namespace blink
