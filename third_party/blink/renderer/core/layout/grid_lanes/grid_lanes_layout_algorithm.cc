// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be found
// in the LICENSE file.

#include "third_party/blink/renderer/core/layout/grid_lanes/grid_lanes_layout_algorithm.h"

#include <algorithm>

#include "base/containers/span.h"
#include "base/notreached.h"
#include "third_party/blink/renderer/core/layout/fragmentation_utils.h"
#include "third_party/blink/renderer/core/layout/grid/grid_baseline_accumulator.h"
#include "third_party/blink/renderer/core/layout/grid/grid_data.h"
#include "third_party/blink/renderer/core/layout/grid/grid_item.h"
#include "third_party/blink/renderer/core/layout/grid/grid_layout_utils.h"
#include "third_party/blink/renderer/core/layout/grid/grid_node.h"
#include "third_party/blink/renderer/core/layout/grid/grid_track_collection.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/grid_lanes_break_token_data.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/grid_lanes_gap_accumulator.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/grid_lanes_item_iterator.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/grid_lanes_running_positions.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/layout_grid_lanes.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/stacking_baseline_accumulator.h"
#include "third_party/blink/renderer/core/layout/layout_utils.h"
#include "third_party/blink/renderer/core/layout/length_utils.h"
#include "third_party/blink/renderer/core/layout/logical_box_fragment.h"
#include "third_party/blink/renderer/core/layout/relative_utils.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

// Per-item layout state shared by row and column fragmentation. Columns commit
// results immediately; rows retain them until whole-row break decisions are
// complete, and reuse this state when relayout is needed for row expansion.
struct GridLanesFragmentationItem {
  DISALLOW_NEW();

  GridLanesFragmentationItem(const GridLanesItemData* data,
                             const BlockBreakToken* token,
                             wtf_size_t lane_idx)
      : data(data), token(token), lane_idx(lane_idx) {}

  void Trace(Visitor* visitor) const {
    visitor->Trace(data);
    visitor->Trace(token);
    visitor->Trace(result);
  }
  Member<const GridLanesItemData> data;
  Member<const BlockBreakToken> token;
  Member<const LayoutResult> result;
  LogicalOffset offset;
  LogicalRect area;
  wtf_size_t lane_idx;
  bool min_block_size_should_encompass_intrinsic_size = false;
};

struct GridLanesPlacedItem {
  DISALLOW_NEW();

  GridLanesPlacedItem(const LayoutResult* result,
                      const LogicalOffset& offset,
                      const BoxStrut& margins)
      : result(result), offset(offset), margins(margins) {}

  void Trace(Visitor* visitor) const { visitor->Trace(result); }

  Member<const LayoutResult> result;
  LogicalOffset offset;
  BoxStrut margins;
};

namespace {

struct ReadingFlowItem {
  DISALLOW_NEW();

 public:
  void Trace(Visitor* visitor) const { visitor->Trace(item); }

  Member<GridItemData> item;
  LayoutUnit end_offset;
  LayoutUnit stacking_size;
  bool is_already_read = false;
};

struct ReadingLane {
  wtf_size_t next_item_idx = 0;
  wtf_size_t end_idx = 0;
};

LayoutUnit StackingAxisGap(const ComputedStyle& style,
                           LogicalSize percentage_resolution_size) {
  const GridTrackSizingDirection grid_axis_direction =
      style.GridLanesTrackSizingDirection();
  const GridTrackSizingDirection stacking_axis_direction =
      OppositeDirection(grid_axis_direction);
  return GridTrackSizingAlgorithm::CalculateGutterSize(
      style, percentage_resolution_size, stacking_axis_direction);
}

// For subgrid items, fix the available size along the subgridded axis to the
// size carved out by the parent grid-lanes (minus the subgrid's own margins).
// This ensures the subgrid's tracks line up with the parent's and that the
// subgrid doesn't size itself independently in that dimension.
void ApplySubgridFixedAvailableSize(
    const SubgriddedItemData& subgridded_item,
    const LogicalSize& containing_size,
    WritingDirectionMode container_writing_direction,
    LogicalSize& fixed_available_size) {
  if (!subgridded_item.IsSubgrid()) {
    return;
  }
  const auto subgrid_margins = ComputeMarginsFor(subgridded_item->node.Style(),
                                                 containing_size.inline_size,
                                                 container_writing_direction);
  const auto fixed_size = ShrinkLogicalSize(containing_size, subgrid_margins);
  if (subgridded_item->has_subgridded_columns) {
    fixed_available_size.inline_size = fixed_size.inline_size;
  } else if (subgridded_item->has_subgridded_rows) {
    fixed_available_size.block_size = fixed_size.block_size;
  }
}

GridSizingTree BuildAndSizeSubgridSizingTree(
    const GridLayoutAlgorithm& algorithm,
    const SubgriddedItemData& subgridded_item_data,
    const GridLineResolver& parent_line_resolver,
    SizingConstraint sizing_constraint) {
  GridSizingTree sizing_tree;
  BuildGridSizingSubtree(algorithm, algorithm.Node().CachedLineResolver(),
                         &sizing_tree,
                         /*opt_oof_children=*/nullptr, subgridded_item_data,
                         &parent_line_resolver, sizing_constraint);
  const GridSizingSubtree sizing_subtree(&sizing_tree);

  // TODO(yanlingwang): Recompute inherited and standalone-axis baselines when
  // rebuilding the subgrid sizing tree.
  algorithm.InitializeTrackSizes(sizing_subtree, subgridded_item_data);

  // TODO(yanlingwang): Handle additional sizing passes when resolved row sizes
  // change block-size-dependent item contributions.
  for (auto direction : {kForColumns, kForRows}) {
    ValidateMinMaxSizesCache(algorithm.Node(), sizing_subtree, direction);
    algorithm.CompleteTrackSizingAlgorithm(sizing_subtree, subgridded_item_data,
                                           direction, sizing_constraint);
  }
  return sizing_tree;
}

wtf_size_t FindRowGroupEnd(
    const HeapVector<GridLanesFragmentationItem>& row_items,
    wtf_size_t begin) {
  const wtf_size_t row_idx = row_items[begin].lane_idx;
  wtf_size_t end = begin + 1;
  while (end < row_items.size() && row_items[end].lane_idx == row_idx) {
    ++end;
  }
  return end;
}

}  // namespace

GridLanesLayoutAlgorithm::GridLanesLayoutAlgorithm(
    const LayoutAlgorithmParams& params)
    : LayoutAlgorithm(params) {
  DCHECK(params.space.IsNewFormattingContext());
  const auto& node = Node();
  const auto& constraint_space = GetConstraintSpace();

  // At various stages of the algorithm we need to know the grid-lanes
  // available-size. If it's initially indefinite, we need to know the min/max
  // sizes as well. Initialize all these to the same value.
  grid_lanes_available_size_ = grid_lanes_min_available_size_ =
      grid_lanes_max_available_size_ = ChildAvailableSize();
  ComputeAvailableSizes(BorderScrollbarPadding(), node, constraint_space,
                        container_builder_, grid_lanes_available_size_,
                        grid_lanes_min_available_size_,
                        grid_lanes_max_available_size_);
  // If block-size containment applies, compute the block-size ignoring
  // children.
  if (grid_lanes_available_size_.block_size == kIndefiniteSize &&
      node.ShouldApplyBlockSizeContainment()) {
    contain_intrinsic_block_size_ = ComputeIntrinsicBlockSizeIgnoringChildren();
    // Resolve the block-size and set the available sizes.
    const LayoutUnit block_size = ComputeBlockSizeForFragment(
        constraint_space, node, BorderPadding(), *contain_intrinsic_block_size_,
        container_builder_.InlineSize());

    grid_lanes_available_size_.block_size =
        grid_lanes_min_available_size_.block_size =
            grid_lanes_max_available_size_.block_size =
                (block_size - BorderScrollbarPadding().BlockSum())
                    .ClampNegativeToZero();
  }
}

void GridLanesLayoutAlgorithm::SetupRelayoutData(
    const GridLanesLayoutAlgorithm& previous,
    RelayoutType relayout_type) {
  LayoutAlgorithm::SetupRelayoutData(previous, relayout_type);
  if (relayout_type == kRelayoutWithNewRowSizes) {
    CHECK(previous.row_growth_relayout_state_);
    row_growth_relayout_state_ = previous.row_growth_relayout_state_;
    stacking_axis_size_ = previous.stacking_axis_size_;
  }
}

GridLineResolver GridLanesLayoutAlgorithm::BuildGridLineResolver(
    const GridArea& subgrid_area,
    const GridLineResolver* parent_line_resolver,
    bool can_inherit_line_names_from_parent) const {
  DCHECK(parent_line_resolver);

  // TODO(yanlingwang): Handle automatic repetitions for grid-lanes
  // subgrids.
  return GridLineResolver(Style(), *parent_line_resolver, subgrid_area,
                          /*column_auto_repetitions=*/0,
                          /*row_auto_repetitions=*/0,
                          can_inherit_line_names_from_parent);
}

MinMaxSizesResult GridLanesLayoutAlgorithm::ComputeMinMaxSizes(
    const MinMaxSizesInput&) {
  // If the intrinsic inline size has been overridden, use the provided value.
  const auto& node = Node();
  LayoutUnit override_intrinsic_inline_size =
      node.OverrideIntrinsicContentInlineSize();

  auto FixedMinMaxSizes = [&](LayoutUnit size) -> MinMaxSizesResult {
    size += BorderScrollbarPadding().InlineSum();
    return {{size, size}, /*depends_on_block_constraints=*/false};
  };

  if (override_intrinsic_inline_size != kIndefiniteSize) {
    return FixedMinMaxSizes(override_intrinsic_inline_size);
  }

  const ComputedStyle& style = Style();
  const auto grid_axis_direction = style.GridLanesTrackSizingDirection();
  const bool is_for_columns = grid_axis_direction == kForColumns;

  // Grid-lanes subgrids in the column direction inherit their column geometry,
  // so their intrinsic inline size can be calculated without measuring
  // children.
  const auto* layout_subtree = GetConstraintSpace().GetGridLayoutSubtree();
  if (is_for_columns && layout_subtree) {
    return FixedMinMaxSizes(
        layout_subtree->LayoutData()->Columns().CalculateSetSpanSize());
  }

  GridItems* grid_items = nullptr;

  auto ComputeIntrinsicInlineSize = [&](SizingConstraint sizing_constraint) {
    const bool should_apply_inline_size_containment =
        node.ShouldApplyInlineSizeContainment();

    std::optional<GridSizingTree> sizing_tree;
    LayoutUnit total_intrinsic_block_size;
    if (layout_subtree) {
      grid_items = PrepareGridLanesSubgridItems(
          should_apply_inline_size_containment,
          /*opt_oof_children=*/nullptr, &total_intrinsic_block_size);
    } else {
      sizing_tree.emplace(ComputeGridLanesSizingTree(
          sizing_constraint, should_apply_inline_size_containment, &grid_items,
          /*opt_oof_children=*/nullptr, &total_intrinsic_block_size));
    }
    CHECK(grid_items);
    CHECK_NE(sizing_tree.has_value(), layout_subtree != nullptr);
    GridLayoutData* layout_data =
        sizing_tree ? &sizing_tree->LayoutData() : layout_subtree->LayoutData();
    const auto& track_collection =
        is_for_columns ? layout_data->Columns() : layout_data->Rows();
    if (is_for_columns) {
      // Track sizing is done during the guess placement step, so at this point,
      // getting the width of all of the columns should correctly give us the
      // intrinsic inline size.
      return track_collection.CalculateSetSpanSize();
    }

    if (grid_items->IsEmpty()) {
      return LayoutUnit();
    }

    GridLanesRunningPositions running_positions(
        track_collection, style,
        ResolveFitToleranceForGridLanes(style, grid_lanes_available_size_));
    // Placement takes a subtree view of the local `sizing_tree`, or uses
    // `layout_subtree` when geometry is inherited.
    const GridSizingSubtree sizing_subtree =
        sizing_tree ? GridSizingSubtree(&sizing_tree.value())
                    : GridSizingSubtree();
    PlaceGridLanesItems(*grid_items, sizing_subtree ? &sizing_subtree : nullptr,
                        sizing_subtree ? nullptr : layout_subtree, *layout_data,
                        running_positions, &total_intrinsic_block_size,
                        sizing_constraint);

    // `stacking_axis_gap` represents the space between each of the items
    // in the row. We need to subtract this as it is always added to
    // `running_positions` whenever an item is placed, but the very last
    // addition should be deleted as there is no item after it.
    const auto stacking_axis_gap =
        StackingAxisGap(style, grid_lanes_available_size_);
    return running_positions.GetStackingAxisSizeForSpan(
               GridSpan::TranslatedDefiniteGridSpan(
                   /*start_line=*/0,
                   /*end_line=*/track_collection.EndLineOfImplicitGrid())) -
           stacking_axis_gap;
  };

  // The min-content size of the stacking axis of a grid-lanes container should
  // be the same as its max-content size, similar to the "stacking" axis
  // in block layout. As such, for row containers, the min-content size is set
  // to max-content.
  const LayoutUnit max_content =
      ComputeIntrinsicInlineSize(SizingConstraint::kMaxContent);
  MinMaxSizes intrinsic_sizes{max_content, max_content};
  if (is_for_columns) {
    intrinsic_sizes.min_size =
        ComputeIntrinsicInlineSize(SizingConstraint::kMinContent);
  }
  intrinsic_sizes += BorderScrollbarPadding().InlineSum();

  // During normal track sizing, item contribution measurement marks each
  // item whose inline contribution depends on block-size constraints. A
  // row-direction subgrid reuses parent-sized rows and skips that measurement
  // for its reconstructed items, so conservatively treat any non-empty subgrid
  // as block-size dependent.
  // TODO(yanlingwang): Determine block-size dependencies more precisely for
  // subgrids with inherited rows.
  const bool depends_on_block_constraints =
      GetConstraintSpace().GetGridLayoutSubtree() && !is_for_columns
          ? !grid_items->IsEmpty()
          : HasBlockSizeDependentGridItem(*grid_items);
  return {intrinsic_sizes, depends_on_block_constraints};
}

LayoutUnit GridLanesLayoutAlgorithm::ComputeSubgridStackingSize(
    const GridSizingSubtree& sizing_subtree,
    SizingConstraint sizing_constraint) {
  CHECK(sizing_subtree.HasValidRootFor(Node()));
  const auto direction = Style().GridLanesTrackSizingDirection();
  auto& layout_data = sizing_subtree.LayoutData();
  CHECK(layout_data.HasSubgriddedAxis(direction));
  const auto& tracks =
      direction == kForColumns ? layout_data.Columns() : layout_data.Rows();
  if (tracks.HasIndefiniteSet()) {
    sizing_subtree.SetSubgridHasIndefiniteAxis();
    if (sizing_constraint == SizingConstraint::kLayout) {
      // Layout measurement cannot use unresolved inherited geometry.
      sizing_constraint = SizingConstraint::kMaxContent;
    }
  }

  bool must_invalidate_placement_cache = false;
  auto* items = Node().ConstructGridItems(Node().CachedLineResolver(),
                                          &must_invalidate_placement_cache);
  CHECK(!must_invalidate_placement_cache);
  if (items->IsEmpty()) {
    return LayoutUnit();
  }

  GridLanesRunningPositions running_positions(
      tracks, Style(),
      ResolveFitToleranceForGridLanes(Style(), grid_lanes_available_size_));
  const auto stacking_gap =
      StackingAxisGap(Style(), grid_lanes_available_size_);
  RunGridLanesPlacementPhase(
      *items, &sizing_subtree, /*layout_subtree=*/nullptr, layout_data,
      sizing_constraint, stacking_gap, PlacementPhase::kMeasureSubgridStacking,
      /*baseline_accumulator=*/nullptr, running_positions);
  return running_positions.GetStackingAxisSizeForSpan(
             GridSpan::TranslatedDefiniteGridSpan(
                 /*start_line=*/0,
                 /*end_line=*/tracks.EndLineOfImplicitGrid())) -
         stacking_gap;
}

LayoutUnit GridLanesLayoutAlgorithm::ComputeSubgridItemStackingSize(
    const GridSizingSubtree& child_subtree,
    const SubgriddedItemData& item,
    const ConstraintSpace& space,
    SizingConstraint sizing_constraint) {
  const auto& node = item->node;
  auto MinMaxSizesFunc = [&](SizeType type) -> MinMaxSizesResult {
    if (item.IsSubgrid()) {
      return ComputeMinMaxSizesForSubgrid(node, child_subtree, space);
    }
    return node.ComputeMinMaxSizes(node.Style().GetWritingMode(), type, space,
                                   MinMaxSizesInput::UnconstrainedUntriaged());
  };
  const bool is_inline_stacking_axis =
      (Style().GridLanesTrackSizingDirection() == kForColumns) !=
      item->is_parallel_with_root_grid;
  if (is_inline_stacking_axis) {
    const auto sizes =
        ComputeMinAndMaxContentContributionForSelf(node, space, MinMaxSizesFunc)
            .sizes;
    return sizing_constraint == SizingConstraint::kMinContent ? sizes.min_size
                                                              : sizes.max_size;
  }
  if (item.IsSubgrid()) {
    return ComputeBlockSizeForSubgrid(child_subtree, *item, space,
                                      sizing_constraint);
  }

  const LayoutResult* result;
  if (space.AvailableSize().inline_size == kIndefiniteSize) {
    const auto sizes =
        ComputeMinAndMaxContentContributionForSelf(node, space, MinMaxSizesFunc)
            .sizes;
    const auto fallback_space = CreateConstraintSpaceForMeasure(
        item, /*opt_fixed_inline_size=*/sizes.max_size,
        /*make_grid_axis_definite=*/true, /*is_for_min_max_sizing=*/true,
        /*opt_layout_subtree=*/nullptr, /*is_for_subgrid_stacking=*/true);
    result = LayoutGridItemForMeasure(*item, fallback_space, sizing_constraint);
  } else {
    result = LayoutGridItemForMeasure(*item, space, sizing_constraint);
  }
  return LogicalBoxFragment(
             node.Style().GetWritingDirection(),
             To<PhysicalBoxFragment>(result->GetPhysicalFragment()))
      .BlockSize();
}

MinMaxSizesResult GridLanesLayoutAlgorithm::ComputeSubgridMinMaxSizes(
    const GridSizingSubtree& sizing_subtree) {
  CHECK_EQ(Style().GridLanesTrackSizingDirection(), kForRows);
  const auto size = ComputeSubgridStackingSize(sizing_subtree,
                                               SizingConstraint::kMaxContent) +
                    BorderScrollbarPadding().InlineSum();
  return {{size, size}, !sizing_subtree.GetGridItems().IsEmpty()};
}

LayoutUnit GridLanesLayoutAlgorithm::ComputeSubgridIntrinsicBlockSize(
    const GridSizingSubtree& sizing_subtree,
    SizingConstraint sizing_constraint) {
  CHECK_EQ(Style().GridLanesTrackSizingDirection(), kForColumns);
  // The parent's min-content column query must not also apply a min-content
  // constraint to the subgrid's stacking axis. Its automatic block size uses
  // max-content sizing.
  if (sizing_constraint == SizingConstraint::kMinContent) {
    sizing_constraint = SizingConstraint::kMaxContent;
  }
  return ComputeSubgridStackingSize(sizing_subtree, sizing_constraint) +
         BorderScrollbarPadding().BlockSum();
}

void GridLanesLayoutAlgorithm::ApplyTrackReverseOverflowShift(
    GridLayoutData* layout_data,
    LayoutUnit total_intrinsic_block_size) {
  const auto& node = Node();
  if (!node.IsScrollContainer() ||
      !Style().IsReverseGridLanesTrackDirection()) {
    return;
  }

  const bool is_for_columns =
      Style().GridLanesTrackSizingDirection() == kForColumns;
  auto& track_collection =
      is_for_columns ? layout_data->Columns() : layout_data->Rows();

  LayoutUnit grid_axis_content_size;
  if (is_for_columns) {
    grid_axis_content_size =
        container_builder_.InlineSize() - BorderScrollbarPadding().InlineSum();
  } else {
    const LayoutUnit adjusted_intrinsic_block_size = ClampIntrinsicBlockSize(
        GetConstraintSpace(), node, GetBreakToken(), BorderScrollbarPadding(),
        total_intrinsic_block_size + BorderScrollbarPadding().BlockSum());
    const LayoutUnit block_size = ComputeBlockSizeForFragment(
        GetConstraintSpace(), node, BorderPadding(),
        contain_intrinsic_block_size_.value_or(adjusted_intrinsic_block_size),
        container_builder_.InlineSize());
    grid_axis_content_size = block_size - BorderScrollbarPadding().BlockSum();
  }

  const LayoutUnit grid_axis_offset_adjustment =
      (track_collection.CalculateSetSpanSize() - grid_axis_content_size)
          .ClampNegativeToZero();

  if (grid_axis_offset_adjustment > LayoutUnit()) {
    track_collection.AdjustSetOffsets(/*set_index=*/0,
                                      -grid_axis_offset_adjustment);
  }
}

const LayoutResult* GridLanesLayoutAlgorithm::FinishLayout(
    const LayoutResult* result) {
  const LayoutResult::EStatus status = result->Status();
  if (status != LayoutResult::kNeedsEarlierBreak &&
      status != LayoutResult::kDisableFragmentation) {
    return result;
  }

  // Clear only the row-growth bit so the full relayout can start its own
  // row-growth retries without inheriting the prepared state.
  relayout_mode_ &= ~kRelayoutWithNewRowSizes;
  if (status == LayoutResult::kNeedsEarlierBreak) {
    return RelayoutAndBreakEarlier<GridLanesLayoutAlgorithm>(
        *result->GetEarlyBreak(), &column_early_breaks_);
  }

  // This container is clipped, and we reached the block-end. Lay the rest out
  // as one fragment.
  return RelayoutWithoutFragmentation<GridLanesLayoutAlgorithm>();
}

struct GridLanesLayoutAlgorithm::FragmentationState {
  STACK_ALLOCATED();

 public:
  GridLanesDataVector& grid_lanes;
  const GridLayoutSubtree& grid_layout_subtree;
  GridLayoutData& layout_data;
  GridSizingTree* sizing_tree;
  const GridItems* grid_items;
  LayoutUnit total_intrinsic_block_size;
  HeapVector<Member<LayoutBox>>& oof_children;
  std::optional<GridLanesGapGeometryState> gap_geometry_state;
  wtf_size_t first_eligible_row_idx = 0;
};

const LayoutResult* GridLanesLayoutAlgorithm::Layout() {
  if (row_growth_relayout_state_) {
    return LayoutFragmented(*row_growth_relayout_state_);
  }

  HeapVector<Member<LayoutBox>> oof_children;
  const auto& node = Node();
  const auto& border_scrollbar_padding = BorderScrollbarPadding();
  const auto& style = Style();
  const auto grid_axis_direction = style.GridLanesTrackSizingDirection();
  const bool is_for_columns = grid_axis_direction == kForColumns;
  const bool is_fragmented = InvolvedInBlockFragmentation(container_builder_);

  LayoutUnit total_intrinsic_block_size;
  GridLanesDataVector grid_lanes;
  const GridLayoutSubtree* grid_layout_subtree = nullptr;
  GridLayoutData* layout_data = nullptr;
  std::optional<GridLanesGapAccumulator> gap_accumulator;
  GridLanesGapGeometryState gap_geometry_state;
  std::optional<GridLanesGapGeometryState> fragment_gap_geometry_state;

  GridItems* grid_items = nullptr;
  std::optional<GridSizingTree> sizing_tree;

  if (IsBreakInside(GetBreakToken())) {
    const auto* grid_lanes_data =
        To<GridLanesBreakTokenData>(GetBreakToken()->TokenData());
    total_intrinsic_block_size = grid_lanes_data->total_intrinsic_block_size;
    grid_lanes = grid_lanes_data->grid_lanes;
    grid_layout_subtree = grid_lanes_data->grid_layout_subtree;
    layout_data = grid_layout_subtree->LayoutData();
    oof_children = grid_lanes_data->oof_children;
    fragment_gap_geometry_state = grid_lanes_data->gap_geometry_state;

    if (Style().BoxDecorationBreak() == EBoxDecorationBreak::kClone &&
        !GetBreakToken()->IsAtBlockEnd()) {
      // In the cloning box decorations model, the intrinsic block size of a
      // node grows by the size of the box decorations each time it fragments.
      total_intrinsic_block_size += border_scrollbar_padding.BlockSum();
    }
  } else {
    // Regular grid-lanes retains the sizing tree because placement can update
    // nested geometry. A subgrid instead uses finalized geometry inherited
    // from its parent.
    grid_layout_subtree = GetConstraintSpace().GetGridLayoutSubtree();
    if (grid_layout_subtree) {
      grid_items = PrepareGridLanesSubgridItems(
          node.ChildLayoutBlockedByDisplayLock(), &oof_children,
          &total_intrinsic_block_size);
      layout_data = grid_layout_subtree->LayoutData();
    } else {
      sizing_tree.emplace(ComputeGridLanesSizingTree(
          SizingConstraint::kLayout,
          /*should_apply_inline_size_containment=*/false, &grid_items,
          &oof_children, &total_intrinsic_block_size));
      layout_data = &sizing_tree->LayoutData();
      ApplyTrackReverseOverflowShift(layout_data, total_intrinsic_block_size);
    }
    CHECK(grid_items);

    const auto& track_collection =
        is_for_columns ? layout_data->Columns() : layout_data->Rows();
    const bool has_gap_rule = style.HasGapRule();
    // TODO(crbug.com/343257585): Handle gap decorations in fragmented row grid
    // lanes.
    const bool should_collect_fragment_gaps =
        has_gap_rule && is_fragmented && is_for_columns;
    if (has_gap_rule && !is_fragmented) {
      gap_accumulator.emplace(style);
      gap_accumulator->BuildMainGaps(track_collection);
    }
    const bool should_collect_gaps =
        gap_accumulator || should_collect_fragment_gaps;

    if (!grid_items->IsEmpty()) {
      GridLanesRunningPositions running_positions(
          track_collection, style,
          ResolveFitToleranceForGridLanes(style, grid_lanes_available_size_),
          grid_items->HasStackingAxisAlignment());

      const bool has_visual_reading_flow =
          style.ReadingFlow() == EReadingFlow::kGridLanesTrack ||
          style.ReadingFlow() == EReadingFlow::kGridLanesFlow;
      GridLanesDataVector* out_grid_lanes =
          (is_fragmented || gap_accumulator || has_visual_reading_flow)
              ? &grid_lanes
              : nullptr;
      // For standalone grid-lanes, `sizing_subtree` remains the single source
      // of truth during placement. A grid-lanes subgrid has no local sizing
      // tree and instead uses finalized geometry inherited through
      // `grid_layout_subtree`. `PlaceGridLanesItems` receives exactly one of
      // these sources.
      const GridSizingSubtree sizing_subtree =
          sizing_tree ? GridSizingSubtree(&sizing_tree.value())
                      : GridSizingSubtree();
      PlaceGridLanesItems(
          *grid_items, sizing_subtree ? &sizing_subtree : nullptr,
          grid_layout_subtree, *layout_data, running_positions,
          &total_intrinsic_block_size, SizingConstraint::kLayout,
          out_grid_lanes, should_collect_gaps ? &gap_geometry_state : nullptr);
    } else if (should_collect_gaps) {
      gap_geometry_state.stacking_gap =
          StackingAxisGap(style, grid_lanes_available_size_);
    }
    if (should_collect_fragment_gaps) {
      fragment_gap_geometry_state = gap_geometry_state;
    }

    // TODO(layout-dev): This isn't great but matches legacy. Ideally this
    // would only apply when we have only flexible track(s).
    if (grid_items->IsEmpty() && node.HasLineIfEmpty()) {
      total_intrinsic_block_size = std::max(
          total_intrinsic_block_size, node.EmptyLineBlockSize(GetBreakToken()));
    }

    total_intrinsic_block_size += border_scrollbar_padding.BlockSum();
    total_intrinsic_block_size = ClampIntrinsicBlockSize(
        GetConstraintSpace(), node, GetBreakToken(), border_scrollbar_padding,
        total_intrinsic_block_size);
  }

  if (is_fragmented) {
    if (sizing_tree) {
      // Placement can rebuild child geometry, so finalize the layout subtree
      // for fragmentation only after the items have been placed.
      grid_layout_subtree =
          MakeGarbageCollected<GridLayoutSubtree>(sizing_tree->FinalizeTree());
    }

    FragmentationState state{
        grid_lanes,   *grid_layout_subtree,
        *layout_data, sizing_tree ? &*sizing_tree : nullptr,
        grid_items,   total_intrinsic_block_size,
        oof_children, fragment_gap_geometry_state};
    const LayoutResult* result = LayoutFragmented(state);
    // Retry from this algorithm each time so every pass gets a fresh builder
    // without nesting row-growth relayouts.
    while (result->Status() ==
           LayoutResult::kNeedsRelayoutWithGridLanesRowGrowth) {
      row_growth_relayout_state_ = &state;
      result = Relayout<GridLanesLayoutAlgorithm>(kRelayoutWithNewRowSizes);
      row_growth_relayout_state_ = nullptr;
    }
    return result;
  }

  if (grid_items && !grid_items->IsEmpty()) {
    SetReadingFlowNodes(*grid_items, grid_lanes);
  }
  intrinsic_block_size_ = total_intrinsic_block_size;
  const LayoutUnit block_size =
      SetFinalFragmentGeometry(*layout_data, total_intrinsic_block_size);
#if DCHECK_IS_ON()
  container_builder_.CheckNoBlockFragmentation();
#endif

  if (gap_accumulator) {
    // Final stacking-axis content box, now that the block size is resolved.
    // For row containers the stacking axis is inline and already definite.
    const LayoutUnit final_stacking_size =
        is_for_columns ? block_size : container_builder_.InlineSize();
    const LayoutUnit content_box_start =
        is_for_columns ? border_scrollbar_padding.block_start
                       : border_scrollbar_padding.inline_start;
    const LayoutUnit content_box_end =
        final_stacking_size - (is_for_columns
                                   ? border_scrollbar_padding.block_end
                                   : border_scrollbar_padding.inline_end);

    // `MainGap`s span the final container content box (or the content when it
    // overflows). Explicit stacking-axis content alignment uses the bounds
    // captured during placement.
    LayoutUnit stacking_content_start = content_box_start;
    LayoutUnit stacking_content_end =
        std::max(content_box_end, content_box_start + stacking_axis_size_);
    if (const auto& bounds = gap_geometry_state.explicit_content_bounds) {
      stacking_content_start = bounds->start;
      stacking_content_end = bounds->end;
    }

    container_builder_.SetGapGeometry(gap_accumulator->FinalizeGapGeometry(
        grid_lanes, gap_geometry_state, stacking_content_start,
        stacking_content_end, container_builder_));
  }

  return FinishLayout(BuildFragment(
      *layout_data, sizing_tree ? &*sizing_tree : nullptr, grid_layout_subtree,
      grid_lanes, total_intrinsic_block_size, block_size, oof_children));
}

LayoutUnit GridLanesLayoutAlgorithm::StitchedBlockOffset() const {
  return IsBreakInside(GetBreakToken())
             ? OffsetInStitchedContainer() -
                   BorderScrollbarPadding().block_start
             : LayoutUnit();
}

const LayoutResult* GridLanesLayoutAlgorithm::LayoutFragmented(
    FragmentationState& state) {
  const LayoutUnit stitched_offset = StitchedBlockOffset();
  HeapVector<GridLanesCommittedGapItem> gap_items;
  const LayoutResult::EStatus pass_result = PlaceGridLanesItemsForFragmentation(
      state.grid_lanes, state.grid_layout_subtree, stitched_offset,
      &state.first_eligible_row_idx, &state.total_intrinsic_block_size,
      state.gap_geometry_state ? &gap_items : nullptr);
  if (pass_result != LayoutResult::kSuccess) {
    return FinishLayout(container_builder_.Abort(pass_result));
  }

  if (state.grid_items && !state.grid_items->IsEmpty()) {
    SetReadingFlowNodes(*state.grid_items, state.grid_lanes);
  }
  const auto& padding = BorderScrollbarPadding();
  const auto* token = GetBreakToken();
  if (state.grid_lanes.empty() && Node().HasLineIfEmpty()) {
    const LayoutUnit consumed =
        token ? token->ConsumedBlockSize() : LayoutUnit();
    intrinsic_block_size_ =
        (state.total_intrinsic_block_size - padding.block_end - consumed)
            .ClampNegativeToZero();
  }
  intrinsic_block_size_ =
      ClampIntrinsicBlockSize(GetConstraintSpace(), Node(), token, padding,
                              intrinsic_block_size_ + padding.block_end);
  LayoutUnit total_intrinsic_for_fragment = state.total_intrinsic_block_size;
  if (!GetConstraintSpace().HasKnownFragmentainerBlockSize() &&
      container_builder_.HasInflowChildBreakInside()) {
    total_intrinsic_for_fragment = intrinsic_block_size_;
    if (IsBreakInside(token)) {
      total_intrinsic_for_fragment += token->ConsumedBlockSize();
    }
  }
  const LayoutUnit block_size =
      SetFinalFragmentGeometry(state.layout_data, total_intrinsic_for_fragment);
  const BreakStatus break_status = FinishFragmentation(&container_builder_);
  if (break_status == BreakStatus::kDisableFragmentation) {
    return FinishLayout(
        container_builder_.Abort(LayoutResult::kDisableFragmentation));
  }
  CHECK_EQ(break_status, BreakStatus::kContinue);
  if (state.gap_geometry_state) {
    GridLanesGapAccumulator accumulator(Style());
    accumulator.BuildMainGaps(state.layout_data.Columns());
    container_builder_.SetGapGeometry(accumulator.FinalizeFragmentGapGeometry(
        *state.gap_geometry_state, gap_items, container_builder_));
  }
  return FinishLayout(BuildFragment(
      state.layout_data, state.sizing_tree, &state.grid_layout_subtree,
      state.grid_lanes, state.total_intrinsic_block_size, block_size,
      state.oof_children,
      state.gap_geometry_state ? &*state.gap_geometry_state : nullptr));
}

LayoutUnit GridLanesLayoutAlgorithm::SetFinalFragmentGeometry(
    const GridLayoutData& layout_data,
    LayoutUnit total_intrinsic_block_size) {
  const LayoutUnit block_size = ComputeBlockSizeForFragment(
      GetConstraintSpace(), Node(), BorderPadding(),
      contain_intrinsic_block_size_.value_or(total_intrinsic_block_size),
      container_builder_.InlineSize());
  container_builder_.SetFragmentsTotalBlockSize(block_size);
  container_builder_.SetIntrinsicBlockSize(intrinsic_block_size_);

  // For scrollable overflow purposes, set the inflow-bounds to the grid-lanes
  // track area, matching grid's behavior. The grid axis dimension comes from
  // the track sizes, and the stacking axis dimension comes from the placed
  // items.
  if (Node().IsScrollContainer()) {
    const bool is_for_columns =
        Style().GridLanesTrackSizingDirection() == kForColumns;
    const auto& track_collection =
        is_for_columns ? layout_data.Columns() : layout_data.Rows();

    LogicalOffset offset;
    LogicalSize size;
    if (is_for_columns) {
      offset = {track_collection.GetSetOffset(0),
                BorderScrollbarPadding().block_start};
      size = {track_collection.CalculateSetSpanSize(), stacking_axis_size_};
    } else {
      offset = {BorderScrollbarPadding().inline_start,
                track_collection.GetSetOffset(0)};
      size = {stacking_axis_size_, track_collection.CalculateSetSpanSize()};
    }

    container_builder_.SetInflowBounds(LogicalRect(offset, size));
  }
  return block_size;
}

const LayoutResult* GridLanesLayoutAlgorithm::BuildFragment(
    GridLayoutData& layout_data,
    GridSizingTree* sizing_tree,
    const GridLayoutSubtree* grid_layout_subtree,
    GridLanesDataVector& grid_lanes,
    LayoutUnit total_intrinsic_block_size,
    LayoutUnit block_size,
    HeapVector<Member<LayoutBox>>& oof_children,
    const GridLanesGapGeometryState* gap_geometry_state) {
  // Place out-of-flow items after setting the intrinsic block size, since
  // out-of-flow items don't contribute to the intrinsic size of the container.
  if (!oof_children.empty()) {
    PlaceOutOfFlowItems(layout_data, block_size, oof_children);
  }

  container_builder_.SetGridLayoutData(&layout_data);

  if (sizing_tree) {
    sizing_tree->ReleaseTrackSizingData();
  }

  if (GetConstraintSpace().HasBlockFragmentation()) {
    container_builder_.SetBreakTokenData(
        MakeGarbageCollected<GridLanesBreakTokenData>(
            std::move(grid_lanes), grid_layout_subtree,
            total_intrinsic_block_size, oof_children,
            gap_geometry_state
                ? std::optional<GridLanesGapGeometryState>(*gap_geometry_state)
                : std::nullopt));
  }

  LayoutResult::EStatus oof_status =
      container_builder_.HandleOofsAndSpecialDescendants();
  if (oof_status != LayoutResult::kSuccess) {
    return container_builder_.Abort(oof_status);
  }
  return container_builder_.ToBoxFragment();
}

void GridLanesLayoutAlgorithm::SetReadingFlowNodes(
    const GridItems& grid_items,
    const GridLanesDataVector& grid_lanes) {
  const auto& style = Style();
  const EReadingFlow reading_flow = style.ReadingFlow();
  const bool is_for_columns =
      style.GridLanesTrackSizingDirection() == kForColumns;
  if (reading_flow != EReadingFlow::kGridLanesOrder &&
      reading_flow != EReadingFlow::kGridLanesTrack &&
      reading_flow != EReadingFlow::kGridLanesFlow) {
    return;
  }

  auto* reading_flow_nodes =
      MakeGarbageCollected<GCedHeapVector<Member<blink::Node>>>();
  reading_flow_nodes->ReserveInitialCapacity(grid_items.Size());
  auto add_item_to_reading_flow_nodes = [&](const GridItemData& item) {
    if (blink::Node* node = item.node.GetDOMNode()) {
      reading_flow_nodes->push_back(node);
    }
  };

  if (reading_flow == EReadingFlow::kGridLanesOrder) {
    for (const auto& item : grid_items) {
      add_item_to_reading_flow_nodes(item);
    }
  } else {
    GridLanesItemIterator item_iterator(
        grid_lanes, /*break_token=*/nullptr,
        style.IsReverseGridLanesFillDirection()
            ? GridLanesItemIterator::kPreorder
            : GridLanesItemIterator::kPostorder,
        reading_flow == EReadingFlow::kGridLanesFlow
            ? GridLanesItemIterator::kCrossTrackReadingFlow
            : GridLanesItemIterator::kReadingFlow,
        is_for_columns);
    if (reading_flow == EReadingFlow::kGridLanesTrack) {
      for (auto entry = item_iterator.NextEntry(); !entry.IsNull();
           entry = item_iterator.NextEntry()) {
        if (!entry.grid_lanes_item) {
          // This is an out-of-flow positioned element that's resumed after a
          // break.
          continue;
        }
        add_item_to_reading_flow_nodes(*entry.grid_lanes_item->item);
      }
    } else {
      // A map from builder child index to the `ReadingFlowItem` (grid item data
      // and geometry needed to determine kGridLanesFlow order). During
      // fragmentation collection, indices are pre-fragmentation ordinals. Each
      // spanner appears only once.
      HeapVector<ReadingFlowItem> unique_reading_flow_items(
          GetConstraintSpace().HasBlockFragmentation()
              ? grid_items.Size()
              : container_builder_.Children().size());

      // An ordered list of indexes into `unique_reading_flow_items` in
      // kGridLanesTrack order. Each item has an entry in every lane it
      // occupies, so spanners appear multiple times, each pointing to the same
      // unique index.
      Vector<wtf_size_t> reading_flow_item_entries;
      reading_flow_item_entries.ReserveInitialCapacity(grid_items.Size());

      // An ordered list of all the lanes that have items not yet added to the
      // reading flow.
      Vector<ReadingLane> active_reading_lanes;
      active_reading_lanes.ReserveInitialCapacity(grid_lanes.size());

      // Run through all the items from the iterator, populating all of
      // the above variables. Note that the iteration finishes each lane before
      // moving to the next, so we can depend on that to optimize our
      // processing.
      wtf_size_t current_lane_idx = kNotFound;
      for (auto entry = item_iterator.NextEntry(); !entry.IsNull();
           entry = item_iterator.NextEntry()) {
        if (!entry.grid_lanes_item) {
          // Token-only entries are resumed out-of-flow descendants.
          continue;
        }

        // If this entry will be the first item in its lane (i.e., the lane
        // index differs from the previous item's lane index), create a new
        // active reading lane starting at this item. (The end of the range is
        // updated below).
        if (entry.grid_lane_idx != current_lane_idx) {
          const wtf_size_t start = reading_flow_item_entries.size();
          active_reading_lanes.push_back(ReadingLane{start, start});
          current_lane_idx = entry.grid_lane_idx;
        }

        const auto& data = *entry.grid_lanes_item->grid_lanes_placement_data;
        reading_flow_item_entries.push_back(data.builder_child_index);

        // Mark the end of this lane assuming this was the last item in the
        // lane. If there are more items in this lane, this value will be
        // updated as they are reached.
        active_reading_lanes.back().end_idx = reading_flow_item_entries.size();

        // Spanners only need to be calculated once, so skip out
        // if this is a continuation.
        if (!entry.grid_lanes_item->is_item_start) {
          continue;
        }

        // Fetch the relevant placement data for this item - namely, using the
        // logical stacking axis (block for columns, inline for rows), the
        // stacking size of the item (for later determining overlap percentages)
        // and the end offset of the item (for later determining reading flow
        // region divisions).
        LogicalOffset offset;
        LayoutUnit stacking_size;
        if (GetConstraintSpace().HasBlockFragmentation()) {
          // The collection pass retains geometry before fragmentation, so we
          // can use that here.
          offset = data.placement_data.offset;
          stacking_size = data.stacking_axis_length;
        } else {
          // Use the final child geometry, including deferred fill-reverse and
          // stacking-axis self-alignment.
          const auto& child =
              container_builder_.Children()[data.builder_child_index];
          offset = child.offset;
          const LogicalBoxFragment fragment(
              container_builder_.GetWritingDirection(),
              To<PhysicalBoxFragment>(*child.fragment));
          stacking_size =
              is_for_columns ? fragment.BlockSize() : fragment.InlineSize();
        }
        const LayoutUnit start =
            is_for_columns ? offset.block_offset : offset.inline_offset;
        const LayoutUnit end = start + stacking_size;

        unique_reading_flow_items[data.builder_child_index] =
            ReadingFlowItem{entry.grid_lanes_item->item, end, stacking_size};
      }

      while (!active_reading_lanes.empty()) {
        LayoutUnit region_end_offset = LayoutUnit::Min();
        // Look at the next unhandled item in each lane, skipping spanners
        // already read in a previous region, and bump out `region_end_offset`
        // to the furthest one out. This establishes our reading region.
        for (auto& reading_lane : active_reading_lanes) {
          while (reading_lane.next_item_idx < reading_lane.end_idx &&
                 unique_reading_flow_items
                     [reading_flow_item_entries[reading_lane.next_item_idx]]
                         .is_already_read) {
            ++reading_lane.next_item_idx;
          }
          if (reading_lane.next_item_idx < reading_lane.end_idx) {
            region_end_offset = std::max(
                region_end_offset,
                unique_reading_flow_items
                    [reading_flow_item_entries[reading_lane.next_item_idx]]
                        .end_offset);
          }
        }

        // Go through each lane, add the first item, and continue adding
        // additional items to the reading flow until we find one that extends
        // more than 1/3 past the current reading region (or we reach the end of
        // the lane). This is a provisional heuristic, pending resolution of
        // https://github.com/w3c/csswg-drafts/issues/5675.
        wtf_size_t active_lane_count = 0;
        for (auto& reading_lane : active_reading_lanes) {
          bool is_first = true;
          for (auto& index = reading_lane.next_item_idx;
               index < reading_lane.end_idx; ++index) {
            auto& item =
                unique_reading_flow_items[reading_flow_item_entries[index]];
            // If this is a spanner that has already been included in
            // our final reading flow (in another lane), don't consider
            // adding it again, but do ensure we treat it as our 'first item'
            // if we are still looking for one of those.
            if (item.is_already_read) {
              is_first = false;
              continue;
            }

            if (!is_first) {
              const LayoutUnit overflow =
                  (item.end_offset - region_end_offset).ClampNegativeToZero();
              // Compare in raw units to keep the exact 1/3 boundary. A
              // zero-sized item beyond region_end_offset also fails this test.
              if (int64_t{overflow.RawValue()} * 3 >
                  int64_t{item.stacking_size.RawValue()}) {
                break;
              }
            }
            add_item_to_reading_flow_nodes(*item.item);
            item.is_already_read = true;
            is_first = false;
          }
          if (reading_lane.next_item_idx < reading_lane.end_idx) {
            active_reading_lanes[active_lane_count++] = reading_lane;
          }
        }
        active_reading_lanes.Shrink(active_lane_count);
      }
    }
  }
  container_builder_.SetReadingFlowNodes(reading_flow_nodes);
}

namespace {

bool ShouldDeferFillReverse(const ComputedStyle& style,
                            bool is_for_columns,
                            const LogicalSize& child_available_size) {
  return is_for_columns && style.IsReverseGridLanesFillDirection() &&
         child_available_size.block_size == kIndefiniteSize;
}

LayoutUnit AlignContentOffset(
    LayoutUnit intrinsic_size,
    LayoutUnit container_size,
    LayoutUnit baseline_offset,
    const StyleContentAlignmentData& content_alignment,
    bool is_fill_reverse) {
  // Note: There is only ever one alignment subject for these properties in the
  // stacking axis, so the unique align-content / justify-content values boil
  // down to start, center, end, and baseline alignment. (The behavior of normal
  // and stretch is identical to start, and the distributed alignment values
  // behave as their fallback alignments.) [1].
  //
  // [1]: https://www.w3.org/TR/css-grid-3/#alignment
  LayoutUnit free_space = container_size - intrinsic_size;

  // If overflow is 'safe', we have to make sure we don't overflow the
  // 'start' edge (potentially cause some data loss as the overflow is
  // unreachable).
  if (content_alignment.Overflow() == OverflowAlignment::kSafe) {
    free_space = free_space.ClampNegativeToZero();
  }

  // With `fill-reverse`, items are instead positioned at the end edge of the
  // container, so the initial offset of our content is `free_space`, which
  // means we need to subtract `free_space` from our end result.
  LayoutUnit adjusted_offset;
  switch (content_alignment.Distribution()) {
    case ContentDistributionType::kSpaceAround:
    case ContentDistributionType::kSpaceEvenly:
      adjusted_offset = free_space / 2;
      return is_fill_reverse ? adjusted_offset - free_space : adjusted_offset;
    case ContentDistributionType::kSpaceBetween:
    case ContentDistributionType::kStretch:
    case ContentDistributionType::kDefault:
      break;
  }

  // Under `fill-reverse`, placement starts from the end of the container, so
  // `flow-start` behavior is equal to `end`, and `flow-end` behavior is equal
  // to `start`. We only check for `fill-reverse` because we are only working
  // with stacking axis content alignment here.
  ContentPosition used_position = content_alignment.GetUsedPosition();
  if (is_fill_reverse) {
    if (used_position == ContentPosition::kFlowStart) {
      used_position = ContentPosition::kEnd;
    } else if (used_position == ContentPosition::kFlowEnd) {
      used_position = ContentPosition::kStart;
    }
  }

  switch (used_position) {
    case ContentPosition::kLeft:
    case ContentPosition::kStart:
    case ContentPosition::kFlowStart:
    case ContentPosition::kNormal:
      adjusted_offset = LayoutUnit();
      break;
    case ContentPosition::kCenter:
      adjusted_offset = free_space / 2;
      break;
    case ContentPosition::kRight:
    case ContentPosition::kEnd:
    case ContentPosition::kFlowEnd:
      adjusted_offset = free_space;
      break;
    case ContentPosition::kBaseline:
    case ContentPosition::kLastBaseline:
      adjusted_offset = baseline_offset;
      break;
    case ContentPosition::kFlexStart:
    case ContentPosition::kFlexEnd:
      NOTREACHED();
  }
  return is_fill_reverse ? adjusted_offset - free_space : adjusted_offset;
}

LayoutUnit CalculateSynthesizedBaselineShim(
    const GridItemData& grid_item,
    LayoutUnit block_size,
    GridTrackSizingDirection track_direction,
    LayoutUnit shared_baseline,
    LayoutUnit extra_margin) {
  if (shared_baseline == LayoutUnit::Min()) {
    return LayoutUnit();
  }
  return shared_baseline -
         GetSynthesizedLogicalBaseline(grid_item, block_size, track_direction) -
         extra_margin;
}

// Rebuilds inherited track collections and invalidates min/max caches for
// the given subgrid and all nested subgrids in its subtree.
template <typename LayoutAlgorithmType>
void RebuildNestedSubgridLayoutData(
    const SubgriddedItemData& subgridded_item_data,
    const GridSizingSubtree& sizing_subtree,
    const LayoutAlgorithmType& algorithm,
    SizingConstraint sizing_constraint) {
  const GridItemData& item = *subgridded_item_data;
  GridLayoutData& layout_data = sizing_subtree.LayoutData();

  // Rebuild inherited track collections for each subgridded axis.
  auto UpdateSubgridTrackCollectionForDirection =
      [&](GridTrackSizingDirection direction) {
        if (!layout_data.HasTrackCollection(direction) ||
            !layout_data.HasSubgriddedAxis(direction)) {
          return;
        }
        layout_data.SetTrackCollection(CreateSubgridTrackCollection(
            subgridded_item_data, item.node.Style(),
            algorithm.GetConstraintSpace(), algorithm.BorderScrollbarPadding(),
            algorithm.GetGridAvailableSize(), direction));
      };
  UpdateSubgridTrackCollectionForDirection(kForColumns);
  UpdateSubgridTrackCollectionForDirection(kForRows);

  // The subgrid's min/max sizes were cached during initial sizing against
  // stale inherited tracks. Invalidate the cache so the standalone axis
  // re-sizing recomputes them with the updated track collection.
  if (item.node.IsGrid()) {
    To<GridNode>(item.node).InvalidateSubgridMinMaxSizesCache();
  }

  // Continue recursing into deeper nested subgrids.
  ForEachSubgrid(
      sizing_subtree, algorithm,
      [&](const auto& nested_algorithm, const GridSizingSubtree& nested_subtree,
          const SubgriddedItemData& nested_subgrid_data) {
        RebuildNestedSubgridLayoutData(nested_subgrid_data, nested_subtree,
                                       nested_algorithm, sizing_constraint);
      });
}

// Returns true if any lane of `lane_span` has content that has to resume in a
// later fragmentainer.
bool HasBreakInsideInSpannedLanes(
    const GridSpan& lane_span,
    const Vector<bool>& has_inflow_child_break_inside_lane) {
  for (wtf_size_t lane_idx = lane_span.StartLine();
       lane_idx < lane_span.EndLine(); ++lane_idx) {
    if (has_inflow_child_break_inside_lane[lane_idx]) {
      return true;
    }
  }
  return false;
}

// Marks every lane of `lane_span` as having content that has to resume in a
// later fragmentainer, which defers the rest of the content of those lanes.
void MarkBreakInsideInSpannedLanes(
    const GridSpan& lane_span,
    Vector<bool>& has_inflow_child_break_inside_lane) {
  for (wtf_size_t lane_idx = lane_span.StartLine();
       lane_idx < lane_span.EndLine(); ++lane_idx) {
    has_inflow_child_break_inside_lane[lane_idx] = true;
  }
}

// Sets how far the unstarted items in every lane of `lane_span` are pushed down
// in the block direction. An item's lanes all take the same value because the
// items after it in each of those lanes follow that item.
void SetItemOffsetAdjustmentInSpannedLanes(const GridSpan& lane_span,
                                           LayoutUnit item_offset_adjustment,
                                           GridLanesDataVector& grid_lanes) {
  for (wtf_size_t lane_idx = lane_span.StartLine();
       lane_idx < lane_span.EndLine(); ++lane_idx) {
    grid_lanes[lane_idx].item_offset_adjustment = item_offset_adjustment;
  }
}

}  // namespace

LayoutUnit GridLanesLayoutAlgorithm::CalculateItemInlineContribution(
    const GridSizingSubtree& sizing_subtree,
    const SubgriddedItemData& subgridded_item,
    SizingConstraint sizing_constraint,
    const GridLayoutSubtree* opt_layout_subtree) {
  CHECK_NE(sizing_constraint, SizingConstraint::kLayout);
  // We need to compute the available space for the item if we are using it
  // to compute min/max content sizes.
  const ConstraintSpace space_for_measure = CreateConstraintSpaceForMeasure(
      subgridded_item,
      /*opt_fixed_inline_size=*/std::nullopt,
      /*make_grid_axis_definite=*/true,
      /*is_for_min_max_sizing=*/false, opt_layout_subtree);

  const auto& item_node = subgridded_item->node;
  auto MinMaxSizesFunc = [&](SizeType type) -> MinMaxSizesResult {
    // A grid subgrid can have a standalone column axis and needs its sizing
    // subtree to calculate min/max sizes. A grid-lanes subgrid instead
    // calculates its contribution using its inherited geometry.
    if (subgridded_item.IsSubgrid() && !item_node.IsGridLanes()) {
      if (sizing_subtree.LayoutData().IsSubgridWithStandaloneAxis(
              kForColumns)) {
        return To<GridNode>(item_node).ComputeSubgridMinMaxSizes(
            sizing_subtree, space_for_measure);
      }
      return MinMaxSizesResult();
    }
    return item_node.ComputeMinMaxSizes(
        item_node.Style().GetWritingMode(), type, space_for_measure,
        MinMaxSizesInput::UnconstrainedUntriaged());
  };

  const MinMaxSizes sizes = ComputeMinAndMaxContentContributionForSelf(
                                item_node, space_for_measure, MinMaxSizesFunc)
                                .sizes;
  return (sizing_constraint == SizingConstraint::kMinContent) ? sizes.min_size
                                                              : sizes.max_size;
}

GridLanesGapGeometryState GridLanesLayoutAlgorithm::ComputeGapGeometryState(
    LayoutUnit stacking_axis_gap,
    LayoutUnit effective_stacking_axis_size,
    LayoutUnit content_alignment_translation,
    bool is_fill_reverse) const {
  const bool is_for_columns =
      Style().GridLanesTrackSizingDirection() == kForColumns;
  const LayoutUnit border_scrollbar_padding_start =
      is_for_columns ? BorderScrollbarPadding().block_start
                     : BorderScrollbarPadding().inline_start;

  GridLanesGapGeometryState state{
      .stacking_gap = stacking_axis_gap,
      .border_scrollbar_padding_start = border_scrollbar_padding_start,
      .effective_stacking_size = effective_stacking_axis_size,
      .content_alignment_translation = content_alignment_translation,
      .is_fill_reverse = is_fill_reverse,
  };

  const auto& content_alignment =
      is_for_columns ? Style().AlignContent() : Style().JustifyContent();
  if (content_alignment == ComputedStyleInitialValues::InitialAlignContent()) {
    return state;
  }

  // Explicit content alignment limits gap decoration rule bounds to the aligned
  // content instead of including free space.
  auto& bounds = state.explicit_content_bounds.emplace();
  bounds.start = border_scrollbar_padding_start + content_alignment_translation;
  bounds.end = border_scrollbar_padding_start + content_alignment_translation +
               stacking_axis_size_;
  if (is_fill_reverse) {
    const LayoutUnit reverse_delta =
        effective_stacking_axis_size - stacking_axis_size_;
    bounds.start += reverse_delta;
    bounds.end += reverse_delta;
  }
  return state;
}

void GridLanesLayoutAlgorithm::PlaceGridLanesItems(
    GridItems& grid_items,
    const GridSizingSubtree* sizing_subtree,
    const GridLayoutSubtree* layout_subtree,
    GridLayoutData& layout_data,
    GridLanesRunningPositions& running_positions,
    LayoutUnit* out_total_intrinsic_block_size,
    std::optional<SizingConstraint> sizing_constraint,
    GridLanesDataVector* out_grid_lanes,
    GridLanesGapGeometryState* out_gap_geometry_state) {
  CHECK(out_total_intrinsic_block_size);
  // Fragmentation collection uses the graph as a break-token snapshot (and to
  // capture column gap placement); without fragmentation it is still used to
  // build gap decorations and support reading-flow.
  const bool is_fragmentation_collection =
      out_grid_lanes && InvolvedInBlockFragmentation(container_builder_);
  HeapVector<GridLanesPlacedItem> placed_items;
  if (!is_fragmentation_collection) {
    placed_items.ReserveInitialCapacity(grid_items.Size());
  }
  const auto& style = Style();
  const auto grid_axis_direction = style.GridLanesTrackSizingDirection();
  const bool is_for_columns = grid_axis_direction == kForColumns;
  if (out_gap_geometry_state) {
    CHECK(out_grid_lanes);
    CHECK(!is_fragmentation_collection || is_for_columns);
  }
  const auto& track_collection =
      is_for_columns ? layout_data.Columns() : layout_data.Rows();
  const LayoutUnit stacking_axis_gap =
      StackingAxisGap(style, grid_lanes_available_size_);

  if (out_grid_lanes) {
    CHECK(out_grid_lanes->empty());
    out_grid_lanes->resize(track_collection.EndLineOfImplicitGrid());
  }

  std::optional<StackingBaselineAccumulator> stacking_baseline_accumulator;
  std::optional<GridBaselineAccumulator> grid_baseline_accumulator;
  BaselineAccumulator* baseline_accumulator;
  if (is_for_columns) {
    stacking_baseline_accumulator.emplace(
        running_positions, grid_axis_direction, style.GetFontBaseline());
    baseline_accumulator = &stacking_baseline_accumulator.value();
  } else {
    grid_baseline_accumulator.emplace(style.GetFontBaseline());
    baseline_accumulator = &grid_baseline_accumulator.value();
  }
  CHECK(baseline_accumulator);

  // Run a final placement pass of all items. This is the second placement pass
  // if there are any items requiring baseline alignment, and the only
  // placement pass otherwise. Keep layout results pending until all alignment
  // is known, so the final fragment is propagated to the builder exactly once.
  RunGridLanesPlacementPhase(
      grid_items, sizing_subtree, layout_subtree, layout_data,
      sizing_constraint, stacking_axis_gap, PlacementPhase::kFinalPlacement,
      baseline_accumulator, running_positions, out_grid_lanes,
      is_fragmentation_collection ? nullptr : &placed_items);

  // Determine intrinsic size of the grid-lanes container. For the stacking
  // axis, remove the last gap that was added, since there is no item after it.
  stacking_axis_size_ =
      running_positions.GetStackingAxisSizeForSpan(
          GridSpan::TranslatedDefiniteGridSpan(
              /*start_line=*/0,
              /*end_line=*/track_collection.EndLineOfImplicitGrid())) -
      stacking_axis_gap;

  // For column grid-lanes, the block size is the stacking axis size. For row
  // grid-lanes, `out_total_intrinsic_block_size` is already set in
  // `ComputeGridLanesSizingTree` from the track collection.
  if (is_for_columns) {
    *out_total_intrinsic_block_size = stacking_axis_size_;
  }

  // To determine the size of the grid axis, add the size of the tracks.
  const LayoutUnit grid_axis_size = track_collection.CalculateSetSpanSize();
  const auto child_available_size = ChildAvailableSize();
  const LayoutUnit container_stacking_axis_available_size =
      is_for_columns ? child_available_size.block_size
                     : child_available_size.inline_size;
  const LayoutUnit effective_stacking_axis_size =
      container_stacking_axis_available_size != kIndefiniteSize
          ? container_stacking_axis_available_size
          : stacking_axis_size_;

  const auto& content_alignment =
      is_for_columns ? style.AlignContent() : style.JustifyContent();

  // At this stage for individual items, we only need to perform fill-reverse
  // for the case of columns with an indefinite stacking axis, which is in the
  // block direction. Every other case of fill-reverse will have been handled
  // earlier in `RunGridLanesPlacementPhase`.
  const bool is_fill_reverse = style.IsReverseGridLanesFillDirection();
  const bool is_deferred_fill_reverse =
      ShouldDeferFillReverse(style, is_for_columns, child_available_size);

  // Apply content alignment/justification. This is an additional offset
  // determined by the intrinsic inline or block size of the grid-lanes
  // container, so it must occur after that has been determined. This must also
  // occur after the container baselines have been calculated.
  // We track the translation applied so that `GapGeometryState` can use it to
  // compute the final bounds for gap decorations.
  LayoutUnit content_alignment_translation;
  if (content_alignment != ComputedStyleInitialValues::InitialAlignContent() ||
      is_deferred_fill_reverse) {
    const LayoutUnit intrinsic_inline_size =
        is_for_columns ? grid_axis_size : stacking_axis_size_;
    const LayoutUnit content_stacking_axis_size =
        is_for_columns ? *out_total_intrinsic_block_size
                       : intrinsic_inline_size;

    // For definite stacking axis, use the container's available size to
    // compute alignment. For indefinite stacking axis, use the intrinsic
    // stacking-axis size (alignment will have no free space unless the
    // resolved container size differs due to min-height/etc).
    const LayoutUnit align_content_offset = AlignContentOffset(
        content_stacking_axis_size, effective_stacking_axis_size,
        baseline_accumulator->FirstBaseline().value_or(LayoutUnit()),
        content_alignment, is_fill_reverse);
    content_alignment_translation = align_content_offset;

    const LayoutUnit border_scrollbar_padding_start =
        is_for_columns ? BorderScrollbarPadding().block_start
                       : BorderScrollbarPadding().inline_start;
    if (is_fragmentation_collection) {
      // When `out_grid_lanes` is provided, this is the pre-fragmentation
      // collection pass that computes stitched-container placement without
      // adding child results to the builder. Persist the final offset
      // adjustment so it is applied during each item's per-fragment layout.
      const LayoutUnit offset_adjustment =
          align_content_offset + (is_deferred_fill_reverse
                                      ? effective_stacking_axis_size
                                      : LayoutUnit());
      AdjustGridLanesItemPlacementOffsets(offset_adjustment,
                                          /*is_block_direction=*/is_for_columns,
                                          *out_grid_lanes);
    } else {
      for (GridLanesPlacedItem& placed_item : placed_items) {
        LayoutUnit& item_offset = is_for_columns
                                      ? placed_item.offset.block_offset
                                      : placed_item.offset.inline_offset;
        if (is_deferred_fill_reverse) {
          const LogicalBoxFragment fragment(
              container_builder_.GetWritingDirection(),
              To<PhysicalBoxFragment>(
                  placed_item.result->GetPhysicalFragment()));
          const LayoutUnit item_size =
              is_for_columns ? fragment.BlockSize() : fragment.InlineSize();
          const LayoutUnit margin_start =
              is_for_columns ? placed_item.margins.block_start
                             : placed_item.margins.inline_start;
          const LayoutUnit margin_end = is_for_columns
                                            ? placed_item.margins.block_end
                                            : placed_item.margins.inline_end;
          item_offset = CalculateReverseChildOffset(
              item_offset, item_size, effective_stacking_axis_size,
              border_scrollbar_padding_start, margin_start, margin_end);
        }
        item_offset += align_content_offset;
      }
    }
  }

  if (out_gap_geometry_state) {
    *out_gap_geometry_state =
        ComputeGapGeometryState(stacking_axis_gap, effective_stacking_axis_size,
                                content_alignment_translation, is_fill_reverse);
  }

  // Placement is complete, so finalize track openings and apply stacking-axis
  // alignment.
  if (running_positions.IsStackingAxisAlignmentSet()) {
    running_positions.FinalizeTrackOpenings(effective_stacking_axis_size,
                                            stacking_axis_gap);
    ApplyStackingAxisAlignment(
        running_positions, out_grid_lanes,
        is_fragmentation_collection ? nullptr : &placed_items);
  }

  if (!is_fragmentation_collection) {
    for (const GridLanesPlacedItem& placed_item : placed_items) {
      container_builder_.AddResult(*placed_item.result, placed_item.offset,
                                   placed_item.margins);
    }

    const LayoutUnit baseline_offset =
        is_for_columns ? content_alignment_translation : LayoutUnit();
    if (auto first_baseline = baseline_accumulator->FirstBaseline()) {
      container_builder_.SetFirstBaseline(*first_baseline + baseline_offset);
    }
    if (auto last_baseline = baseline_accumulator->LastBaseline()) {
      container_builder_.SetLastBaseline(*last_baseline + baseline_offset);
    }
  }

  const bool has_visual_reading_flow =
      style.ReadingFlow() == EReadingFlow::kGridLanesTrack ||
      style.ReadingFlow() == EReadingFlow::kGridLanesFlow;

  // Gap-decoration data requires processing items in stacking order to ensure
  // proper decoration assignment, and column fragmentation requires processing
  // items in the correct order in the block (stacking) axis. If the stacking
  // order is reversed with 'fill-reverse', reverse the stored item order in
  // `out_grid_lanes`, as well. Visual reading-flow also needs reversed
  // lane data for preorder traversal.
  if (out_grid_lanes && is_fill_reverse &&
      (out_gap_geometry_state ||
       (is_fragmentation_collection && is_for_columns) ||
       has_visual_reading_flow)) {
    ReverseGridLanesItemOrder(*out_grid_lanes);
  }
}

LayoutUnit GridLanesLayoutAlgorithm::OffsetInStitchedContainer() const {
  if (!IsBreakInside(GetBreakToken())) {
    return LayoutUnit();
  }
  LayoutUnit offset_in_stitched_container =
      GetBreakToken()->ConsumedBlockSize();
  if (Style().BoxDecorationBreak() == EBoxDecorationBreak::kClone &&
      offset_in_stitched_container != LayoutUnit::Max()) {
    // Subtract cloned box decorations from preceding fragments (except the
    // initial block-start decoration of the first fragment) so stitched
    // coordinates match unfragmented item offsets.
    int preceding_fragment_count = GetBreakToken()->SequenceNumber() + 1;
    offset_in_stitched_container -=
        preceding_fragment_count * BorderScrollbarPadding().BlockSum() -
        BorderScrollbarPadding().block_start;
  }
  return offset_in_stitched_container;
}

namespace {

const GridLayoutSubtree* UpdateRowSubgridLayoutSubtreeForFragmentation(
    const GridItemData& item,
    const GridLanesDataVector& grid_lanes,
    const GridLayoutSubtree& subgrid_subtree) {
  const GridTrackSizingDirection inherited_direction =
      item.RelativeDirectionInSubgrid(kForRows);
  const GridLayoutData* layout_data = subgrid_subtree.LayoutData();
  if (!layout_data->HasSubgriddedAxis(inherited_direction)) {
    return &subgrid_subtree;
  }

  const GridSpan& span = item.Span(kForRows);
  const LayoutUnit start_offset =
      grid_lanes[span.StartLine()].item_offset_adjustment;
  // Subgrid track offsets are relative to the subgrid's start line. A uniform
  // shift from earlier rows expanding leaves internal track geometry unchanged;
  // we only need to clone and update the subtree if a row within this subgrid's
  // span grew or shifted relative to `start_offset`.
  bool needs_update = false;
  for (wtf_size_t row = span.StartLine(); row < span.EndLine(); ++row) {
    if (grid_lanes[row].row_block_size_adjustment != LayoutUnit() ||
        grid_lanes[row].item_offset_adjustment != start_offset) {
      needs_update = true;
      break;
    }
  }
  if (!needs_update) {
    return &subgrid_subtree;
  }

  auto* updated_data = MakeGarbageCollected<GridLayoutData>(*layout_data);
  auto* inherited_tracks = MakeGarbageCollected<GridLayoutTrackCollection>(
      inherited_direction == kForColumns ? updated_data->Columns()
                                         : updated_data->Rows());
  updated_data->SetTrackCollection(inherited_tracks);
  const wtf_size_t set_count = inherited_tracks->GetSetCount();
  wtf_size_t parent_row = span.StartLine();
  for (wtf_size_t set_index = 0; set_index < set_count; ++set_index) {
    if (parent_row < span.EndLine()) {
      const LayoutUnit delta =
          grid_lanes[parent_row].item_offset_adjustment - start_offset;
      inherited_tracks->AdjustSingleSetOffset(set_index, delta);
    }
    parent_row += inherited_tracks->GetSetTrackCount(set_index);
  }
  const GridLaneData& last_row_state = grid_lanes[span.EndLine() - 1];
  const LayoutUnit end_delta = last_row_state.item_offset_adjustment +
                               last_row_state.row_block_size_adjustment -
                               start_offset;
  inherited_tracks->AdjustSingleSetOffset(set_count, end_delta);
  return subgrid_subtree.CopyWithUpdatedRoot(updated_data);
}

}  // namespace

GridLanesFragmentationItem GridLanesLayoutAlgorithm::LayoutItemForFragmentation(
    const GridLanesItemData& grid_lanes_item,
    const BlockBreakToken* item_break_token,
    wtf_size_t grid_lane_idx,
    LogicalOffset item_offset,
    const EarlyBreak* item_early_break,
    const GridLanesDataVector& grid_lanes,
    const GridLayoutSubtree& layout_subtree,
    Vector<EBreakBetween>& row_break_between) {
  const bool is_columns =
      Style().GridLanesTrackSizingDirection() == kForColumns;
  GridLayoutData& layout_data = *layout_subtree.LayoutData();
  const auto container_writing_mode = GetConstraintSpace().GetWritingMode();
  const LayoutUnit offset_in_stitched_container = OffsetInStitchedContainer();
  const LayoutUnit stitched_offset = StitchedBlockOffset();

  GridLanesFragmentationItem item_fragment(&grid_lanes_item, item_break_token,
                                           grid_lane_idx);
  const GridItemData& item = *grid_lanes_item.item;
  LogicalRect containing_grid_area;
  LayoutUnit area_expansion;
  LayoutUnit unavailable_block_size;
  if (!is_columns) {
    const GridSpan& span = item.Span(kForRows);
    const GridLaneData& start_state = grid_lanes[span.StartLine()];
    const GridLaneData& end_state = grid_lanes[span.EndLine() - 1];
    area_expansion = end_state.item_offset_adjustment +
                     end_state.row_block_size_adjustment -
                     start_state.item_offset_adjustment;
    item_offset = grid_lanes_item.PlacementData().offset;
    item_offset.block_offset +=
        start_state.item_offset_adjustment - stitched_offset;
    // A negative unavailable size adds growth across the item's row span.
    unavailable_block_size = -area_expansion;
    if (IsBreakInside(item_break_token)) {
      // Parallel monolithic overflow may advance the container farther than
      // this child. Exclude that consumed overflow from its remaining size.
      unavailable_block_size +=
          offset_in_stitched_container -
          (grid_lanes_item.PlacementData().offset.block_offset +
           start_state.item_offset_adjustment +
           item_break_token->ConsumedBlockSize());
      item_offset.block_offset = BorderScrollbarPadding().block_start;
    }
  }

  item_fragment.min_block_size_should_encompass_intrinsic_size =
      MinBlockSizeShouldEncompassIntrinsicSize(
          item, Style(),
          grid_lanes_item.PlacementData()
              .has_descendant_that_depends_on_percentage_block_size,
          is_columns ? nullptr : &layout_data.Rows());
  LogicalSize fixed_available_size = kIndefiniteLogicalSize;
  if (const auto stretch_size = grid_lanes_item.StretchSizeInStackingAxis()) {
    (is_columns ? fixed_available_size.block_size
                : fixed_available_size.inline_size) = *stretch_size;
  }
  const GridLayoutSubtree* child_subgrid_subtree =
      grid_lanes_item.grid_lanes_placement_data->subgrid_layout_subtree.Get();
  if (!is_columns && child_subgrid_subtree) {
    child_subgrid_subtree = UpdateRowSubgridLayoutSubtreeForFragmentation(
        item, grid_lanes, *child_subgrid_subtree);
  }
  item_fragment.offset = item_offset;
  const ConstraintSpace child_space = CreateConstraintSpaceForLayout(
      SubgriddedItemData(item, &layout_data, container_writing_mode),
      child_subgrid_subtree, &containing_grid_area, unavailable_block_size,
      item_fragment.min_block_size_should_encompass_intrinsic_size,
      item_offset.block_offset,
      /*opt_fixed_inline_size=*/std::nullopt, fixed_available_size);
  if (!is_columns) {
    containing_grid_area.size.block_size += area_expansion;
    containing_grid_area.offset.block_offset +=
        grid_lanes[item.Span(kForRows).StartLine()].item_offset_adjustment -
        stitched_offset;
  }
  item_fragment.area = containing_grid_area;
  // A line-type early break identifies a row, not a line in a child.
  if (item_early_break && item_early_break->Type() != EarlyBreak::kBlock) {
    CHECK(!is_columns);
    item_early_break = nullptr;
  }
  item_fragment.result = item.node.Layout(
      child_space,
      ::blink::GetFragmentationLayoutInputForChild(
          item.node, item_break_token, item_early_break, container_builder_));
  CHECK_EQ(item_fragment.result->Status(), LayoutResult::kSuccess);
  if (!is_columns) {
    const GridSpan& span = item.Span(kForRows);
    row_break_between[span.StartLine()] = JoinFragmentainerBreakValues(
        row_break_between[span.StartLine()],
        JoinFragmentainerBreakValues(
            item.node.Style().BreakBefore(),
            item_fragment.result->InitialBreakBefore()));
    row_break_between[span.EndLine()] = JoinFragmentainerBreakValues(
        row_break_between[span.EndLine()],
        JoinFragmentainerBreakValues(item.node.Style().BreakAfter(),
                                     item_fragment.result->FinalBreakAfter()));
  }
  return item_fragment;
}

LayoutResult::EStatus
GridLanesLayoutAlgorithm::PlaceGridLanesItemsForFragmentation(
    GridLanesDataVector& grid_lanes,
    const GridLayoutSubtree& layout_subtree,
    LayoutUnit stitched_offset,
    wtf_size_t* first_eligible_row_idx,
    LayoutUnit* total_intrinsic_block_size,
    HeapVector<GridLanesCommittedGapItem>* gap_items) {
  DCHECK(InvolvedInBlockFragmentation(container_builder_));
  CHECK(total_intrinsic_block_size);

  intrinsic_block_size_ = BorderScrollbarPadding().block_start;
  const auto grid_axis_direction = Style().GridLanesTrackSizingDirection();
  const bool is_columns = grid_axis_direction == kForColumns;
  const auto& space = GetConstraintSpace();
  const LayoutUnit fragmentainer_space = FragmentainerSpaceLeftForChildren();

  // Densely packed items are stored as children of the item below their
  // opening. They normally precede that parent in stacking order, so use
  // postorder. Fill-reverse column storage is recursively reversed before this
  // point, so preorder preserves its reversed block order. Row fill-reverse
  // affects the inline axis and does not reverse fragmentation order.
  GridLanesItemIterator item_iterator(
      grid_lanes, GetBreakToken(),
      is_columns && Style().IsReverseGridLanesFillDirection()
          ? GridLanesItemIterator::kPreorder
          : GridLanesItemIterator::kPostorder,
      GridLanesItemIterator::kFragmentation, is_columns);
  Vector<bool> has_inflow_child_break_inside_lane(grid_lanes.size(), false);
  Vector<bool> has_processed_item_in_lane(grid_lanes.size(), false);
  // Break info for each column in this fragment. Only tracked for column
  // grid-lanes containers.
  HeapVector<ColumnBreakInfo> column_break_info;
  bool needs_earlier_break = false;
  if (is_columns) {
    // `column_intrinsic_block_size` starts at `LayoutUnit::Min()` so that a
    // column with nothing laid out in this fragment yet never pushes a spanner
    // down.
    column_break_info = HeapVector<ColumnBreakInfo>(
        grid_lanes.size(), ColumnBreakInfo(LayoutUnit::Min()));
    column_early_breaks_.resize(grid_lanes.size());
  }

  const LayoutUnit stacking_axis_gap =
      StackingAxisGap(Style(), grid_lanes_available_size_);

  const LayoutUnit previously_consumed_block_size =
      IsBreakInside(GetBreakToken()) ? GetBreakToken()->ConsumedBlockSize()
                                     : LayoutUnit();

  // Track per-lane first and last baselines in this fragment for column
  // grid-lanes, matching `StackingBaselineAccumulator` (min of first
  // baselines, max of last baselines across lanes).
  using TrackBaseline = GridLanesRunningPositions::TrackBaseline;
  Vector<std::optional<TrackBaseline>> lane_first_baselines(
      is_columns ? grid_lanes.size() : 0);
  Vector<std::optional<TrackBaseline>> lane_last_baselines(
      is_columns ? grid_lanes.size() : 0);

  const auto container_writing_direction =
      GetConstraintSpace().GetWritingDirection();

  HeapVector<GridLanesFragmentationItem> row_items;
  Vector<EBreakBetween> row_break_between(
      is_columns ? 0 : grid_lanes.size() + 1, EBreakBetween::kAuto);

  for (auto entry = item_iterator.NextEntry(); !entry.IsNull();
       entry = item_iterator.NextEntry()) {
    if (entry.token && entry.token->InputNode().IsOutOfFlowPositioned()) {
      // Resumed OOFs are found directly under the grid-lanes container, but
      // they are obviously not grid-lanes items. Make sure that OOFs get
      // handled in the out-of-flow pass that takes place after in-flow layout.
      container_builder_.AddOutOfFlowChildCandidate(
          entry.token->InputNode(), LogicalStaticPosition(), entry.token);
      continue;
    }

    const GridLanesItemData* grid_lanes_item = entry.grid_lanes_item;
    CHECK(grid_lanes_item);
    const wtf_size_t grid_lane_idx = entry.grid_lane_idx;

    CHECK_LT(grid_lane_idx, grid_lanes.size());

    GridItemData& item = *grid_lanes_item->item;
    const BlockBreakToken* item_break_token = entry.token;

    // Every lane entry of a spanner shares the same item, so per-lane
    // fragmentation state is applied across the item's complete span, while the
    // item itself is laid out once.
    const GridSpan& lane_span = item.Span(grid_axis_direction);

    // A child break in a parallel flow doesn't affect whether we should
    // break here or not. But if the break happened in the same flow, we'll now
    // just finish layout of the fragment. No more siblings should be processed.
    if (is_columns && HasBreakInsideInSpannedLanes(
                          lane_span, has_inflow_child_break_inside_lane)) {
      // A lane this item spans has content that resumes in a later
      // fragmentainer, so this item has to wait for it. Everything after this
      // item in the lanes it spans has to wait, too.
      container_builder_.AddBreakBeforeChild(item.node, std::nullopt,
                                             /*is_forced_break=*/false);
      MarkBreakInsideInSpannedLanes(lane_span,
                                    has_inflow_child_break_inside_lane);
      continue;
    }

    GridLanesItemPlacementData& grid_lanes_placement_data =
        *grid_lanes_item->grid_lanes_placement_data;
    // Only forced tokens guarantee that a break has already been honored.
    // Unforced break-before tokens may only defer an item.
    const bool is_resuming_forced_break =
        item_break_token && item_break_token->IsForcedBreak();
    LogicalOffset item_offset;
    if (is_columns) {
      item_offset = grid_lanes_item->PlacementData().offset;
      if (IsBreakInside(item_break_token)) {
        item_offset.block_offset = BorderScrollbarPadding().block_start;
      } else if (IsBreakInside(GetBreakToken())) {
        // Convert block offsets from stitched-container coordinates to offsets
        // relative to the current fragment.
        item_offset.block_offset -= stitched_offset;

        if (lane_span.SpanSize() > 1) {
          const LayoutUnit spanner_block_start =
              item_offset.block_offset -
              grid_lanes_placement_data.margin_block_start;

          // A spanner was placed below the items above it in every lane it
          // spans, but those items may have expanded since. Push the spanner
          // down by however far they now reach past its original margin-box
          // start, minus the gap. A lane that ended above the spanner absorbs
          // its expansion in that space.
          //
          // Lanes with no content in this fragment never push the spanner.
          //
          // TODO(almaher): Once gap suppression is implemented, test that case
          // with spanners to ensure expansion works across fragmentainer
          // boundaries as appropriate in such cases.
          LayoutUnit spanner_offset_adjustment =
              item_break_token && item_break_token->IsBreakBefore()
                  ? (BorderScrollbarPadding().block_start -
                     item_offset.block_offset)
                        .ClampNegativeToZero()
                  : LayoutUnit();
          for (wtf_size_t lane_idx = lane_span.StartLine();
               lane_idx < lane_span.EndLine(); ++lane_idx) {
            spanner_offset_adjustment = std::max(
                spanner_offset_adjustment,
                column_break_info[lane_idx].column_intrinsic_block_size +
                    stacking_axis_gap - spanner_block_start);
          }
          SetItemOffsetAdjustmentInSpannedLanes(
              lane_span, spanner_offset_adjustment, grid_lanes);
        }

        item_offset.block_offset +=
            grid_lanes[grid_lane_idx].item_offset_adjustment;
      }
      if (is_resuming_forced_break) {
        // Forced breaks preserve the item's start margin in the next fragment.
        const LayoutUnit block_start =
            BorderScrollbarPadding().block_start +
            grid_lanes_placement_data.margin_block_start;
        SetItemOffsetAdjustmentInSpannedLanes(
            lane_span,
            grid_lanes[grid_lane_idx].item_offset_adjustment + block_start -
                item_offset.block_offset,
            grid_lanes);
        item_offset.block_offset = block_start;
      }
    }

    const LayoutUnit item_offset_adjustment =
        is_columns ? grid_lanes[grid_lane_idx].item_offset_adjustment
                   : LayoutUnit();

    const EarlyBreak* item_early_break = early_break_;
    if (is_columns && additional_early_breaks_) {
      item_early_break = (*additional_early_breaks_)[grid_lane_idx];
      // A breakpoint before or inside a spanner may have been discovered
      // while processing a different lane.
      for (const EarlyBreak* breakpoint : *additional_early_breaks_) {
        if (breakpoint && breakpoint->GetBlockNode() == item.node) {
          item_early_break = breakpoint;
          break;
        }
      }
    }

    auto BreakBeforeItem = [&]() {
      MarkBreakInsideInSpannedLanes(lane_span,
                                    has_inflow_child_break_inside_lane);
      if (fragmentainer_space != kIndefiniteSize) {
        const LayoutUnit adjustment = item_offset_adjustment +
                                      fragmentainer_space -
                                      item_offset.block_offset;
        SetItemOffsetAdjustmentInSpannedLanes(lane_span, adjustment,
                                              grid_lanes);
        intrinsic_block_size_ =
            std::max(intrinsic_block_size_, fragmentainer_space);
      }
    };

    if (is_columns && item_early_break &&
        IsEarlyBreakTarget(*item_early_break, container_builder_, item.node)) {
      container_builder_.AddBreakBeforeChild(item.node, kBreakAppealPerfect,
                                             /*is_forced_break=*/false);
      BreakBeforeItem();
      continue;
    }

    const auto item_fragment = LayoutItemForFragmentation(
        *grid_lanes_item, item_break_token, grid_lane_idx, item_offset,
        item_early_break, grid_lanes, layout_subtree, row_break_between);
    const LayoutResult* layout_result = item_fragment.result.Get();
    if (!is_columns) {
      // A row's parallel items must all be measured before choosing its break.
      row_items.push_back(item_fragment);
      continue;
    }

    if (space.HasBlockFragmentation()) {
      // Before a spanner we may break in any of its lanes. After it, all lanes
      // share the breakpoint found before or inside the spanner.
      ColumnBreakInfo break_info = column_break_info[grid_lane_idx];
      for (wtf_size_t lane = lane_span.StartLine(); lane < lane_span.EndLine();
           ++lane) {
        const auto& lane_info = column_break_info[lane];
        if (lane_info.early_break &&
            (!break_info.early_break ||
             lane_info.early_break->GetBreakAppeal() >
                 break_info.early_break->GetBreakAppeal())) {
          break_info.early_break = lane_info.early_break;
        }
        break_info.break_after = JoinFragmentainerBreakValues(
            break_info.break_after, lane_info.break_after);
      }
      container_builder_.SetPreviousBreakAfter(break_info.break_after);
      if (!item_early_break) {
        bool has_container_separation =
            !IsBreakInside(item_break_token) &&
            item_offset.block_offset > BorderScrollbarPadding().block_start;
        for (wtf_size_t lane_idx = lane_span.StartLine();
             !has_container_separation && lane_idx < lane_span.EndLine();
             ++lane_idx) {
          has_container_separation = has_processed_item_in_lane[lane_idx];
        }
        const BreakStatus status = ::blink::BreakBeforeChildIfNeeded(
            item.node, *layout_result,
            FragmentainerOffsetForChildren() + item_offset.block_offset,
            FragmentainerCapacityForChildren(),
            has_container_separation && !is_resuming_forced_break,
            &container_builder_, /*is_row_item=*/false, &break_info);
        if (status == BreakStatus::kNeedsEarlierBreak) {
          CHECK(break_info.early_break);
          needs_earlier_break = true;
          for (wtf_size_t lane = lane_span.StartLine();
               lane < lane_span.EndLine(); ++lane) {
            column_early_breaks_[lane] = break_info.early_break;
          }
          MarkBreakInsideInSpannedLanes(lane_span,
                                        has_inflow_child_break_inside_lane);
          continue;
        }
        if (status == BreakStatus::kBrokeBefore) {
          BreakBeforeItem();
          continue;
        }
      }
      for (wtf_size_t lane = lane_span.StartLine(); lane < lane_span.EndLine();
           ++lane) {
        column_break_info[lane].early_break = break_info.early_break;
      }
    }

    const auto& physical_fragment =
        To<PhysicalBoxFragment>(layout_result->GetPhysicalFragment());
    const LogicalBoxFragment fragment(container_writing_direction,
                                      physical_fragment);

    const bool is_at_block_end =
        !physical_fragment.GetBreakToken() ||
        physical_fragment.GetBreakToken()->IsAtBlockEnd();
    const bool is_overflow_only =
        item_break_token && item_break_token->IsAtBlockEnd();
    const LayoutUnit box_block_end =
        item_offset.block_offset + fragment.BlockSize();
    LayoutUnit item_block_end = box_block_end;
    if (is_at_block_end) {
      // Add the margin only when reaching the block-end for the first time.
      // Overflow may keep fragmenting after the item's own box has finished.
      if (!is_overflow_only) {
        item_block_end += grid_lanes_placement_data.margin_block_end;
      }
    } else {
      // A spanner occupies every lane it spans, so its break defers the rest of
      // the content in all of them.
      MarkBreakInsideInSpannedLanes(lane_span,
                                    has_inflow_child_break_inside_lane);
    }

    // Cloned box decorations grow the border-box size of a stretched item
    // across fragments. Grow the persisted stretch size so subsequent fragments
    // keep the right fixed block size.
    if (!is_at_block_end &&
        item.node.Style().BoxDecorationBreak() == EBoxDecorationBreak::kClone &&
        grid_lanes_placement_data.stretch_size_in_stacking_axis) {
      *grid_lanes_placement_data.stretch_size_in_stacking_axis +=
          fragment.BoxDecorations().BlockSum();
    }

    // Record the expansion when the item first reaches its block end, rather
    // than waiting until it has no break token, like flex does. If its
    // content overflows into the next fragmentainer, later items in its lanes
    // are still laid out in this one, so they need the expansion now to
    // avoid overlapping the item. An item resuming at its block end was
    // already accounted for in an earlier fragment.
    if (is_at_block_end && !is_overflow_only) {
      const LayoutUnit consumed_block_size =
          item_break_token ? item_break_token->ConsumedBlockSize()
                           : LayoutUnit();
      const LayoutUnit expansion = consumed_block_size + fragment.BlockSize() -
                                   grid_lanes_placement_data.total_block_size;
      if (expansion > LayoutUnit()) {
        SetItemOffsetAdjustmentInSpannedLanes(
            lane_span,
            grid_lanes[grid_lane_idx].item_offset_adjustment + expansion,
            grid_lanes);
      }
    }
    intrinsic_block_size_ = std::max(item_block_end, intrinsic_block_size_);

    const auto font_baseline = Style().GetFontBaseline();
    std::optional<TrackBaseline> first_baseline;
    const TrackBaseline last_baseline =
        TrackBaselineResolver::Compute(fragment, item_offset.block_offset,
                                       font_baseline, fragment.LastBaseline());

    // Select first and last items even when they have no natural baseline.
    for (wtf_size_t lane_idx = lane_span.StartLine();
         lane_idx < lane_span.EndLine(); ++lane_idx) {
      ColumnBreakInfo& current_column_break_info = column_break_info[lane_idx];
      current_column_break_info.column_intrinsic_block_size =
          std::max(item_block_end,
                   current_column_break_info.column_intrinsic_block_size);
      has_processed_item_in_lane[lane_idx] = true;
      if (!lane_first_baselines[lane_idx]) {
        if (!first_baseline) {
          first_baseline = TrackBaselineResolver::Compute(
              fragment, item_offset.block_offset, font_baseline,
              fragment.FirstBaseline());
        }
        lane_first_baselines[lane_idx] = first_baseline;
      }
      lane_last_baselines[lane_idx] = last_baseline;
    }

    container_builder_.AddResult(
        *layout_result, item_offset,
        grid_lanes_placement_data.placement_data.margins);
    if (gap_items) {
      // Keep one record per added child so indices match the builder, even for
      // overflow-only fragments skipped during gap construction.
      gap_items->push_back(GridLanesCommittedGapItem{
          .item = grid_lanes_item,
          .border_box_block_start = item_offset.block_offset,
          .border_box_block_end = box_block_end,
          .has_box_start = !IsBreakInside(item_break_token),
          .has_box_end = is_at_block_end,
          .is_overflow_only = is_overflow_only});
      CHECK_EQ(gap_items->size(), container_builder_.Children().size());
    }

    for (wtf_size_t lane = lane_span.StartLine(); lane < lane_span.EndLine();
         ++lane) {
      column_break_info[lane].break_after =
          container_builder_.PreviousBreakAfter();
    }

    if (entry.is_last_item_in_lane) {
      if (!has_inflow_child_break_inside_lane[grid_lane_idx]) {
        grid_lanes[grid_lane_idx].has_unfinished_items = false;
      }

      // TODO(almaher): Additional tracking needed for offset adjustments and
      // for container separation tracking.
    }
  }

  if (needs_earlier_break) {
    for (const EarlyBreak* breakpoint : column_early_breaks_) {
      if (breakpoint) {
        container_builder_.SetEarlyBreak(breakpoint);
        return LayoutResult::kNeedsEarlierBreak;
      }
    }
    NOTREACHED();
  }

  if (is_columns) {
    // TODO(kschmi): Relayout for items stretched in the stacking axis if
    // needed.
    if (!container_builder_.HasInflowChildBreakInside() &&
        !item_iterator.NextEntry().grid_lanes_item) {
      container_builder_.SetHasSeenAllChildren();
    }
    // Propagate break-after values across all lanes that processed items.
    EBreakBetween final_break_after = EBreakBetween::kAuto;
    for (wtf_size_t lane = 0; lane < grid_lanes.size(); ++lane) {
      if (has_processed_item_in_lane[lane]) {
        final_break_after = JoinFragmentainerBreakValues(
            final_break_after, column_break_info[lane].break_after);
      }
    }
    container_builder_.SetPreviousBreakAfter(final_break_after);

    // Export the minimum first and maximum last natural item baselines.
    // Use synthesized baselines only when none of the selected items has a
    // natural baseline.
    using BaselineType = TrackBaselineResolver::BaselineType;
    TrackBaselineResolver first_resolver(BaselineType::kFirst);
    TrackBaselineResolver last_resolver(BaselineType::kLast);

    for (wtf_size_t lane = 0; lane < grid_lanes.size(); ++lane) {
      first_resolver.Accumulate(lane_first_baselines[lane]);
      last_resolver.Accumulate(lane_last_baselines[lane]);
    }

    if (auto baseline = first_resolver.Baseline()) {
      container_builder_.SetFirstBaseline(*baseline);
    }
    if (auto baseline = last_resolver.Baseline()) {
      container_builder_.SetLastBaseline(*baseline);
    }
    *total_intrinsic_block_size =
        std::max(*total_intrinsic_block_size,
                 intrinsic_block_size_ + previously_consumed_block_size +
                     BorderScrollbarPadding().block_end);
    return LayoutResult::kSuccess;
  }

  return FinishRowFragmentation(row_items, row_break_between, grid_lanes,
                                first_eligible_row_idx,
                                total_intrinsic_block_size);
}

LayoutUnit GridLanesLayoutAlgorithm::CalculateRowExpansion(
    base::span<const GridLanesFragmentationItem> row_items,
    LayoutUnit fragmentainer_space) const {
  const auto container_writing_direction =
      GetConstraintSpace().GetWritingDirection();
  LayoutUnit row_expansion;
  for (const GridLanesFragmentationItem& entry : row_items) {
    const LayoutUnit area_block_end = entry.area.BlockEndOffset();
    if (!entry.min_block_size_should_encompass_intrinsic_size ||
        entry.area.offset.block_offset >= fragmentainer_space ||
        area_block_end > fragmentainer_space ||
        (entry.token && entry.token->IsAtBlockEnd())) {
      continue;
    }
    const auto& physical_fragment =
        To<PhysicalBoxFragment>(entry.result->GetPhysicalFragment());
    const auto* token = physical_fragment.GetBreakToken();
    const LogicalBoxFragment fragment(container_writing_direction,
                                      physical_fragment);
    const LayoutUnit item_block_end =
        entry.offset.block_offset + fragment.BlockSize() +
        entry.data->grid_lanes_placement_data->margin_block_end;
    const LayoutUnit item_expansion = CalculateRowExpansionForFragmentation(
        fragmentainer_space, area_block_end, item_block_end,
        token && !token->IsAtBlockEnd());
    row_expansion = std::max(row_expansion, item_expansion);
  }
  return row_expansion;
}

GridLanesLayoutAlgorithm::RowFragmentationDecision
GridLanesLayoutAlgorithm::EvaluateRowsForFragmentation(
    const HeapVector<GridLanesFragmentationItem>& row_items,
    const Vector<EBreakBetween>& row_break_between,
    wtf_size_t first_eligible_row_idx) {
  const auto& space = GetConstraintSpace();
  // Clipped overflow may resume with fragmentation disabled. Commit its
  // remaining items without selecting any more row breaks.
  if (!space.HasBlockFragmentation()) {
    return {};
  }
  const LayoutUnit fragmentainer_space = FragmentainerSpaceLeftForChildren();
  ColumnBreakInfo break_info;
  for (wtf_size_t begin = 0; begin < row_items.size();) {
    const wtf_size_t row_idx = row_items[begin].lane_idx;
    // Group parallel items in this row so they share a break decision.
    const wtf_size_t end = FindRowGroupEnd(row_items, begin);
    const auto items_in_row = base::span(row_items).subspan(begin, end - begin);
    // If any parallel item is continuing, the row has already started.
    const bool is_resumed_row = std::ranges::any_of(
        items_in_row,
        [](const auto& entry) { return IsBreakInside(entry.token); });
    const LayoutUnit row_offset = row_items[begin].area.offset.block_offset;
    const bool has_separation =
        !is_resumed_row && row_offset > BorderScrollbarPadding().block_start;
    // Use the row's track position, since negative margins may place its
    // items inside this fragment.
    const bool is_row_outside_fragment =
        !is_resumed_row && fragmentainer_space != kIndefiniteSize &&
        row_offset >= fragmentainer_space;
    // Alignment may put an item below its row start. Moving that row to
    // another fragment cannot help once the row is at the fragment start.
    const bool must_keep_row_for_progress =
        !has_separation &&
        FragmentainerOffsetForChildren() + row_offset <= LayoutUnit();
    const EBreakBetween break_between = row_break_between[row_idx];
    if (early_break_ && early_break_->Type() == EarlyBreak::kLine &&
        static_cast<wtf_size_t>(early_break_->LineNumber()) == row_idx) {
      return {.breakpoint = Breakpoint(row_idx, row_offset,
                                       /*is_forced_break=*/false)};
    }
    if (has_separation && IsForcedBreakValue(space, break_between)) {
      container_builder_.SetHasForcedBreak();
      return {.breakpoint = Breakpoint(row_idx, row_offset,
                                       /*is_forced_break=*/true)};
    }

    // Check this row's parallel items against the same break appeal. The
    // outer loop advances begin to end, so the per-row scans are linear
    // overall.
    container_builder_.SetPreviousBreakAfter(break_between);
    const BreakAppeal appeal = CalculateBreakAppealBefore(
        space, LayoutResult::kSuccess, break_between, has_separation,
        /*breakable_at_start_of_container=*/false);
    if (!early_break_) {
      for (const GridLanesFragmentationItem& entry : items_in_row) {
        const LayoutUnit fragmentainer_offset =
            FragmentainerOffsetForChildren() + entry.offset.block_offset;
        // Let MovePastBreakpoint record fragmentation bookkeeping even when
        // this row must stay to make progress.
        if ((!is_row_outside_fragment &&
             ::blink::MovePastBreakpoint(space, entry.data->item->node,
                                         *entry.result, fragmentainer_offset,
                                         FragmentainerCapacityForChildren(),
                                         appeal, &container_builder_,
                                         /*is_row_item=*/true, &break_info)) ||
            must_keep_row_for_progress) {
          continue;
        }
        PropagateSpaceShortage(entry.result, fragmentainer_offset,
                               FragmentainerCapacityForChildren(),
                               &container_builder_);
        if (break_info.early_break &&
            break_info.early_break->GetBreakAppeal() > appeal) {
          return {.early_break = break_info.early_break};
        }
        return {.breakpoint = Breakpoint(row_idx, row_offset,
                                         /*is_forced_break=*/false, appeal)};
      }
    }
    if (row_idx >= first_eligible_row_idx &&
        fragmentainer_space != kIndefiniteSize) {
      const LayoutUnit growth =
          CalculateRowExpansion(items_in_row, fragmentainer_space);
      if (growth > LayoutUnit()) {
        return {.expansion = RowExpansion{row_idx, growth}};
      }
    }
    if (has_separation) {
      if (!break_info.early_break ||
          appeal >= break_info.early_break->GetBreakAppeal()) {
        break_info.early_break =
            MakeGarbageCollected<EarlyBreak>(static_cast<int>(row_idx), appeal);
      }
    }
    begin = end;
  }
  return {};
}

LayoutResult::EStatus GridLanesLayoutAlgorithm::FinishRowFragmentation(
    const HeapVector<GridLanesFragmentationItem>& row_items,
    const Vector<EBreakBetween>& row_break_between,
    GridLanesDataVector& grid_lanes,
    wtf_size_t* first_eligible_row_idx,
    LayoutUnit* total_intrinsic_block_size) {
  const auto& space = GetConstraintSpace();
  const LayoutUnit fragmentainer_space = FragmentainerSpaceLeftForChildren();
  const auto container_writing_direction = space.GetWritingDirection();
  auto [breakpoint, early_break, expansion] = EvaluateRowsForFragmentation(
      row_items, row_break_between, *first_eligible_row_idx);
  // Expand in increasing order, at most once per row in this fragment. The
  // next pass gets the new size, but none of this pass's break bookkeeping.
  if (expansion) {
    auto [row, amount] = *expansion;
    grid_lanes[row].row_block_size_adjustment += amount;
    *first_eligible_row_idx = row + 1;
    for (wtf_size_t later_row = *first_eligible_row_idx;
         later_row < grid_lanes.size(); ++later_row) {
      grid_lanes[later_row].item_offset_adjustment += amount;
    }
    *total_intrinsic_block_size += amount;
    return LayoutResult::kNeedsRelayoutWithGridLanesRowGrowth;
  }
  if (!early_break_ && breakpoint && !breakpoint->is_forced_break &&
      breakpoint->row < *first_eligible_row_idx) {
    // Growth can make a parallel item prefer breaking before the row. Preserve
    // that breakpoint but relayout so deferred growth doesn't resize spanners
    // in the current fragment.
    early_break = MakeGarbageCollected<EarlyBreak>(
        static_cast<int>(breakpoint->row), breakpoint->appeal);
  }
  if (early_break) {
    container_builder_.SetEarlyBreak(early_break);
    return LayoutResult::kNeedsEarlierBreak;
  }

  if (breakpoint && fragmentainer_space != kIndefiniteSize) {
    // Shift the deferred row and later rows past the unused fragmentainer
    // space.
    const LayoutUnit shift =
        (fragmentainer_space - breakpoint->row_offset).ClampNegativeToZero();
    for (wtf_size_t row = breakpoint->row; row < grid_lanes.size(); ++row) {
      grid_lanes[row].item_offset_adjustment += shift;
    }
    *total_intrinsic_block_size += shift;
  }

  LayoutUnit max_item_block_end;
  GridBaselineAccumulator baseline_accumulator(Style().GetFontBaseline());
  // Commit rows before the breakpoint and defer every owning item in its row.
  // Any continuing parallel item keeps its lane unfinished.
  Vector<bool> has_continuation(grid_lanes.size(), false);
  for (const GridLanesFragmentationItem& entry : row_items) {
    if (breakpoint) {
      if (entry.lane_idx == breakpoint->row) {
        container_builder_.AddBreakBeforeChild(entry.data->item->node,
                                               kBreakAppealPerfect,
                                               breakpoint->is_forced_break);
      }
      if (entry.lane_idx >= breakpoint->row) {
        continue;
      }
    }
    const auto& physical_fragment =
        To<PhysicalBoxFragment>(entry.result->GetPhysicalFragment());
    const LogicalBoxFragment fragment(container_writing_direction,
                                      physical_fragment);
    max_item_block_end = std::max(
        max_item_block_end, entry.offset.block_offset + fragment.BlockSize());
    has_continuation[entry.lane_idx] |= !!physical_fragment.GetBreakToken();
    grid_lanes[entry.lane_idx].has_unfinished_items =
        has_continuation[entry.lane_idx];
    container_builder_.AddResult(*entry.result, entry.offset,
                                 entry.data->PlacementData().margins);
    baseline_accumulator.Accumulate(*entry.data->item, fragment,
                                    entry.offset.block_offset);
  }
  if (auto first_baseline = baseline_accumulator.FirstBaseline()) {
    container_builder_.SetFirstBaseline(*first_baseline);
  }
  if (auto last_baseline = baseline_accumulator.LastBaseline()) {
    container_builder_.SetLastBaseline(*last_baseline);
  }
  if (!breakpoint && !container_builder_.HasInflowChildBreakInside()) {
    container_builder_.SetHasSeenAllChildren();
  }
  container_builder_.SetInitialBreakBefore(row_break_between.front());
  container_builder_.SetPreviousBreakAfter(row_break_between.back());
  const LayoutUnit previously_consumed_block_size =
      IsBreakInside(GetBreakToken()) ? GetBreakToken()->ConsumedBlockSize()
                                     : LayoutUnit();
  intrinsic_block_size_ =
      (*total_intrinsic_block_size - BorderScrollbarPadding().block_end -
       previously_consumed_block_size)
          .ClampNegativeToZero();
  if (fragmentainer_space != kIndefiniteSize) {
    intrinsic_block_size_ =
        std::min(intrinsic_block_size_, fragmentainer_space);
  } else if (breakpoint) {
    // During an initial column-balancing pass (indefinite fragmentainer space)
    // with a forced break, clamp the fragment's intrinsic size to the break
    // point so rows after the forced break are not counted in this column.
    intrinsic_block_size_ =
        std::min(intrinsic_block_size_, breakpoint->row_offset);
  }
  // Encompass monolithic overflow so resumed children can compensate for the
  // container having consumed more block size than they have.
  intrinsic_block_size_ = std::max(intrinsic_block_size_, max_item_block_end);
  return LayoutResult::kSuccess;
}

void GridLanesLayoutAlgorithm::ApplyStackingAxisAlignment(
    GridLanesRunningPositions& running_positions,
    GridLanesDataVector* grid_lanes,
    HeapVector<GridLanesPlacedItem>* placed_items) {
  CHECK(running_positions.IsStackingAxisAlignmentSet());

  const auto& style = Style();
  const auto grid_axis_direction = style.GridLanesTrackSizingDirection();
  const bool is_for_columns = grid_axis_direction == kForColumns;
  const bool is_fill_reverse = style.IsReverseGridLanesFillDirection();
  const bool is_fragmentation_collection =
      grid_lanes && InvolvedInBlockFragmentation(container_builder_);

  auto alignment_candidate_iterator =
      running_positions.GetAlignmentCandidateIterator();
  while (auto candidate = alignment_candidate_iterator.Next()) {
    GridItemData& item = *candidate->item;
    DCHECK(!candidate->item_index_path.empty());

    GridLanesItemPlacementData* grid_lanes_placement_data =
        FindGridLanesItemPlacementData(item, grid_axis_direction,
                                       candidate->item_index_path, grid_lanes);
    // With a lane graph, use the stored item index. Otherwise, the candidate
    // index already identifies the placed item.
    const wtf_size_t placed_item_index =
        grid_lanes_placement_data
            ? grid_lanes_placement_data->builder_child_index
            : candidate->item_index_path.front();
    GridLanesPlacedItem* placed_item = nullptr;
    if (!is_fragmentation_collection) {
      CHECK(placed_items);
      CHECK_LT(placed_item_index, placed_items->size());
      placed_item = &(*placed_items)[placed_item_index];
    }

    const auto& item_style = item.node.Style();
    const StyleSelfAlignmentData normal_value(ItemPosition::kNormal,
                                              OverflowAlignment::kDefault);
    const auto& stacking_alignment =
        is_for_columns ? item_style.ResolvedAlignSelf(normal_value, &style)
                       : item_style.ResolvedJustifySelf(normal_value, &style);

    if (stacking_alignment.GetComputedPosition() == ItemPosition::kStretch) {
      // TODO(celestepan): Whether or not the explicit size overrides stretch
      // alignment is still in discussion with the CSSWG:
      // https://github.com/w3c/csswg-drafts/issues/13950.
      //
      // At the moment, we are assuming that if a stretch item has an explicit
      // size, then no alignment changes should be made to it.
      const bool has_explicit_stacking_size =
          is_for_columns ? !item_style.LogicalHeight().IsAuto()
                         : !item_style.LogicalWidth().IsAuto();
      if (has_explicit_stacking_size) {
        continue;
      }

      LogicalOffset item_offset =
          is_fragmentation_collection
              ? grid_lanes_placement_data->placement_data.offset
              : placed_item->offset;
      if (is_fill_reverse) {
        // In `fill-reverse`, items have been reflected to the end of the
        // container, so stretching should grow the item toward the container
        // start.
        (is_for_columns ? item_offset.block_offset
                        : item_offset.inline_offset) -=
            candidate->AvailableAlignmentSpace();
      }

      // During pre-fragmentation collection, persist the total stretch size
      // in the stacking axis so the item can be stretched during its
      // per-fragment layout.
      if (is_fragmentation_collection) {
        CHECK(grid_lanes_placement_data);
        grid_lanes_placement_data->stretch_size_in_stacking_axis =
            candidate->original_stacking_size +
            candidate->AvailableAlignmentSpace();
        grid_lanes_placement_data->stacking_axis_length =
            *grid_lanes_placement_data->stretch_size_in_stacking_axis;

        // For columns, the stacking axis is the block axis, so the stretched
        // size is the item's total block size before fragmentation.
        if (is_for_columns) {
          grid_lanes_placement_data->total_block_size =
              *grid_lanes_placement_data->stretch_size_in_stacking_axis;
        }

        grid_lanes_placement_data->placement_data.offset = item_offset;
        continue;
      }

      // TODO(layout-dev): We currently don't account for the case where the
      // stretched item is a subgrid. Accounting for this would be complicated
      // and possibly circular. If the stretched subgridded item has
      // `grid-template-rows: 1fr 1fr` and contains items with aspect ratio,
      // then stretching the item would change the width of the subgridded
      // item as well. This would mean that we would need to re-calculcate
      // track sizing, and that might change the placement of the subgridded
      // item such that it no longer is in a position where it needs to be
      // stretched.
      RelayoutStackingAxisStretchItem(*candidate, *placed_item, item_offset);
      continue;
    }

    // In `fill-reverse`, items are reflected so they stack from the end of the
    // container, so `end` aligned items are already in place after reflection.
    // In normal mode, `start` aligned items are already in place.
    auto stacking_axis_alignment =
        item.Alignment(OppositeDirection(grid_axis_direction));
    if (is_fill_reverse ? stacking_axis_alignment == AxisEdge::kEnd
                        : stacking_axis_alignment == AxisEdge::kStart) {
      continue;
    }

    // `AlignmentOffset` assumes items are placed at the start and computes
    // the offset to move them toward center/end. In `fill-reverse`, items have
    // been reflected so they are placed at the end instead. To get the correct
    // offset from end toward center/start, swap `kStart` with `kEnd` before
    // calling `AlignmentOffset`, and negate the result to move in the reverse
    // direction. `kCenter` is symmetric so it doesn't need swapping.
    if (is_fill_reverse) {
      if (stacking_axis_alignment == AxisEdge::kStart) {
        stacking_axis_alignment = AxisEdge::kEnd;
      } else if (stacking_axis_alignment == AxisEdge::kEnd) {
        stacking_axis_alignment = AxisEdge::kStart;
      }
    }
    const LayoutUnit alignment_offset_adjustment = AlignmentOffset(
        candidate->AvailableAlignmentSpace(), /*size=*/LayoutUnit(),
        /*margin_start=*/LayoutUnit(), /*margin_end=*/LayoutUnit(),
        /*baseline_offset=*/LayoutUnit(), stacking_axis_alignment,
        /*is_overflow_safe=*/false);
    if (alignment_offset_adjustment) {
      const LayoutUnit signed_offset_adjustment =
          is_fill_reverse ? -alignment_offset_adjustment
                          : alignment_offset_adjustment;
      if (is_fragmentation_collection) {
        // During fragmentation collection no child results are added to the
        // builder. Update the shared placement data so the alignment adjustment
        // is applied during the item's per-fragment layout.
        //
        // TODO(layout-dev): If a track opening expands after an aligned item
        // starts fragmenting, this offset may become incorrect. Correcting it
        // may require relaying out earlier fragments with the expanded
        // alignment space.
        if (is_for_columns) {
          grid_lanes_placement_data->placement_data.offset.block_offset +=
              signed_offset_adjustment;
        } else {
          grid_lanes_placement_data->placement_data.offset.inline_offset +=
              signed_offset_adjustment;
        }
      } else {
        if (is_for_columns) {
          placed_item->offset.block_offset += signed_offset_adjustment;
        } else {
          placed_item->offset.inline_offset += signed_offset_adjustment;
        }
      }
    }
  }
}

ConstraintSpace GridLanesLayoutAlgorithm::CreateConstraintSpaceForStretch(
    const AlignmentCandidate& candidate,
    const GridLanesPlacedItem& placed_item) {
  const auto grid_axis_direction = Style().GridLanesTrackSizingDirection();
  const bool is_for_columns = grid_axis_direction == kForColumns;
  const LayoutUnit stretched_size =
      candidate.original_stacking_size + candidate.AvailableAlignmentSpace();

  // Get the original fragment for its grid-axis size.
  const auto& fragment =
      To<PhysicalBoxFragment>(placed_item.result->GetPhysicalFragment());
  const LogicalBoxFragment original_fragment(
      GetConstraintSpace().GetWritingDirection(), fragment);

  // Build the containing size using the item's original grid-axis size
  // and the stretched stacking-axis size.
  const LogicalSize containing_size =
      is_for_columns
          ? LogicalSize(original_fragment.InlineSize(), stretched_size)
          : LogicalSize(stretched_size, original_fragment.BlockSize());
  return CreateConstraintSpace(*candidate.item, containing_size,
                               /*fixed_available_size=*/containing_size,
                               LayoutResultCacheSlot::kLayout,
                               candidate.layout_subtree);
}

void GridLanesLayoutAlgorithm::RelayoutStackingAxisStretchItem(
    const AlignmentCandidate& candidate,
    GridLanesPlacedItem& placed_item,
    const LogicalOffset item_offset) {
  const ConstraintSpace stretched_space =
      CreateConstraintSpaceForStretch(candidate, placed_item);

  placed_item.result = candidate.item->node.Layout(stretched_space);
  placed_item.offset = item_offset;
}

void GridLanesLayoutAlgorithm::RunGridLanesPlacementPhase(
    GridItems& grid_items,
    const GridSizingSubtree* sizing_subtree,
    const GridLayoutSubtree* layout_subtree,
    GridLayoutData& layout_data,
    std::optional<SizingConstraint> sizing_constraint,
    LayoutUnit stacking_axis_gap,
    PlacementPhase placement_phase,
    BaselineAccumulator* baseline_accumulator,
    GridLanesRunningPositions& running_positions,
    GridLanesDataVector* out_grid_lanes,
    HeapVector<GridLanesPlacedItem>* out_placed_items) {
  const bool is_for_subgrid_stacking =
      placement_phase == PlacementPhase::kMeasureSubgridStacking;
  const bool is_for_layout = sizing_constraint == SizingConstraint::kLayout &&
                             !is_for_subgrid_stacking;
  CHECK(sizing_subtree || layout_subtree);
  CHECK(!sizing_subtree || !layout_subtree);
  if (is_for_subgrid_stacking) {
    CHECK(sizing_subtree);
    CHECK(!out_grid_lanes);
  }
  const bool is_fragmentation_collection =
      out_grid_lanes && InvolvedInBlockFragmentation(container_builder_);

  // The lane graph is only built during actual-layout final placement, since we
  // need each item's final position for reading-flow, gutter positions and for
  // fragmentation.
  const bool builds_graph = out_grid_lanes && is_for_layout &&
                            placement_phase == PlacementPhase::kFinalPlacement;

  const auto& container_space = GetConstraintSpace();
  const auto& style = Style();
  const auto border_scrollbar_padding = BorderScrollbarPadding();
  const auto container_writing_direction =
      container_space.GetWritingDirection();
  const auto container_writing_mode = container_space.GetWritingMode();
  const auto grid_axis_direction = style.GridLanesTrackSizingDirection();
  auto& track_collection = grid_axis_direction == kForColumns
                               ? layout_data.Columns()
                               : layout_data.Rows();
  const bool is_for_columns = grid_axis_direction == kForColumns;
  const wtf_size_t grid_axis_start_offset =
      Node().CachedPlacementData().StartOffset(grid_axis_direction);

  // An indefinite column size prevents fill-reverse from being completed until
  // placement determines the container's intrinsic block size.
  const bool is_deferred_fill_reverse =
      ShouldDeferFillReverse(style, is_for_columns, ChildAvailableSize());

  // During the `kCalculateBaselines` pass, subgrid layout is skipped to
  // avoid corrupting cached placement data. The sibling iterator is only
  // walked during final placement or sizing-only stacking measurement.
  GridSizingSubtree next_subgrid_sizing_subtree;
  GridLayoutSubtree* next_subgrid_layout_subtree = nullptr;
  if (placement_phase != PlacementPhase::kCalculateBaselines) {
    if (sizing_subtree) {
      next_subgrid_sizing_subtree = sizing_subtree->FirstChild();
    } else {
      next_subgrid_layout_subtree = layout_subtree->FirstChild();
    }
  }

  wtf_size_t next_fragmentation_item_idx = 0;
  for (auto& grid_lanes_item : grid_items) {
    std::optional<GridSizingTree> rebuilt_sizing_tree;
    GridSizingSubtree child_sizing_subtree;
    GridLayoutSubtree* child_layout_subtree = nullptr;
    const bool is_subgrid = grid_lanes_item.IsSubgrid();
    if (is_subgrid) {
      if (placement_phase != PlacementPhase::kCalculateBaselines) {
        // Standalone grid-lanes layout has sizing state; grid-lanes subgrids
        // instead use finalized geometry inherited from their parent.
        if (sizing_subtree) {
          DCHECK(next_subgrid_sizing_subtree);
          child_sizing_subtree = next_subgrid_sizing_subtree;
          next_subgrid_sizing_subtree =
              next_subgrid_sizing_subtree.NextSibling();
        } else {
          DCHECK(next_subgrid_layout_subtree);
          child_layout_subtree = next_subgrid_layout_subtree;
          next_subgrid_layout_subtree =
              next_subgrid_layout_subtree->NextSibling();
        }
      } else {
        // During the `kCalculateBaselines` pass, skip subgrid layout to avoid
        // corrupting the subgrid's cached placement data.
        continue;
      }
    }

    // Get the starting offset of where we want the item placed in the stacking
    // axis.
    LayoutUnit start_offset_in_stacking_axis =
        running_positions.FinalizeItemSpanAndGetMaxPosition(
            grid_axis_start_offset, grid_lanes_item, track_collection);

    // For auto-placed subgrids, the inherited track collection in the
    // subgridded (grid) axis was built from the temporary placement at the
    // beginning of the container during track sizing. Now that the grid lanes
    // placement algorithm has determined the final position, rebuild the
    // subgrid's inherited track collection using the updated range indices so
    // the subgrid layout uses the correct tracks.
    //
    // If the subgrid also has a standalone axis, its tracks were sized during
    // parent track sizing against the placeholder subgridded tracks. Re-run
    // track sizing on the subgrid's standalone axis so it observes the
    // resolved subgridded tracks (e.g., an aspect-ratio child whose size
    // depends on the subgridded axis would otherwise stay at the placeholder
    // size).
    const bool needs_resolved_placement =
        grid_lanes_item.is_auto_placed &&
        grid_lanes_item.StartLine(grid_axis_direction) !=
            grid_axis_start_offset;

    if (child_sizing_subtree && needs_resolved_placement) {
      // The updates are written to the sizing tree's `GridLayoutData`, which is
      // the single source of truth. Final placement finalizes a fresh layout
      // subtree below; sizing-only measurement keeps using the sizing tree.
      const GridTrackSizingDirection subgrid_axis_direction =
          grid_lanes_item.RelativeDirectionInSubgrid(grid_axis_direction);

      if (grid_lanes_item.node.IsGrid()) {
        RebuildSubgridLayoutDataForResolvedPlacement<GridLayoutAlgorithm>(
            grid_lanes_item, layout_data, child_sizing_subtree,
            subgrid_axis_direction,
            sizing_constraint.value_or(SizingConstraint::kLayout));
      } else {
        CHECK(grid_lanes_item.node.IsGridLanes());
        RebuildSubgridLayoutDataForResolvedPlacement<GridLanesLayoutAlgorithm>(
            grid_lanes_item, layout_data, child_sizing_subtree,
            subgrid_axis_direction,
            sizing_constraint.value_or(SizingConstraint::kLayout));
      }
    } else if (!child_sizing_subtree && is_subgrid) {
      // These children receive finalized geometry from a grid-lanes subgrid.
      // The grid-lanes refresh helper checks whether an update is needed before
      // constructing a new track collection.
      if (grid_lanes_item.node.IsGrid()) {
        rebuilt_sizing_tree = BuildSubgridSizingTreeForResolvedPlacement(
            grid_lanes_item, layout_data,
            sizing_constraint.value_or(SizingConstraint::kLayout));
        child_sizing_subtree = GridSizingSubtree(&*rebuilt_sizing_tree);
      } else {
        CHECK(grid_lanes_item.node.IsGridLanes());
        child_layout_subtree =
            RefreshSubgridInheritedTracksForResolvedPlacement(
                grid_lanes_item, layout_data, child_layout_subtree);
      }
    }

    // Finalize a fresh layout subtree for this subgrid from the sizing tree,
    // reflecting any updates made for auto placed subgrids.
    if (child_sizing_subtree && !is_for_subgrid_stacking) {
      child_layout_subtree = MakeGarbageCollected<GridLayoutSubtree>(
          child_sizing_subtree.FinalizeTree());
    }
    if (!is_for_subgrid_stacking && is_subgrid &&
        grid_lanes_item.node.IsGridLanes() && grid_lanes_item.is_auto_placed) {
      // Descendants were sized before this subgrid's final position was known.
      // Their inherited tracks may need updating even if their own positions
      // within this subgrid are explicit.
      child_layout_subtree->SetNeedsInheritedGeometryRefresh();
    }

    // During track sizing, we may force a specific inline size on an item
    // if the available space in that direction is indefinite, particularly for
    // orthogonal items. In Grid, that constraint is maintained during layout
    // due to the two dimensional nature of Grid tracks. In grid-lanes,
    // recompute this fixed size to guarantee we maintain the same constraint
    // during track sizing and layout. Subgrids don't contribute to track
    // sizing, so they can be skipped.
    std::optional<LayoutUnit> opt_fixed_inline_size;
    if (is_for_layout && !is_subgrid) {
      const ConstraintSpace space_for_measure =
          CreateConstraintSpaceForMeasure(SubgriddedItemData(
              grid_lanes_item, &layout_data, container_writing_mode));
      if (space_for_measure.AvailableSize().inline_size == kIndefiniteSize) {
        const MinMaxSizes sizes =
            ComputeMinAndMaxContentContributionForSelf(
                grid_lanes_item.node, space_for_measure,
                MinMaxSizesInput::UnconstrainedUntriaged())
                .sizes;
        opt_fixed_inline_size = sizes.max_size;
      }
    }

    // This item is ultimately placed below the maximum running position among
    // its spanned tracks. Account for border, scrollbar, and padding in the
    // offset of the item.
    LogicalRect containing_grid_area;

    // Iterating `grid_items` directly skips items subgridded to this
    // container, so every item here can be wrapped in a `SubgriddedItemData`
    // against this container's layout data.
    const SubgriddedItemData subgridded_item(grid_lanes_item, &layout_data,
                                             container_writing_mode);

    // A subgrid's inline contribution can depend on its descendants through
    // its own track geometry, whereas a non-subgrid item can be measured
    // directly from its contents without a child subtree. A grid-lanes subgrid
    // has no standalone grid track axis, so its finalized inherited geometry
    // in `child_layout_subtree` is sufficient. A regular grid subgrid may have
    // a standalone axis whose intrinsic tracks still need to be sized, so it
    // requires `child_sizing_subtree`.
    const bool can_calculate_inline_contribution =
        !is_subgrid || (grid_lanes_item.node.IsGridLanes()
                            ? child_layout_subtree != nullptr
                            : static_cast<bool>(child_sizing_subtree));
    if (!is_for_layout && !is_for_subgrid_stacking &&
        can_calculate_inline_contribution) {
      opt_fixed_inline_size = CalculateItemInlineContribution(
          child_sizing_subtree, subgridded_item, *sizing_constraint,
          child_layout_subtree);
    }

    const ConstraintSpace space =
        is_for_layout
            ? CreateConstraintSpaceForLayout(
                  subgridded_item, child_layout_subtree, &containing_grid_area,
                  /*unavailable_block_size=*/LayoutUnit(),
                  /*min_block_size_should_encompass_intrinsic_size=*/false,
                  /*opt_child_block_offset=*/std::nullopt,
                  opt_fixed_inline_size)
            : CreateConstraintSpaceForMeasure(
                  subgridded_item, opt_fixed_inline_size,
                  /*make_grid_axis_definite=*/true,
                  /*is_for_min_max_sizing=*/true, child_layout_subtree,
                  is_for_subgrid_stacking);

    const auto& item_node = grid_lanes_item.node;
    const auto& item_style = item_node.Style();
    const LayoutResult* result = nullptr;
    LayoutUnit stacking_size;
    if (is_for_subgrid_stacking) {
      stacking_size = ComputeSubgridItemStackingSize(
          child_sizing_subtree, subgridded_item, space, *sizing_constraint);
    } else {
      result = is_for_layout ? item_node.Layout(space)
                             : LayoutGridItemForMeasure(grid_lanes_item, space,
                                                        *sizing_constraint);
      const LogicalBoxFragment fragment(
          container_writing_direction,
          To<PhysicalBoxFragment>(result->GetPhysicalFragment()));
      stacking_size =
          is_for_columns ? fragment.BlockSize() : fragment.InlineSize();
    }

    // Margins can affect the visual placement of the item, but should not cause
    // the running position to move backwards. If the margin size is greater
    // than the size of the fragment and the stacking axis gap, then the
    // placement of the item should not contribute anything at all to the
    // stacking axis.
    auto margins = ComputeMarginsFor(space, item_style, container_space);
    LayoutUnit fragment_size =
        stacking_size +
        (is_for_columns ? margins.BlockSum() : margins.InlineSum());
    const LayoutUnit visual_stacking_axis_size =
        fragment_size + stacking_axis_gap;
    const LayoutUnit fragment_stacking_axis_contribution =
        visual_stacking_axis_size.ClampNegativeToZero();

    // The stacking-axis size measurement and baseline calculation passes do not
    // collect placed items, so they use `kNotFound` instead of an item index.
    // Otherwise, without a lane graph, use the next index in `out_placed_items`
    // (which matches its eventual index in `container_builder_`). With a lane
    // graph (gap decorations or fragmentation collection), the item's path in
    // its start lane is determined after dense placement selects an opening.
    wtf_size_t item_index = out_grid_lanes || !out_placed_items
                                ? kNotFound
                                : out_placed_items->size();

    // If dense packing is set, we need to figure out if the item can possibly
    // fit into any previous track openings. If it can, then we need to adjust
    // `item_span` as well as the offset of `containing_grid_area`, which is
    // sized based on the items within the grid-lanes container. Margins need to
    // be added to the item's size in the stacking axis.
    const bool is_dense_packing = style.IsGridLanesPackDense();
    bool item_moved_to_earlier_opening = false;
    Vector<ItemIndexPath> parent_item_index_path_per_lane;
    if (is_dense_packing) {
      std::optional<LayoutUnit> updated_item_start_offset =
          running_positions.GetEligibleTrackOpeningAndUpdateGridLanesItemSpan(
              grid_axis_start_offset,
              /*item_stacking_axis_contribution=*/
              fragment_stacking_axis_contribution, stacking_size,
              /*auto_placement_stacking_axis_offset=*/
              start_offset_in_stacking_axis, track_collection, grid_lanes_item,
              item_index, child_layout_subtree, out_grid_lanes,
              out_grid_lanes ? &parent_item_index_path_per_lane : nullptr);

      // If we have a valid offset for the item in the stacking axis, it means
      // we found an earlier track opening for the item.
      if (updated_item_start_offset) {
        // Because it's possible that we switched the item to a different span,
        // update the offset of where the item should be placed in the grid
        // axis.
        const LayoutUnit grid_lanes_item_start_offset =
            track_collection.GetSetOffset(
                grid_lanes_item.SetIndices(track_collection.Direction()).begin);
        is_for_columns ? containing_grid_area.offset.inline_offset =
                             grid_lanes_item_start_offset
                       : containing_grid_area.offset.block_offset =
                             grid_lanes_item_start_offset;

        item_moved_to_earlier_opening = true;
        start_offset_in_stacking_axis = *updated_item_start_offset;
      }
    }

    // In the final placement pass, position items and apply self-alignment.
    // This must be done after calculating track baselines in the first pass,
    // since baseline alignment needs to know the track's baseline to properly
    // align items within their grid areas.
    if (placement_phase == PlacementPhase::kFinalPlacement) {
      const auto& physical_fragment =
          To<PhysicalBoxFragment>(result->GetPhysicalFragment());
      const LogicalBoxFragment fragment(container_writing_direction,
                                        physical_fragment);
      // `start_offset_in_stacking_axis` specifies where in the stacking axis
      // the item should be placed, so we need to adjust the `containing_rect`
      // in the stacking axis to accommodate the newly placed item.
      const LayoutUnit border_scrollbar_padding_start =
          is_for_columns ? border_scrollbar_padding.block_start
                         : border_scrollbar_padding.inline_start;

      LayoutUnit final_start_offset_in_stacking_axis =
          start_offset_in_stacking_axis + border_scrollbar_padding_start;

      // For fill-reverse, items stack from the end of the container instead
      // of the start. We compute the base offset from the container's end so
      // that alignment (which adds margins) works correctly without needing
      // to mirror or swap margins after the fact. Columns with an indefinite
      // block size are handled after placement. Only columns can have an
      // indefinite stacking axis size, since rows use the viewport width if no
      // width is defined.
      if (style.IsReverseGridLanesFillDirection()) {
        // `ChildAvailableSize()` returns the content-box size of the container
        // (i.e., the resolved size minus border, scrollbar, and padding). We
        // use it here to determine the stacking-axis offset for fill-reverse.
        const LayoutUnit container_stacking_axis_size =
            is_for_columns ? ChildAvailableSize().block_size
                           : ChildAvailableSize().inline_size;

        // Add back `stacking_axis_gap` when computing fill-reverse offsets;
        // in fill-reverse, gaps appear before each item, so the item's offset
        // must be increased to leave a visual gap in the stacking axis.
        if (container_stacking_axis_size != kIndefiniteSize) {
          final_start_offset_in_stacking_axis =
              container_stacking_axis_size + border_scrollbar_padding_start +
              stacking_axis_gap - start_offset_in_stacking_axis -
              visual_stacking_axis_size;
        }
      }

      is_for_columns ? containing_grid_area.offset.block_offset =
                           final_start_offset_in_stacking_axis
                     : containing_grid_area.offset.inline_offset =
                           final_start_offset_in_stacking_axis;

      // Adjust item's position in the track based on style. We only want offset
      // applied to the grid axis at the moment.
      //
      // TODO(celestepan): Update alignment logic if needed once we resolve on
      // https://github.com/w3c/csswg-drafts/issues/10275.

      const auto inline_alignment = is_for_columns
                                        ? grid_lanes_item.Alignment(kForColumns)
                                        : AxisEdge::kStart;
      const auto block_alignment = is_for_columns
                                       ? AxisEdge::kStart
                                       : grid_lanes_item.Alignment(kForRows);

      const LogicalBoxFragment baseline_fragment(
          grid_lanes_item.BaselineWritingDirection(grid_axis_direction),
          physical_fragment);

      // In grid-lanes, we only have tracks in one dimension, so baseline
      // alignment is only supported in one dimension (the grid axis). Only
      // compute the baseline offset for the direction that applies.
      LayoutUnit inline_baseline_offset;
      LayoutUnit block_baseline_offset;
      if (is_for_columns) {
        inline_baseline_offset = ComputeBaselineOffset(
            grid_lanes_item, layout_data, baseline_fragment, fragment,
            style.GetFontBaseline(), kForColumns,
            containing_grid_area.size.inline_size);
      } else {
        block_baseline_offset = ComputeBaselineOffset(
            grid_lanes_item, layout_data, baseline_fragment, fragment,
            style.GetFontBaseline(), kForRows,
            containing_grid_area.size.block_size);
      }

      containing_grid_area.offset += LogicalOffset(
          AlignmentOffset(
              containing_grid_area.size.inline_size, fragment.InlineSize(),
              margins.inline_start, margins.inline_end, inline_baseline_offset,
              inline_alignment, grid_lanes_item.IsOverflowSafe(kForColumns)),
          AlignmentOffset(
              containing_grid_area.size.block_size, fragment.BlockSize(),
              margins.block_start, margins.block_end, block_baseline_offset,
              block_alignment, grid_lanes_item.IsOverflowSafe(kForRows)));
    }

    const LayoutUnit forward_stacking_end =
        start_offset_in_stacking_axis + fragment_stacking_axis_contribution;

    // If the item was not placed in an earlier track opening, update
    // `running_positions` of the tracks that the items spans to include the
    // size of the item, the size of the opening in the stacking axis, and the
    // margin.
    if (!item_moved_to_earlier_opening) {
      // Input the maximum running position of the tracks our items span, so
      // that any new openings that may form can be tracked.
      running_positions.UpdateRunningPositionsForSpan(
          grid_lanes_item, forward_stacking_end, stacking_size,
          /*max_running_position_for_span=*/start_offset_in_stacking_axis,
          item_index, child_layout_subtree, out_grid_lanes);

      // Update auto-placement cursor after we have determined the item's final
      // placement; the cursor should only move after an auto-placed item is
      // placed.
      if (grid_lanes_item.is_auto_placed) {
        running_positions.UpdateAutoPlacementCursor(
            grid_lanes_item.resolved_position, grid_axis_direction);
      }
    }

    // Sizing-only measurement needs placement state, not final fragments or
    // alignment, and may still have unresolved inherited subgrid geometry.
    if (is_for_subgrid_stacking) {
      continue;
    }
    const auto& physical_fragment =
        To<PhysicalBoxFragment>(result->GetPhysicalFragment());
    const LogicalBoxFragment fragment(container_writing_direction,
                                      physical_fragment);

    if (placement_phase == PlacementPhase::kCalculateBaselines) {
      // In the baseline calculation pass, skip items without baseline
      // alignment since they don't contribute to track baselines. This check
      // must happen after the `running_positions` updates because all items
      // need to update placement state, regardless of whether they contribute
      // to baselines.
      if (!grid_lanes_item.IsBaselineAligned(grid_axis_direction)) {
        continue;
      }

      // Create `baseline_fragment` with the writing direction appropriate for
      // the `grid_axis_direction`. This may differ from the container's writing
      // direction for items with different writing modes, and ensures baselines
      // are calculated relative to the correct axis.
      const LogicalBoxFragment baseline_fragment(
          grid_lanes_item.BaselineWritingDirection(grid_axis_direction),
          physical_fragment);
      const LayoutUnit extra_margin = GetExtraMarginForBaseline(
          ComputeMarginsFor(
              space, item_style,
              grid_lanes_item.BaselineWritingDirection(grid_axis_direction)),
          SubgriddedItemData(grid_lanes_item, &layout_data,
                             container_writing_mode),
          grid_axis_direction, container_writing_mode);

      StoreItemBaseline(baseline_fragment, grid_axis_direction,
                        style.GetFontBaseline(), extra_margin, layout_data,
                        grid_lanes_item);
    } else {
      // Build the lane graph for reading-flow, gap decorations or fragmentation
      // collection. When used for fragmentation, we skip adding child results
      // to the builder.
      if (builds_graph) {
        LogicalOffset placement_offset = containing_grid_area.offset;
        if (is_fragmentation_collection && is_deferred_fill_reverse) {
          // Fill-reverse changes an item's block offset from its distance to
          // the container's block start to the equivalent distance from block
          // end:
          //
          //   container block size - original offset - item block size
          //       + border, padding, and margin adjustments
          //
          // Non-fragmented layout retains each child result in the fragment
          // builder, so it can evaluate the complete expression after intrinsic
          // sizing determines the container block size. This collection pass
          // does not retain child results. Capture the item-specific terms
          // while the item's size and margins are available, passing zero for
          // the unknown container block size. The final container block size
          // will be added later to all collected offsets once the intrinsic
          // block size is known.
          LayoutUnit& stacking_axis_offset = placement_offset.block_offset;
          stacking_axis_offset = CalculateReverseChildOffset(
              stacking_axis_offset, fragment.BlockSize(),
              /*container_size=*/LayoutUnit(),
              border_scrollbar_padding.block_start, margins.block_start,
              margins.block_end);
        }
        auto* grid_lanes_placement_data =
            MakeGarbageCollected<GridLanesItemPlacementData>(
                GridItemPlacementData(
                    placement_offset, margins,
                    result->HasDescendantThatDependsOnPercentageBlockSize()),
                margins.block_start, margins.block_end);

        // Store the item's placement bounds in forward order. The gap
        // accumulator applies fill-reverse and content alignment later.
        grid_lanes_placement_data->forward_stacking_start =
            start_offset_in_stacking_axis;
        grid_lanes_placement_data->forward_stacking_end = forward_stacking_end;
        grid_lanes_placement_data->stacking_axis_length = stacking_size;

        if (is_fragmentation_collection) {
          grid_lanes_placement_data->total_block_size = fragment.BlockSize();
          grid_lanes_placement_data->builder_child_index =
              next_fragmentation_item_idx++;
          grid_lanes_placement_data->subgrid_layout_subtree =
              child_layout_subtree;
        } else {
          // Save the child index before appending to `out_placed_items`.
          // Self-alignment and post-layout consumers use this index.
          CHECK(out_placed_items);
          grid_lanes_placement_data->builder_child_index =
              out_placed_items->size();
        }
        AddItemToGridLanesData(grid_lanes_item, grid_lanes_placement_data,
                               parent_item_index_path_per_lane,
                               grid_axis_direction, *out_grid_lanes);
      }

      if (!is_fragmentation_collection) {
        // Items are collected in the final placement pass and added to the
        // builder once all alignment and stretch relayouts are complete.
        CHECK(out_placed_items);
        out_placed_items->emplace_back(result, containing_grid_area.offset,
                                       margins);
        baseline_accumulator->Accumulate(
            grid_lanes_item, fragment, containing_grid_area.offset.block_offset,
            start_offset_in_stacking_axis, item_moved_to_earlier_opening);
      }
    }
  }

  // Subgridded items are skipped by the placement loop above, so measure them
  // separately during the baseline pass and store their baselines here.
  if (placement_phase == PlacementPhase::kCalculateBaselines) {
    CHECK(sizing_subtree);
    StoreSubgriddedItemBaselines(grid_items, *sizing_subtree, layout_data,
                                 *sizing_constraint);
  }
}

void GridLanesLayoutAlgorithm::StoreSubgriddedItemBaselines(
    GridItems& grid_items,
    const GridSizingSubtree& sizing_subtree,
    GridLayoutData& layout_data,
    SizingConstraint sizing_constraint) {
  const auto grid_axis_direction = Style().GridLanesTrackSizingDirection();

  for (auto& grid_lanes_item : grid_items.ItemsSubgriddedToParent()) {
    // `IsConsideredForSizing()` is false for an item that is itself a subgrid
    // in its subgridded axis, which contributes no baseline of its own; the
    // items it holds are visited by this loop instead.
    if (!grid_lanes_item.IsBaselineSpecified(grid_axis_direction) ||
        !grid_lanes_item.IsConsideredForSizing(grid_axis_direction)) {
      continue;
    }

    // Resolve the item's container-space set indices before measuring.
    Node().ComputeSetIndicesForSubgrid(grid_lanes_item, layout_data);

    const SubgriddedItemData subgridded_item =
        sizing_subtree.LookupSubgriddedItemData(grid_lanes_item);
    const auto measure_space = CreateConstraintSpaceForMeasure(subgridded_item);
    const LayoutResult* measure_result = LayoutItemForMeasureWithFallback(
        sizing_subtree, &grid_lanes_item, measure_space, sizing_constraint);
    MeasureAndStoreItemBaseline(
        *measure_result, grid_lanes_item, subgridded_item, measure_space,
        grid_axis_direction, grid_lanes_item.parent_grid_font_baseline,
        GetConstraintSpace().GetWritingMode(), layout_data);
  }
}

void GridLanesLayoutAlgorithm::PlaceOutOfFlowItems(
    const GridLayoutData& layout_data,
    LayoutUnit block_size,
    HeapVector<Member<LayoutBox>>& oof_children) {
  DCHECK(!oof_children.empty());

  HeapVector<Member<LayoutBox>> oofs;
  std::swap(oofs, oof_children);

  const bool should_process_block_end =
      !InvolvedInBlockFragmentation(container_builder_) ||
      !container_builder_.ShouldBreak();

  const LayoutUnit previously_consumed_block_size =
      GetBreakToken() ? GetBreakToken()->ConsumedBlockSize() : LayoutUnit();

  const auto& container_style = Style();
  const auto& node = Node();
  const auto& placement_data = node.CachedPlacementData();
  const LogicalSize total_fragment_size = {container_builder_.InlineSize(),
                                           block_size};
  const BoxStrut border_scrollbar_padding = BorderScrollbarPadding();
  const auto default_containing_block_size =
      ShrinkLogicalSize(total_fragment_size, border_scrollbar_padding);

  const auto border_scrollbar = Borders() + Scrollbar();
  const LogicalRect padding_box_rect = {
      border_scrollbar.StartOffset(),
      ShrinkLogicalSize(total_fragment_size, border_scrollbar)};
  const bool is_for_columns =
      container_style.GridLanesTrackSizingDirection() == kForColumns;

  // Precompute `container_end` for 'fill-reverse'. `container_end` is the
  // end edge of the container's stacking axis.
  const LayoutUnit container_end =
      is_for_columns ? (block_size - border_scrollbar_padding.block_end)
                     : (container_builder_.InlineSize() -
                        border_scrollbar_padding.inline_end);

  for (LayoutBox* oof_child : oofs) {
    GridItemData* out_of_flow_item = MakeGarbageCollected<GridItemData>(
        BlockNode(oof_child), container_style);
    DCHECK(out_of_flow_item->IsOutOfFlow());

    std::optional<LogicalRect> containing_block_rect;
    const auto position = out_of_flow_item->node.Style().GetPosition();

    // If the grid-lanes container is also the containing-block for the
    // OOF-positioned item, pick up the static-position from the grid-area
    // in the grid axis.
    if ((node.IsAbsoluteContainer() && position == EPosition::kAbsolute) ||
        (node.IsFixedContainer() && position == EPosition::kFixed)) {
      containing_block_rect.emplace(ComputeOutOfFlowItemContainingRect(
          placement_data, layout_data, container_style, padding_box_rect,
          out_of_flow_item));
    }

    LogicalStaticPosition static_pos;
    static_pos.offset = containing_block_rect
                            ? containing_block_rect->offset
                            : border_scrollbar_padding.StartOffset();
    const auto containing_block_size = containing_block_rect
                                           ? containing_block_rect->size
                                           : default_containing_block_size;

    AlignmentOffsetForOutOfFlow(out_of_flow_item->Alignment(kForColumns),
                                out_of_flow_item->Alignment(kForRows),
                                containing_block_size, &static_pos);

    // If 'fill-reverse' is active, reverse the static position along the
    // stacking axis here.
    if (container_style.IsReverseGridLanesFillDirection()) {
      if (is_for_columns) {
        static_pos.block_edge = LogicalStaticPosition::BlockEdge::kBlockEnd;
        static_pos.offset.block_offset = container_end;
      } else {
        static_pos.inline_edge = LogicalStaticPosition::InlineEdge::kInlineEnd;
        static_pos.offset.inline_offset = container_end;
      }
    }

    // Make the child offset relative to our fragment.
    static_pos.offset.block_offset -= previously_consumed_block_size;

    // We will attempt to add OOFs in the fragment in which their static
    // position belongs. However, the last fragment has the most up-to-date grid
    // geometry information (e.g. any expanded rows, etc), so for center aligned
    // items or items with a grid-area that is not in the first or last
    // fragment, we could end up with an incorrect static position.
    if (should_process_block_end ||
        static_pos.offset.block_offset <= FragmentainerCapacityForChildren()) {
      container_builder_.AddOutOfFlowChildCandidate(out_of_flow_item->node,
                                                    static_pos);
    } else {
      oof_children.emplace_back(oof_child);
    }
  }
}

LayoutUnit GridLanesLayoutAlgorithm::ComputeSharedBaselineForGroup(
    const GridSizingSubtree& sizing_subtree,
    const GridItems::GridItemDataVector& group_items,
    GridTrackSizingDirection grid_axis_direction,
    SizingConstraint sizing_constraint) const {
  LayoutUnit shared_baseline = LayoutUnit::Min();

  // All items in a group have the same baseline alignment, so if the first
  // item isn't baseline aligned, there is no need to calculate a shared
  // baseline for the group.
  CHECK(!group_items.empty());
  if (!group_items[0]->IsBaselineAligned(grid_axis_direction)) {
    return shared_baseline;
  }

  for (const Member<GridItemData>& group_item : group_items) {
    // Subgrids don't contribute toward the contribution size of tracks. Thus,
    // they also shouldn't contribute toward the shared baseline size used to
    // compute item baseline shims during track sizing.
    if (group_item->MustConsiderGridItemsForSizing(grid_axis_direction)) {
      continue;
    }

    const SubgriddedItemData subgridded_item =
        group_item->is_subgridded_to_parent_grid
            ? sizing_subtree.LookupSubgriddedItemData(*group_item)
            : SubgriddedItemData(*group_item, &sizing_subtree.LayoutData(),
                                 GetConstraintSpace().GetWritingMode());
    const auto space_for_measure =
        CreateConstraintSpaceForMeasure(subgridded_item);
    const BoxStrut margins = ComputeMarginsFor(
        space_for_measure, group_item->node.Style(),
        group_item->BaselineWritingDirection(grid_axis_direction));
    const LayoutUnit extra_margin =
        GetExtraMarginForBaseline(margins, subgridded_item, grid_axis_direction,
                                  GetConstraintSpace().GetWritingMode());

    const LayoutResult* result = LayoutItemForMeasureWithFallback(
        sizing_subtree, group_item, space_for_measure, sizing_constraint);
    LogicalBoxFragment baseline_fragment(
        group_item->BaselineWritingDirection(grid_axis_direction),
        To<PhysicalBoxFragment>(result->GetPhysicalFragment()));
    const LayoutUnit item_baseline = GetLogicalBaseline(
        baseline_fragment, group_item->parent_grid_font_baseline,
        group_item->IsLastBaselineSpecified(grid_axis_direction));

    const LayoutUnit total_baseline = extra_margin + item_baseline;
    shared_baseline = std::max(shared_baseline, total_baseline);
  }
  return shared_baseline;
}

VirtualItems* GridLanesLayoutAlgorithm::BuildVirtualGridLanesItems(
    const GridLineResolver& line_resolver,
    const GridItems& grid_lanes_items,
    const bool needs_intrinsic_track_size,
    const wtf_size_t auto_repetition_count,
    wtf_size_t& start_offset) const {
  const auto& style = Style();
  const auto grid_axis_direction = style.GridLanesTrackSizingDirection();
  const bool is_for_columns = grid_axis_direction == kForColumns;

  wtf_size_t max_end_line;
  auto* virtual_item_results = MakeGarbageCollected<VirtualItems>();
  GridItems* virtual_items = virtual_item_results->items.Get();

  // If there is an auto-fit track definition, store what tracks it spans.
  const GridTrackList& track_list =
      is_for_columns ? style.GridTemplateColumns().GetTrackList()
                     : style.GridTemplateRows().GetTrackList();
  GridSpan auto_fit_span = GridSpan::IndefiniteGridSpan();
  if (!needs_intrinsic_track_size && track_list.HasAutoRepeater() &&
      track_list.RepeatType(track_list.AutoRepeatTrackIndex()) ==
          GridTrackRepeater::RepeatType::kAutoFit) {
    auto_fit_span = GridSpan::TranslatedDefiniteGridSpan(
        track_list.TrackCountBeforeAutoRepeat(),
        track_list.TrackCountBeforeAutoRepeat() + auto_repetition_count);
  }

  wtf_size_t unplaced_item_span_count = 0;

  // Store the item groups in `virtual_item_results` so that the virtual item
  // contributions can be computed from those groups after track initialization.
  GridLanesItemGroups& item_groups = virtual_item_results->item_groups =
      Node().CollectItemGroups(line_resolver, grid_lanes_items, max_end_line,
                               start_offset, unplaced_item_span_count);

  for (auto& item_group_ptr : item_groups) {
    GridLanesItemGroup& item_group = *item_group_ptr;
    const auto& group_items = item_group.items;
    const auto& group_properties = item_group.properties;

    auto* virtual_item = MakeGarbageCollected<GridItemData>();

    // Share the same contribution size as that stored on the item group.
    // Each virtual item created from the same group will share the same
    // contribution sizes.The actual contribution measurements will happen at a
    // later stage after track initialization.
    virtual_item->contribution_sizes = item_group.contribution_sizes;

    GridSpan span = group_properties.Span();
    wtf_size_t span_size = span.SpanSize();
    CHECK_GT(span_size, 0u);

    // Copy baseline alignment properties from the first item in the group,
    // since all items in a group have the same baseline-sharing group.
    if (is_for_columns) {
      virtual_item->column_alignment = group_items[0]->column_alignment;
      virtual_item->column_baseline_group =
          group_items[0]->column_baseline_group;
    } else {
      virtual_item->row_alignment = group_items[0]->row_alignment;
      virtual_item->row_baseline_group = group_items[0]->row_baseline_group;
    }

    // If `needs_intrinsic_track_size` is true, that means we have a repeat()
    // track definition with an intrinsic sized track(s). The current track
    // sizing pass is used to find the track size to apply to the intrinsic
    // sized track(s). Ignore item placement as part of this pass, and apply all
    // items in every position, regardless of explicit placement [1].
    //
    // [1] https://www.w3.org/TR/css-grid-3/#masonry-intrinsic-repeat
    if (span.IsIndefinite() || needs_intrinsic_track_size) {
      auto PlaceItemInEveryPosition = [&](GridSpan& item_span) {
        while (item_span.EndLine() < max_end_line) {
          auto* item_copy = MakeGarbageCollected<GridItemData>(*virtual_item);
          item_copy->resolved_position.SetSpan(item_span, grid_axis_direction);
          virtual_items->Append(item_copy);

          // `Translate` will move the span to the start and end of the next
          // line, allowing us to "slide" over the entire implicit grid.
          item_span.Translate(1);

          // Per the auto-fit heuristic, don't add auto placed items to
          // tracks within the auto-fit range that are greater than the
          // total span count of auto placed items.
          //
          // https://drafts.csswg.org/css-grid-3/#repeat-auto-fit
          if (!auto_fit_span.IsIndefinite()) {
            while (item_span.Intersects(auto_fit_span) &&
                   item_span.EndLine() > unplaced_item_span_count) {
              item_span.Translate(1);
            }
          }
        }
      };

      // If `needs_intrinsic_track_size` is true, that means we have a repeat()
      // track definition with an intrinsic sized track(s). The current track
      // sizing pass is used to find the track size to apply to the intrinsic
      // sized track(s). During this pass, we need to use the growth limit as
      // the track size for intrinsic tracks. However, the growth limit is
      // stored within a Grid set. To enable this look up, we create a
      // single-span virtual item that has zero contribution sizes, and place it
      // in every position. This guarantees we have one track per set, allowing
      // us to look up the growth limit for each track quickly and accurately.
      //
      // [1] https://www.w3.org/TR/css-grid-3/#masonry-intrinsic-repeat
      if (needs_intrinsic_track_size && virtual_items->IsEmpty()) {
        auto* item_copy = MakeGarbageCollected<GridItemData>(*virtual_item);
        GridSpan single_span = GridSpan::TranslatedDefiniteGridSpan(0, 1);
        virtual_item->ResetContributionSizes();
        PlaceItemInEveryPosition(single_span);

        if (single_span.EndLine() <= max_end_line) {
          virtual_item->resolved_position.SetSpan(single_span,
                                                  grid_axis_direction);
          virtual_items->Append(virtual_item);
        }
        virtual_item = item_copy;
      }

      // For groups of items that are auto-placed, we need to create
      // copies of the virtual item and place them at each possible start
      // line. At the end of the loop below, `span` will be located at the
      // last start line, which should be the position of the last copy
      // appended to `virtual_items`.
      span = GridSpan::TranslatedDefiniteGridSpan(0, span.SpanSize());
      PlaceItemInEveryPosition(span);
    }

    DCHECK(span.IsTranslatedDefinite());
    if (span.EndLine() <= max_end_line) {
      virtual_item->resolved_position.SetSpan(span, grid_axis_direction);
      virtual_items->Append(virtual_item);
    }
  }
  return virtual_item_results;
}

void GridLanesLayoutAlgorithm::MeasureVirtualGridLanesItems(
    const GridSizingSubtree& sizing_subtree,
    SizingConstraint sizing_constraint,
    bool needs_intrinsic_track_size) const {
  const auto grid_axis_direction = Style().GridLanesTrackSizingDirection();
  const bool is_for_columns = grid_axis_direction == kForColumns;
  auto& layout_data = sizing_subtree.LayoutData();
  const auto writing_mode = GetConstraintSpace().GetWritingMode();

  for (const Member<GridLanesItemGroup>& group :
       sizing_subtree.GetVirtualItemGroups()) {
    DCHECK(group->contribution_sizes);
    auto* contribution_sizes = group->contribution_sizes.Get();

    // Per the spec, https://www.w3.org/TR/css-grid-3/#track-sizing-performance,
    // "determine the baselines of the virtual grid item by placing all of its
    // items into a single hypothetical grid track and finding their shared
    // baseline(s) and shims. Increase the group's intrinsic size contributions
    // accordingly." Stashed on `contribution_sizes` so all virtual items
    // produced from this group observe it via their shared `Member<>` pointer
    // (e.g. for the per-track baseline loop later).
    const LayoutUnit shared_baseline = ComputeSharedBaselineForGroup(
        sizing_subtree, group->items, grid_axis_direction, sizing_constraint);
    contribution_sizes->SetSharedBaseline(shared_baseline);

    for (const Member<GridItemData>& group_item : group->items) {
      GridItemData& item_data = *group_item;

      // Per https://drafts.csswg.org/css-grid-2/#subgrid-size-contribution,
      // "the subgrid itself acts as if it was completely empty for track sizing
      // purposes in the subgridded dimension."
      if (item_data.MustConsiderGridItemsForSizing(grid_axis_direction)) {
        continue;
      }

      const BlockNode& item_node = item_data.node;
      const SubgriddedItemData subgridded_item =
          item_data.is_subgridded_to_parent_grid
              ? sizing_subtree.LookupSubgriddedItemData(item_data)
              : SubgriddedItemData(item_data, &layout_data, writing_mode);
      const auto space = CreateConstraintSpaceForMeasure(subgridded_item);
      const ComputedStyle& item_style = item_node.Style();

      const bool use_item_inline_contribution =
          is_for_columns == item_data.is_parallel_with_root_grid;

      // For subgridded items, account for that subgrid's accumulated start/end
      // extra margins and gutter-size delta. The surrounding subgrid is treated
      // as empty in the grid-lanes' subgridded axis, so its contribution shows
      // up here on its subgridded items to ensure tracks can accommodate the
      // subgrid's contribution accumulated along with its item contributions.
      //
      // For items with definite placement, apply the surrounding subgrid's
      // edge extra margins at its known start/end set indices. For auto-placed
      // subgridded items, the placement isn't known yet, so apply the
      // largest possible per-track contribution to all tracks.
      LayoutUnit subgrid_extra_margin;
      if (item_data.is_subgridded_to_parent_grid) {
        const auto& parent_subgrid_track_collection =
            is_for_columns ? subgridded_item.Columns(writing_mode)
                           : subgridded_item.Rows(writing_mode);
        if (item_data.is_auto_placed) {
          subgrid_extra_margin = LargestAutoPlacedSubgridContribution(
              parent_subgrid_track_collection.StartExtraMargin(),
              parent_subgrid_track_collection.EndExtraMargin(),
              parent_subgrid_track_collection.AccumulatedGutterSizeDelta(),
              parent_subgrid_track_collection.GetSetCount());
        } else {
          const auto& [begin_set_index, end_set_index] =
              subgridded_item->SetIndices(
                  parent_subgrid_track_collection.Direction());
          subgrid_extra_margin =
              parent_subgrid_track_collection.StartExtraMargin(
                  begin_set_index) +
              parent_subgrid_track_collection.EndExtraMargin(end_set_index);
        }
      }

      const BoxStrut margins =
          ComputeMarginsFor(space, item_style, GetConstraintSpace());
      const LayoutUnit margin_sum =
          (is_for_columns ? margins.InlineSum() : margins.BlockSum()) +
          subgrid_extra_margin;

      MinMaxSizes min_max_contribution;
      LayoutUnit baseline_shim;
      if (use_item_inline_contribution) {
        // The min/max contribution may depend on the block-size of the
        // grid-area: <div id="target" style="height: 200px; width: 600px;">
        //   <div style="display: inline-grid-lanes; width: min-content;
        //   grid-template-rows: auto; height: 100%;">
        //     <canvas width=60 height=60 style="height: 100%;"></canvas>
        //   </div>
        // </div>
        // <script>
        //   document.body.offsetTop;
        //   document.getElementById('target').style.height = '100px';
        // </script>
        // Mark the item as dependent on the block size in these cases; if the
        // block size changes, we'll need to re-run min/max calculations to get
        // the correct contribution from this item.
        auto MinMaxSizesFunc = [&](SizeType type) -> MinMaxSizesResult {
          if (item_data.IsSubgrid()) {
            const GridSizingSubtree& subgrid_sizing_subtree =
                sizing_subtree.SubgridSizingSubtree(item_data);
            if (subgrid_sizing_subtree.LayoutData().IsSubgridWithStandaloneAxis(
                    kForColumns)) {
              return To<GridNode>(item_node).ComputeSubgridMinMaxSizes(
                  subgrid_sizing_subtree, space);
            }
            return MinMaxSizesResult();
          }
          return item_node.ComputeMinMaxSizes(
              item_style.GetWritingMode(), type, space,
              MinMaxSizesInput::UnconstrainedUntriaged());
        };
        const MinMaxSizesResult result =
            ComputeMinAndMaxContentContributionForSelf(item_node, space,
                                                       MinMaxSizesFunc);
        if (result.depends_on_block_constraints) {
          item_data.is_sizing_dependent_on_block_size = true;
          sizing_subtree.SetHasBlockSizeDependentGridItem();
        }
        min_max_contribution = result.sizes;

        if (item_data.IsBaselineAligned(grid_axis_direction)) {
          const LayoutUnit extra_margin = GetExtraMarginForBaseline(
              ComputeMarginsFor(
                  space, item_style,
                  item_data.BaselineWritingDirection(grid_axis_direction)),
              subgridded_item, grid_axis_direction,
              GetConstraintSpace().GetWritingMode());

          const LayoutUnit min_shim = CalculateSynthesizedBaselineShim(
              item_data, min_max_contribution.min_size, grid_axis_direction,
              shared_baseline, extra_margin);
          min_max_contribution.min_size += min_shim;

          const LayoutUnit max_shim = CalculateSynthesizedBaselineShim(
              item_data, min_max_contribution.max_size, grid_axis_direction,
              shared_baseline, extra_margin);
          min_max_contribution.max_size += max_shim;

          baseline_shim = std::max(min_shim, max_shim);
        }
      } else {
        // This is the orthogonal item case: the item contributes its block
        // size to the grid (column) axis. That block size is measured against
        // the subgrid's standalone (row) axis, which is itself resolved from
        // the column tracks. Mark as dependent on block size similar to Grid.
        if (is_for_columns && !item_data.IsSubgrid()) {
          item_data.is_sizing_dependent_on_block_size = true;
          sizing_subtree.SetHasBlockSizeDependentGridItem();
        }

        LayoutUnit block_contribution = ComputeGridLanesItemBlockContribution(
            sizing_subtree, grid_axis_direction, sizing_constraint, space,
            &item_data, needs_intrinsic_track_size, shared_baseline,
            baseline_shim);
        min_max_contribution =
            MinMaxSizes(block_contribution, block_contribution);
      }

      // Keep track of special item contributions for intrinsic minimums. This
      // logic can depend on the tracks the item spans, so store three different
      // contributions - one assuming that the items are spanning such tracks,
      // and two assuming they aren't (one that may need to be clamped and one
      // that doesn't), so that later we can choose one or the other depending
      // on the tracks the virtual item spans. If a contribution may need to be
      // clamped, `maybe_clamp` will be set to true. See
      // https://drafts.csswg.org/css-grid/#min-size-auto for more details.
      auto subgrid_minmax_sizes = [&]() -> MinMaxSizesResult {
        CHECK(item_data.IsSubgrid());
        const GridSizingSubtree& subgrid_sizing_subtree =
            sizing_subtree.SubgridSizingSubtree(item_data);
        if (subgrid_sizing_subtree.LayoutData().IsSubgridWithStandaloneAxis(
                kForColumns)) {
          return To<GridNode>(item_node).ComputeSubgridMinMaxSizes(
              subgrid_sizing_subtree, space);
        }
        return MinMaxSizesResult();
      };

      bool maybe_clamp = false;
      LayoutUnit contribution_assuming_tracks =
          CalculateIntrinsicMinimumContribution(
              use_item_inline_contribution,
              /*special_spanning_criteria=*/true,
              [&]() { return min_max_contribution.min_size; },
              [&]() { return min_max_contribution.max_size; },
              subgrid_minmax_sizes, space, &item_data, maybe_clamp);
      // If we assume we are spanning tracks that force us to use the automatic
      // min size, we will never need to clamp the value returned here. As such,
      // `maybe_clamp` should never be true if `special_spanning_criteria` is
      // true.
      CHECK(!maybe_clamp);

      // It is ok to use the same `maybe_clamp` var here since the previous call
      // will never produce clamping, and the next call is the one we care about
      // potentially clamping.
      LayoutUnit contribution_ignoring_tracks =
          CalculateIntrinsicMinimumContribution(
              use_item_inline_contribution,
              /*special_spanning_criteria=*/false,
              [&]() { return min_max_contribution.min_size; },
              [&]() { return min_max_contribution.max_size; },
              subgrid_minmax_sizes, space, &item_data, maybe_clamp);

      // Add the margin sum to all contribution sizes.
      auto AdjustItemContribution = [&](LayoutUnit& contribution_size) {
        contribution_size += margin_sum;
        contribution_size.ClampNegativeToZero();
      };
      AdjustItemContribution(min_max_contribution.min_size);
      AdjustItemContribution(min_max_contribution.max_size);
      AdjustItemContribution(contribution_ignoring_tracks);
      AdjustItemContribution(contribution_assuming_tracks);

      // Store the different contribution sizes on the virtual items to be used
      // later during track sizing.
      contribution_sizes->EncompassContributionSize(min_max_contribution);
      contribution_sizes->EncompassIntrinsicMinAssumingTrackPlacement(
          contribution_assuming_tracks);
      if (maybe_clamp) {
        contribution_sizes->EncompassIntrinsicMinIgnoringTrackPlacement(
            contribution_ignoring_tracks);

        const auto border_padding = ComputeBorders(space, item_node) +
                                    ComputePadding(space, item_style);
        const auto border_padding_sum = use_item_inline_contribution
                                            ? border_padding.InlineSum()
                                            : border_padding.BlockSum();

        contribution_sizes->EncompassMinClampSize(
            margin_sum + border_padding_sum + baseline_shim);
      } else {
        contribution_sizes
            ->EncompassIntrinsicMinIgnoringTrackPlacementUnclamped(
                contribution_ignoring_tracks);
      }
    }
  }

  // Build per-track shared baselines from all virtual item copies. Each
  // copy's `group_shared_baseline` is set to the maximum baseline across
  // its item group. Here, we take the max across all copies for each track,
  // so the track ends up with the largest baseline from any group.
  //
  // Note: these track baselines are specific to this track sizing phase --
  // they are derived from virtual items and used to compute baseline shims
  // for intrinsic track sizing. Later, in `ComputeBaselineAlignment`, track
  // baselines are reset and recomputed from actual item placements.
  auto& track_collection = layout_data.SizingCollection(grid_axis_direction);
  if (layout_data.HasBaselines(grid_axis_direction) &&
      track_collection.HasNonDefiniteTrack()) {
    for (auto& virtual_item : sizing_subtree.GetVirtualItems()) {
      if (!virtual_item.IsBaselineAligned(grid_axis_direction)) {
        continue;
      }
      SetTrackBaseline(virtual_item, grid_axis_direction,
                       virtual_item.contribution_sizes->group_shared_baseline,
                       layout_data);
    }
  }
}

LayoutUnit
GridLanesLayoutAlgorithm::ComputeIntrinsicBlockSizeIgnoringChildren() {
  // First check if we've overridden the intrinsic block size.
  LayoutUnit override_intrinsic_block_size =
      Node().OverrideIntrinsicContentBlockSize();
  if (override_intrinsic_block_size == kIndefiniteSize) {
    if (Style().GridLanesTrackSizingDirection() != kForColumns) {
      // If we are in rows, we can use the grid-axis size as our block size.
      const auto grid_axis_direction = Style().GridLanesTrackSizingDirection();
      GridItems* grid_items = nullptr;
      const GridLayoutSubtree* layout_subtree =
          GetConstraintSpace().GetGridLayoutSubtree();
      if (!layout_subtree) {
        layout_subtree = ComputeGridLanesGeometry(
            SizingConstraint::kLayout,
            /*should_apply_inline_size_containment=*/true, &grid_items);
      }

      const GridLayoutData* layout_data = layout_subtree->LayoutData();
      const auto& track_collection = grid_axis_direction == kForColumns
                                         ? layout_data->Columns()
                                         : layout_data->Rows();
      override_intrinsic_block_size = track_collection.CalculateSetSpanSize();
    } else {
      // If we are in columns, the block size should just be the size of an
      // empty container.
      override_intrinsic_block_size = LayoutUnit();
    }
  }
  return override_intrinsic_block_size + BorderScrollbarPadding().BlockSum();
}

const LayoutResult* GridLanesLayoutAlgorithm::LayoutItemForMeasureWithFallback(
    const GridSizingSubtree& sizing_subtree,
    GridItemData* grid_lanes_item,
    const ConstraintSpace& space_for_measure,
    SizingConstraint sizing_constraint) const {
  if (space_for_measure.AvailableSize().inline_size == kIndefiniteSize) {
    // If we are orthogonal virtual item, resolving against an indefinite
    // size, set our inline size to our max-content contribution.
    const MinMaxSizesResult min_max_sizes_result =
        ComputeMinAndMaxContentContributionForSelf(
            grid_lanes_item->node, space_for_measure,
            MinMaxSizesInput::UnconstrainedUntriaged());
    // The min/max contribution may depend on the block-size of the
    // grid-area: <div id="target" style="height: 200px; width: 600px;">
    //   <div style="display: inline-grid-lanes; width: min-content;
    //   grid-template-clumns: auto; height: 100%;">
    //     <canvas width=60 height=60 style="height: 100%;"></canvas>
    //   </div>
    // </div>
    // <script>
    //   document.body.offsetTop;
    //   document.getElementById('target').style.height = '100px';
    // </script>
    // Mark `grid_lanes_item` as dependent on the block size in these cases; if
    // the block size changes, we'll need to re-run min/max calculations to get
    // the correct contribution from this item.
    if (min_max_sizes_result.depends_on_block_constraints) {
      grid_lanes_item->is_sizing_dependent_on_block_size = true;
      sizing_subtree.SetHasBlockSizeDependentGridItem();
    }
    const MinMaxSizes sizes = min_max_sizes_result.sizes;
    const SubgriddedItemData subgridded_item =
        grid_lanes_item->is_subgridded_to_parent_grid
            ? sizing_subtree.LookupSubgriddedItemData(*grid_lanes_item)
            : SubgriddedItemData(*grid_lanes_item, &sizing_subtree.LayoutData(),
                                 GetConstraintSpace().GetWritingMode());
    const auto fallback_space = CreateConstraintSpaceForMeasure(
        subgridded_item, /*opt_fixed_inline_size=*/sizes.max_size);
    return LayoutGridItemForMeasure(*grid_lanes_item, fallback_space,
                                    sizing_constraint);
  }
  return LayoutGridItemForMeasure(*grid_lanes_item, space_for_measure,
                                  sizing_constraint);
}

// TODO(almaher): Eventually look into consolidating repeated code with
// GridLayoutAlgorithm::ContributionSizeForGridItem().
LayoutUnit GridLanesLayoutAlgorithm::ComputeGridLanesItemBlockContribution(
    const GridSizingSubtree& sizing_subtree,
    GridTrackSizingDirection track_direction,
    SizingConstraint sizing_constraint,
    const ConstraintSpace space_for_measure,
    GridItemData* grid_lanes_item,
    const bool needs_intrinsic_track_size,
    LayoutUnit shared_baseline,
    LayoutUnit& baseline_shim) const {
  DCHECK(grid_lanes_item);

  // TODO(ikilpatrick): We'll need to record if any child used an indefinite
  // size for its contribution, such that we can then do the 2nd pass on the
  // track-sizing algorithm.

  // TODO(ikilpatrick): This should try and skip layout when possible. Notes:
  //  - We'll need to do a full layout for tables.
  //  - We'll need special logic for replaced elements.
  //  - We'll need to respect the aspect-ratio when appropriate.

  const LayoutResult* result = LayoutItemForMeasureWithFallback(
      sizing_subtree, grid_lanes_item, space_for_measure, sizing_constraint);

  LogicalBoxFragment baseline_fragment(
      grid_lanes_item->BaselineWritingDirection(track_direction),
      To<PhysicalBoxFragment>(result->GetPhysicalFragment()));

  if (grid_lanes_item->IsBaselineAligned(track_direction)) {
    const LayoutUnit baseline = GetLogicalBaseline(
        baseline_fragment, grid_lanes_item->parent_grid_font_baseline,
        grid_lanes_item->IsLastBaselineSpecified(track_direction));
    const SubgriddedItemData subgridded_item =
        grid_lanes_item->is_subgridded_to_parent_grid
            ? sizing_subtree.LookupSubgriddedItemData(*grid_lanes_item)
            : SubgriddedItemData(*grid_lanes_item, &sizing_subtree.LayoutData(),
                                 GetConstraintSpace().GetWritingMode());

    const LayoutUnit extra_margin = GetExtraMarginForBaseline(
        ComputeMarginsFor(
            space_for_measure, grid_lanes_item->node.Style(),
            grid_lanes_item->BaselineWritingDirection(track_direction)),
        subgridded_item, track_direction,
        GetConstraintSpace().GetWritingMode());
    baseline_shim = shared_baseline - baseline - extra_margin;
    return baseline_fragment.BlockSize() + baseline_shim;
  }

  return baseline_fragment.BlockSize();
}

GridSizingTree GridLanesLayoutAlgorithm::ComputeGridLanesSizingTree(
    SizingConstraint sizing_constraint,
    bool should_apply_inline_size_containment,
    GridItems** grid_items,
    HeapVector<Member<LayoutBox>>* opt_oof_children,
    LayoutUnit* out_total_intrinsic_block_size) {
  CHECK(grid_items);
  // Grid-lanes subgrids are handled by `PrepareGridLanesSubgridItems` and must
  // not call this method.
  CHECK(!GetConstraintSpace().GetGridLayoutSubtree());

  GridSizingTree sizing_tree;

  bool needs_intrinsic_track_size = false;
  bool needs_additional_pass = false;
  ComputeSizingTreeInGridAxis(
      sizing_constraint, should_apply_inline_size_containment, &sizing_tree,
      needs_intrinsic_track_size, opt_oof_children, &needs_additional_pass);

  // We have a repeat() track definition with an intrinsic sized track(s). The
  // previous track sizing pass was used to find the track size to apply
  // to the intrinsic sized track(s). Retrieve that value(s), and re-run track
  // sizing to get the correct number of automatic repetitions for the
  // repeat() definition.
  //
  // https://www.w3.org/TR/css-grid-3/#masonry-intrinsic-repeat
  if (needs_intrinsic_track_size) {
    CalculateIntrinsicTrackSizes(sizing_tree);
    ComputeSizingTreeInGridAxis(
        sizing_constraint, should_apply_inline_size_containment, &sizing_tree,
        needs_intrinsic_track_size, /*opt_oof_children=*/nullptr,
        &needs_additional_pass);
  }

  const auto& container_style = Style();
  const auto grid_axis_direction =
      container_style.GridLanesTrackSizingDirection();

  const bool applies_auto_min_size =
      !container_style.AspectRatio().IsAuto() &&
      !container_style.IsOverflowValueScrollableBlock() &&
      container_style.LogicalMinHeight().HasAuto();

  if (grid_axis_direction == kForRows) {
    auto& track_collection =
        sizing_tree.LayoutData().SizingCollection(kForRows);

    // For row grid-lanes, capture `out_total_intrinsic_block_size` before any
    // additional layout pass that may change the track sizes. This preserves
    // the pre-re-run value so the container height is not affected by the
    // re-run, matching grid behavior.
    if (out_total_intrinsic_block_size &&
        !sizing_tree.GetGridItems().IsEmpty()) {
      *out_total_intrinsic_block_size = track_collection.CalculateSetSpanSize();
    }

    if (grid_lanes_available_size_.block_size == kIndefiniteSize ||
        applies_auto_min_size) {
      const auto& constraint_space = GetConstraintSpace();
      LayoutUnit intrinsic_block_size =
          track_collection.CalculateSetSpanSize() +
          BorderScrollbarPadding().BlockSum();
      intrinsic_block_size = ClampIntrinsicBlockSize(
          constraint_space, Node(), GetBreakToken(), BorderScrollbarPadding(),
          intrinsic_block_size);

      const LayoutUnit block_size = ComputeBlockSizeForFragment(
          constraint_space, Node(), BorderPadding(), intrinsic_block_size,
          container_builder_.InlineSize());

      grid_lanes_available_size_.block_size =
          grid_lanes_min_available_size_.block_size =
              grid_lanes_max_available_size_.block_size =
                  (block_size - BorderScrollbarPadding().BlockSum())
                      .ClampNegativeToZero();

      needs_additional_pass |= NeedsAdditionalLayoutPass(
          container_style, constraint_space, Node(), BorderPadding(),
          track_collection, container_builder_.InlineSize());

      if (!needs_additional_pass &&
          container_style.AlignContent() !=
              ComputedStyleInitialValues::InitialAlignContent()) {
        // After resolving the block-size, if we don't need to rerun the track
        // sizing algorithm, simply apply any content alignment to its rows.
        auto first_set_geometry =
            GridTrackSizingAlgorithm::ComputeFirstSetGeometry(
                track_collection, container_style, grid_lanes_available_size_,
                BorderScrollbarPadding());
        track_collection.FinalizeSetsGeometry(first_set_geometry.start_offset,
                                              first_set_geometry.gutter_size);
      }
    }
  }

  // For column grid-lanes, if any subgrid in the tree has an indefinite
  // standalone-axis track collection, run an additional pass over the grid
  // (column) axis only. During the first pass the subgrids' standalone-axis
  // sizes are unresolved, so item measurements that feed into the column
  // sizing algorithm are inaccurate, which can result in incorrect track sizes.
  //
  // The same applies to a grid-lanes subgrid whose stacking-axis constraint is
  // initially indefinite: resolving it can change block-size-dependent column
  // contributions.
  const bool needs_additional_pass_for_column_subtree =
      grid_axis_direction == kForColumns &&
      sizing_tree.HasSubgridWithIndefiniteAxis() &&
      sizing_tree.HasBlockSizeDependentGridItem();

  if (needs_additional_pass || needs_additional_pass_for_column_subtree) {
    // TODO(layout-dev): The auto-repeat count is preserved from the first
    // pass. Recomputing it here would require re-running
    // `ComputeSizingTreeInGridAxis`, which is expensive and rarely needed,
    // though we could end up with potentially more allowed repetitions
    // after percentages are properly resolved.
    InitializeTrackSizes(
        &sizing_tree,
        /*only_for_grid_axis=*/needs_additional_pass_for_column_subtree);
    const auto sizing_subtree = GridSizingSubtree(&sizing_tree);
    CompleteTrackSizingAlgorithmInStandaloneAxis(sizing_subtree,
                                                 sizing_constraint);
    MeasureVirtualGridLanesItems(sizing_subtree, sizing_constraint,
                                 /*needs_intrinsic_track_size=*/false);
    CompleteTrackSizingAlgorithm(
        sizing_constraint, &sizing_tree,
        /*needs_intrinsic_track_size=*/false,
        /*only_for_grid_axis=*/needs_additional_pass_for_column_subtree);
  }

  if (sizing_constraint == SizingConstraint::kLayout) {
    // Resolve deferred nested-subgrid baselines bottom-up so that each subgrid
    // sees finalized children before the final top-down alignment reads them.
    if (sizing_tree.HasDeferredSubgridBaseline()) {
      ForEachSubgrid</*skip_grid_lanes_subgrids=*/true>(
          GridSizingSubtree(&sizing_tree), *this,
          [&](const GridLayoutAlgorithm& subgrid_algorithm,
              const GridSizingSubtree& subgrid_subtree,
              const SubgriddedItemData& /*subgrid_data*/) {
            subgrid_algorithm.ResolveBaselinesInStandaloneAxes(
                subgrid_subtree, &sizing_tree, SizingConstraint::kLayout,
                /*is_measure_after_layout=*/true);
          });
    }

    if (sizing_tree.HasBaselines()) {
      CompleteFinalBaselineAlignment(&sizing_tree);
    }
  }

  auto& sizing_collection =
      sizing_tree.LayoutData().SizingCollection(grid_axis_direction);
  sizing_tree.LayoutData().SetTrackCollection(
      MakeGarbageCollected<GridLayoutTrackCollection>(sizing_collection));

  *grid_items = &sizing_tree.GetGridItems();
  return sizing_tree;
}

GridLayoutSubtree* GridLanesLayoutAlgorithm::ComputeGridLanesGeometry(
    SizingConstraint sizing_constraint,
    bool should_apply_inline_size_containment,
    GridItems** grid_items,
    HeapVector<Member<LayoutBox>>* opt_oof_children,
    LayoutUnit* out_total_intrinsic_block_size) {
  GridSizingTree sizing_tree = ComputeGridLanesSizingTree(
      sizing_constraint, should_apply_inline_size_containment, grid_items,
      opt_oof_children, out_total_intrinsic_block_size);
  return MakeGarbageCollected<GridLayoutSubtree>(sizing_tree.FinalizeTree());
}

GridItems* GridLanesLayoutAlgorithm::PrepareGridLanesSubgridItems(
    bool should_apply_inline_size_containment,
    HeapVector<Member<LayoutBox>>* opt_oof_children,
    LayoutUnit* out_total_intrinsic_block_size) {
  const auto* layout_subtree = GetConstraintSpace().GetGridLayoutSubtree();
  CHECK(layout_subtree);

  auto& layout_data = *layout_subtree->LayoutData();
  const auto grid_axis_direction = Style().GridLanesTrackSizingDirection();
  DCHECK(layout_data.HasSubgriddedAxis(grid_axis_direction));
  if (out_total_intrinsic_block_size && grid_axis_direction == kForRows) {
    *out_total_intrinsic_block_size = layout_data.Rows().CalculateSetSpanSize();
  }

  if (should_apply_inline_size_containment) {
    return MakeGarbageCollected<GridItems>();
  }

  const auto& node = Node();
  bool must_invalidate_placement_cache = false;
  auto* grid_items = node.ConstructGridItems(
      node.CachedLineResolver(), &must_invalidate_placement_cache,
      /*parent_is_auto_placed=*/false, opt_oof_children);
  DCHECK(!must_invalidate_placement_cache)
      << "We shouldn't need to invalidate the placement cache if we relied "
         "on the cached line resolver; it must produce the same placement.";
  return grid_items;
}

void GridLanesLayoutAlgorithm::BuildSizingCollection(
    GridTrackSizingDirection track_direction,
    const GridLineResolver& line_resolver,
    GridItems& grid_items,
    GridLayoutData& layout_data,
    SizingConstraint sizing_constraint,
    bool needs_intrinsic_track_size,
    VirtualItems** opt_virtual_items) const {
  CHECK(opt_virtual_items);
  const auto& style = Style();
  const auto grid_axis_direction = style.GridLanesTrackSizingDirection();

  // Grid-lanes only has tracks in the grid axis; the stacking axis is a no-op.
  if (track_direction != grid_axis_direction) {
    return;
  }

  wtf_size_t start_offset = 0;
  *opt_virtual_items = BuildVirtualGridLanesItems(
      line_resolver, grid_items, needs_intrinsic_track_size,
      line_resolver.AutoRepetitions(grid_axis_direction), start_offset);

  // Cache placement data. This is used for DevTools inspector highlighting and
  // also to access the computed auto repetitions in
  // `CalculateIntrinsicTrackSizes`.
  GridPlacementData placement_data(line_resolver);
  if (grid_axis_direction == kForColumns) {
    placement_data.column_start_offset = start_offset;
  } else {
    placement_data.row_start_offset = start_offset;
  }
  To<LayoutGridLanes>(Node().GetLayoutBox())
      ->SetCachedPlacementData(std::move(placement_data));

  bool has_baseline_aligned_items = false;
  auto BuildRanges = [&]() {
    GridRangeBuilder range_builder(
        style, grid_axis_direction,
        line_resolver.AutoRepetitions(grid_axis_direction), start_offset);

    for (auto& virtual_item : *(*opt_virtual_items)->items) {
      auto& range_indices = virtual_item.RangeIndices(grid_axis_direction);
      const auto& span = virtual_item.Span(grid_axis_direction);

      range_builder.EnsureTrackCoverage(span.StartLine(), span.IntegerSpan(),
                                        &range_indices.begin,
                                        &range_indices.end);
      has_baseline_aligned_items |=
          virtual_item.IsBaselineSpecified(grid_axis_direction);
    }
    return range_builder.FinalizeRanges(needs_intrinsic_track_size);
  };

  layout_data.SetTrackCollection(
      MakeGarbageCollected<GridSizingTrackCollection>(
          BuildRanges(), grid_axis_direction,
          /*should_store_collapsed_track_indexes=*/true));
  if (has_baseline_aligned_items) {
    layout_data.CreateBaselines(grid_axis_direction);
  }
}

void GridLanesLayoutAlgorithm::InitializeTrackSizes(
    const GridSizingSubtree& sizing_subtree,
    const SubgriddedItemData& opt_subgrid_data,
    const std::optional<GridTrackSizingDirection>& opt_track_direction) const {
  const auto& style = Style();
  const auto grid_axis_direction = style.GridLanesTrackSizingDirection();
  if (opt_subgrid_data) {
    const auto stacking_size = grid_axis_direction == kForColumns
                                   ? grid_lanes_available_size_.block_size
                                   : grid_lanes_available_size_.inline_size;
    sizing_subtree.LayoutData().SetSubgridStackingAxisAvailableSize(
        stacking_size);
    // Column contributions can change when the stacking-axis size resolves.
    // Check both the computed size and its input constraint: intrinsic sizing
    // can supply a definite fallback size even if the input is indefinite.
    const auto& available_size = GetConstraintSpace().AvailableSize();
    const auto stacking_constraint = grid_axis_direction == kForColumns
                                         ? available_size.block_size
                                         : available_size.inline_size;
    if (stacking_size == kIndefiniteSize ||
        stacking_constraint == kIndefiniteSize) {
      sizing_subtree.SetSubgridHasIndefiniteAxis();
    }
  }
  // Grid-lanes has no tracks in its stacking axis, but descendant grid subgrids
  // may still have standalone tracks to initialize in this direction.
  if (opt_track_direction && *opt_track_direction != grid_axis_direction) {
    InitializeTrackSizesForEachSubgrid(sizing_subtree, *this,
                                       opt_track_direction);
    return;
  }

  auto& layout_data = sizing_subtree.LayoutData();

  InitializeTrackCollection(
      opt_subgrid_data, style, GetConstraintSpace(), BorderScrollbarPadding(),
      grid_lanes_available_size_, grid_axis_direction, &layout_data);

  // Items in an inherited grid axis need indices against the inherited tracks.
  if (layout_data.HasSubgriddedAxis(grid_axis_direction)) {
    for (auto& grid_item : sizing_subtree.GetGridItems()) {
      Node().ComputeSetIndicesForSubgrid(grid_item, layout_data);
    }
  } else {
    auto& track_collection = layout_data.SizingCollection(grid_axis_direction);

    // Allocate the major/minor baseline vectors now that we know the set count.
    if (layout_data.HasBaselines(grid_axis_direction)) {
      layout_data.ResetBaselines(grid_axis_direction,
                                 track_collection.GetSetCount());
    }

    if (track_collection.HasNonDefiniteTrack()) {
      GridTrackSizingAlgorithm::CacheGridItemsProperties(
          track_collection, &sizing_subtree.GetVirtualItems());

      track_collection.CacheInitializedSetsGeometry(
          (grid_axis_direction == kForColumns)
              ? BorderScrollbarPadding().inline_start
              : BorderScrollbarPadding().block_start);
    } else {
      // If all tracks have a definite size upfront, we can use the current set
      // sizes as the used track sizes (applying alignment, if present).
      auto first_set_geometry =
          GridTrackSizingAlgorithm::ComputeFirstSetGeometry(
              track_collection, style, grid_lanes_available_size_,
              BorderScrollbarPadding());

      track_collection.FinalizeSetsGeometry(first_set_geometry.start_offset,
                                            first_set_geometry.gutter_size);
    }

    // For a standalone grid axis, only subgrid items need indices here so that
    // `ForEachSubgrid` can create constraint spaces for them.
    for (auto& grid_item :
         sizing_subtree.GetGridItems().IncludeSubgriddedItems()) {
      if (grid_item.IsSubgrid()) {
        Node().ComputeSetIndicesForSubgrid(grid_item, layout_data);
      }
    }

    // Cache track span properties for subgrid items so that we know the track
    // properties for the tracks it spans (when explicitly placed). This is used
    // to determine if extra margin is needed to be added to those tracks.
    GridTrackSizingAlgorithm::CacheSubgridItemsProperties(
        track_collection, &sizing_subtree.GetGridItems(), grid_axis_direction);
  }

  // For each subgrid, initialize either both axes (when this is the initial
  // pass) or only the grid axis (when re-initializing between track sizing
  // passes so the already-sized standalone-axis tracks are preserved).
  InitializeTrackSizesForEachSubgrid(sizing_subtree, *this,
                                     opt_track_direction);
}

void GridLanesLayoutAlgorithm::InitializeTrackSizes(
    GridSizingTree* sizing_tree,
    bool only_for_grid_axis) const {
  InitializeTrackSizes(GridSizingSubtree(sizing_tree),
                       /*opt_subgrid_data=*/kNoSubgriddedItemData,
                       only_for_grid_axis
                           ? std::optional<GridTrackSizingDirection>(
                                 Style().GridLanesTrackSizingDirection())
                           : std::nullopt);
}

void GridLanesLayoutAlgorithm::CompleteTrackSizingAlgorithm(
    const GridSizingSubtree& sizing_subtree,
    const SubgriddedItemData& opt_subgrid_data,
    GridTrackSizingDirection track_direction,
    SizingConstraint sizing_constraint,
    bool* opt_needs_additional_pass,
    bool needs_intrinsic_track_size) const {
  const auto& style = Style();
  const auto grid_axis_direction = style.GridLanesTrackSizingDirection();
  if (opt_subgrid_data) {
    sizing_subtree.LayoutData().SetSubgridStackingAxisAvailableSize(
        grid_axis_direction == kForColumns
            ? grid_lanes_available_size_.block_size
            : grid_lanes_available_size_.inline_size);
  }
  if (track_direction == grid_axis_direction) {
    auto& layout_data = sizing_subtree.LayoutData();

    const bool has_non_definite_track =
        track_direction == kForColumns
            ? layout_data.Columns().HasNonDefiniteTrack()
            : layout_data.Rows().HasNonDefiniteTrack();

    if (has_non_definite_track) {
      if (layout_data.HasSubgriddedAxis(track_direction)) {
        // If we don't have a sizing collection for this axis, then we're in a
        // subgrid that must inherit the track collection of its parent.
        CHECK(opt_subgrid_data.IsSubgrid());

        // Refresh inherited tracks to pick up the parent's resolved sizes.
        layout_data.SetTrackCollection(CreateSubgridTrackCollection(
            opt_subgrid_data, style, GetConstraintSpace(),
            BorderScrollbarPadding(), GetGridAvailableSize(), track_direction));
      } else {
        ComputeUsedTrackSizes(sizing_subtree, sizing_constraint,
                              needs_intrinsic_track_size);

        auto& track_collection = layout_data.SizingCollection(track_direction);
        auto first_set_geometry =
            GridTrackSizingAlgorithm::ComputeFirstSetGeometry(
                track_collection, style, grid_lanes_available_size_,
                BorderScrollbarPadding());

        track_collection.FinalizeSetsGeometry(first_set_geometry.start_offset,
                                              first_set_geometry.gutter_size);
      }
    }
  }

  // Grid-lanes has no tracks in its stacking axis, but descendant grid subgrids
  // may still have standalone tracks to size in that direction.
  CompleteTrackSizingAlgorithmForEachSubgrid(sizing_subtree, *this,
                                             track_direction, sizing_constraint,
                                             opt_needs_additional_pass);
}

void GridLanesLayoutAlgorithm::CompleteTrackSizingAlgorithm(
    SizingConstraint sizing_constraint,
    GridSizingTree* sizing_tree,
    bool needs_intrinsic_track_size,
    bool only_for_grid_axis,
    bool* opt_needs_additional_pass) const {
  const auto sizing_subtree = GridSizingSubtree(sizing_tree);
  const auto grid_axis_direction = Style().GridLanesTrackSizingDirection();

  ValidateMinMaxSizesCache(Node(), sizing_subtree, grid_axis_direction);

  // Compute standalone-axis baselines for subgrids during track sizing, so
  // nested subgrid leaf baselines are available and deferred subgrid baselines
  // are flagged before the final alignment pass.
  if (sizing_tree->HasBaselines() && sizing_subtree.FirstChild()) {
    const GridLayoutTree* layout_tree = sizing_tree->FinalizeTree();
    for (auto track_direction : {kForColumns, kForRows}) {
      ComputeBaselineAlignmentForEachSubgrid(sizing_subtree, *this, layout_tree,
                                             track_direction,
                                             sizing_constraint);
    }
  }

  CompleteTrackSizingAlgorithm(
      sizing_subtree, /*opt_subgrid_data=*/kNoSubgriddedItemData,
      grid_axis_direction, sizing_constraint, opt_needs_additional_pass,
      needs_intrinsic_track_size);

  // A subgrid nested in grid-lanes only subgrids in the grid axis; its other
  // (standalone) axis also needs track sizing completion.
  //
  // When `only_for_grid_axis` is true we are in the column-lanes grid-axis
  // re-run pass: the standalone (row) axis has already been completed in
  // the first pass, so we only need to re-complete the grid (column) axis.
  // Otherwise complete both axes (columns before rows, matching
  // the grid convention).
  //
  // When the grid axis is rows, the subgrid's standalone (column) axis has
  // already been pre-sized, so we skip completing columns again here.
  if (!only_for_grid_axis && grid_axis_direction == kForColumns) {
    CompleteTrackSizingAlgorithmForEachSubgrid(sizing_subtree, *this, kForRows,
                                               sizing_constraint,
                                               opt_needs_additional_pass);
  }
}

void GridLanesLayoutAlgorithm::CompleteTrackSizingAlgorithmInStandaloneAxis(
    const GridSizingSubtree& sizing_subtree,
    SizingConstraint sizing_constraint) const {
  // Because columns are sized before rows in grid, we can size column
  // standalone tracks for subgrids before sizing the grid lanes tracks.
  // This allows us to to ensure those sizes are known before sizing the
  // related subgridded items so that they can be properly constrained
  // in both the subgridded and standalone axes.
  if (Style().GridLanesTrackSizingDirection() != kForRows) {
    return;
  }
  CompleteTrackSizingAlgorithmForEachSubgrid(
      sizing_subtree, *this, kForColumns, sizing_constraint,
      /*opt_needs_additional_pass=*/nullptr);
}

template <typename LayoutAlgorithmType>
void GridLanesLayoutAlgorithm::RebuildSubgridLayoutDataForResolvedPlacement(
    const GridItemData& subgrid_item,
    const GridLayoutData& parent_layout_data,
    const GridSizingSubtree& child_sizing_subtree,
    GridTrackSizingDirection subgrid_axis_direction,
    SizingConstraint sizing_constraint) const {
  CHECK(child_sizing_subtree);
  CHECK(child_sizing_subtree.LayoutData().HasSubgriddedAxis(
      subgrid_axis_direction));

  const SubgriddedItemData subgridded_item_data(
      subgrid_item, &parent_layout_data, GetConstraintSpace().GetWritingMode());
  const ConstraintSpace subgrid_space =
      CreateConstraintSpaceForLayout(subgridded_item_data);
  const FragmentGeometry subgrid_fragment_geometry =
      CalculateInitialFragmentGeometryForSubgrid(subgrid_item, subgrid_space,
                                                 child_sizing_subtree);

  const LayoutAlgorithmType subgrid_algorithm(
      {subgrid_item.node, subgrid_fragment_geometry, subgrid_space});

  // Rebuild inherited track collections and invalidate min/max caches for
  // this subgrid and all nested subgrids in its subtree.
  RebuildNestedSubgridLayoutData(subgridded_item_data, child_sizing_subtree,
                                 subgrid_algorithm, sizing_constraint);

  // Only grid subgrids of a grid-lanes container have a standalone axis to
  // re-size here; grid-lanes subgrids only have one grid axis, which will never
  // be a standalone axis.
  if (subgrid_item.node.IsGrid()) {
    const GridTrackSizingDirection standalone_axis_in_subgrid =
        OppositeDirection(subgrid_axis_direction);
    subgrid_algorithm.InitializeTrackSizes(
        child_sizing_subtree, subgridded_item_data, standalone_axis_in_subgrid);
    subgrid_algorithm.CompleteTrackSizingAlgorithm(
        child_sizing_subtree, subgridded_item_data, standalone_axis_in_subgrid,
        sizing_constraint, /*opt_needs_additional_pass=*/nullptr);
  }
}

GridLayoutSubtree*
GridLanesLayoutAlgorithm::RefreshSubgridInheritedTracksForResolvedPlacement(
    const GridItemData& subgrid_item,
    const GridLayoutData& parent_layout_data,
    GridLayoutSubtree* layout_subtree) const {
  CHECK(subgrid_item.node.IsGridLanes());
  const SubgriddedItemData subgridded_item_data(
      subgrid_item, &parent_layout_data, GetConstraintSpace().GetWritingMode());
  const ConstraintSpace subgrid_space =
      CreateConstraintSpaceForLayout(subgridded_item_data);
  const FragmentGeometry subgrid_fragment_geometry =
      CalculateInitialFragmentGeometryForSubgrid(subgrid_item, subgrid_space);
  const GridLanesLayoutAlgorithm subgrid_algorithm(
      {subgrid_item.node, subgrid_fragment_geometry, subgrid_space});
  const auto parent_direction = Style().GridLanesTrackSizingDirection();
  const auto inherited_direction =
      subgrid_item.RelativeDirectionInSubgrid(parent_direction);
  const auto border_scrollbar_padding =
      subgrid_algorithm.BorderScrollbarPadding();
  const auto available_size = subgrid_algorithm.GetGridAvailableSize();
  const auto& style = subgrid_item.node.Style();
  const auto& parent_tracks = parent_direction == kForColumns
                                  ? parent_layout_data.Columns()
                                  : parent_layout_data.Rows();
  const auto gutter_size = GridTrackSizingAlgorithm::CalculateGutterSize(
      style, available_size, inherited_direction, parent_tracks.GutterSize());
  const auto& old_data = *layout_subtree->LayoutData();
  const auto& old_tracks =
      inherited_direction == kForColumns ? old_data.Columns() : old_data.Rows();
  const bool has_matching_bsp =
      old_tracks.HasMatchingSubgridBorderScrollbarPadding(
          border_scrollbar_padding);
  // Reuse cached tracks when placement and ancestor geometry are unchanged
  // and the border/scrollbar/padding and gutter inputs still match.
  // Conservatively recheck margins because their resolved adjustments are not
  // cached and may change when the percentage-resolution size changes.
  if (!subgrid_item.is_auto_placed &&
      !layout_subtree->NeedsInheritedGeometryRefresh() &&
      !style.MayHaveMargin() && has_matching_bsp &&
      old_tracks.GutterSize() == gutter_size) {
    return layout_subtree;
  }

  auto* inherited_tracks = CreateSubgridTrackCollection(
      subgridded_item_data, style, subgrid_space, border_scrollbar_padding,
      available_size, inherited_direction);
  // Track equality excludes cached border/scrollbar/padding inputs. Update
  // those inputs even when the resulting geometry is unchanged, so later
  // refresh checks stay valid.
  if (!has_matching_bsp || *inherited_tracks != old_tracks) {
    auto* layout_data = MakeGarbageCollected<GridLayoutData>(old_data);
    layout_data->SetTrackCollection(inherited_tracks);
    return layout_subtree->CopyWithUpdatedRoot(layout_data);
  }
  return layout_subtree;
}

GridSizingTree
GridLanesLayoutAlgorithm::BuildSubgridSizingTreeForResolvedPlacement(
    const GridItemData& subgrid_item,
    const GridLayoutData& parent_layout_data,
    SizingConstraint sizing_constraint) const {
  CHECK(subgrid_item.node.IsGrid());
  const SubgriddedItemData subgridded_item_data(
      subgrid_item, &parent_layout_data, GetConstraintSpace().GetWritingMode());
  const ConstraintSpace subgrid_space =
      CreateConstraintSpaceForLayout(subgridded_item_data);
  const FragmentGeometry subgrid_fragment_geometry =
      CalculateInitialFragmentGeometryForSubgrid(subgrid_item, subgrid_space);
  const GridLayoutAlgorithm subgrid_algorithm(
      {subgrid_item.node, subgrid_fragment_geometry, subgrid_space});

  const bool needs_intrinsic_inline_size =
      sizing_constraint == SizingConstraint::kLayout &&
      subgrid_item.RelativeDirectionInSubgrid(
          Style().GridLanesTrackSizingDirection()) == kForRows;
  auto sizing_tree = BuildAndSizeSubgridSizingTree(
      subgrid_algorithm, subgridded_item_data, Node().CachedLineResolver(),
      needs_intrinsic_inline_size ? SizingConstraint::kMaxContent
                                  : sizing_constraint);

  if (needs_intrinsic_inline_size) {
    // Resolve shrink-to-fit inline geometry only after the new inherited rows
    // and descendant standalone columns are known. Keep this geometry immutable
    // while sizing the final subtree against the resolved inline size.
    std::optional<LayoutUnit> fixed_inline_size;
    if (subgrid_space.AvailableSize().inline_size == kIndefiniteSize) {
      // An orthogonal item's inline size can still be unconstrained. Match the
      // max-content fallback used when measuring grid-lanes items.
      fixed_inline_size =
          To<GridNode>(subgrid_item.node)
              .ComputeSubgridMinMaxSizes(GridSizingSubtree(&sizing_tree),
                                         subgrid_space)
              .sizes.max_size;
    }
    const auto resolved_space = CreateConstraintSpaceForLayout(
        subgridded_item_data, /*opt_layout_subtree=*/nullptr,
        /*containing_grid_area=*/nullptr,
        /*unavailable_block_size=*/LayoutUnit(),
        /*min_block_size_should_encompass_intrinsic_size=*/false,
        /*opt_child_block_offset=*/std::nullopt, fixed_inline_size);
    const auto resolved_fragment_geometry =
        CalculateInitialFragmentGeometryForSubgrid(
            subgrid_item, resolved_space, GridSizingSubtree(&sizing_tree));
    sizing_tree = BuildAndSizeSubgridSizingTree(
        GridLayoutAlgorithm(
            {subgrid_item.node, resolved_fragment_geometry, resolved_space}),
        subgridded_item_data, Node().CachedLineResolver(), sizing_constraint);
  }
  return sizing_tree;
}

void GridLanesLayoutAlgorithm::CompleteFinalBaselineAlignment(
    GridSizingTree* sizing_tree) {
  // TODO(almaher): Are auto placed subgrids getting the right baseline
  // computation if placed at the beginning of the container?
  ComputeBaselineAlignment(sizing_tree->FinalizeTree(),
                           GridSizingSubtree(sizing_tree));
}

void GridLanesLayoutAlgorithm::ComputeUsedTrackSizes(
    const GridSizingSubtree& sizing_subtree,
    SizingConstraint sizing_constraint,
    bool needs_intrinsic_track_size) const {
  const auto& style = Style();
  const auto grid_axis_direction = style.GridLanesTrackSizingDirection();
  auto& track_collection =
      sizing_subtree.LayoutData().SizingCollection(grid_axis_direction);

  AccommodateSubgridExtraMargins(sizing_subtree, track_collection,
                                 grid_axis_direction);

  const GridTrackSizingAlgorithm track_sizing_algorithm(
      style, grid_lanes_available_size_, grid_lanes_min_available_size_,
      sizing_constraint);

  const auto& layout_data = sizing_subtree.LayoutData();

  track_sizing_algorithm.ComputeUsedTrackSizes(
      [&](GridItemContributionType contribution_type,
          GridItemData* virtual_item) {
        const LayoutUnit track_baseline =
            virtual_item->IsBaselineAligned(grid_axis_direction)
                ? GetTrackBaseline(*virtual_item, layout_data,
                                   grid_axis_direction)
                : LayoutUnit::Min();
        return ContributionSizeForVirtualItem(track_collection, track_baseline,
                                              contribution_type, virtual_item);
      },
      &track_collection, &sizing_subtree.GetVirtualItems(),
      needs_intrinsic_track_size);
}

void GridLanesLayoutAlgorithm::ComputeBaselineAlignment(
    const GridLayoutTree* layout_tree,
    const GridSizingSubtree& sizing_subtree) {
  const auto& style = Style();
  const auto grid_axis_direction = style.GridLanesTrackSizingDirection();
  auto& layout_data = sizing_subtree.LayoutData();
  auto& track_collection = layout_data.SizingCollection(grid_axis_direction);

  if (!layout_data.HasBaselines(grid_axis_direction)) {
    return;
  }

  // TODO(almaher): We will need special subgrid logic here utilizing
  // `opt_subgrid_data`, similar to grid.

  layout_data.ResetBaselines(grid_axis_direction,
                             track_collection.GetSetCount());

  const bool is_for_columns = grid_axis_direction == kForColumns;
  const LayoutUnit stacking_axis_gap =
      StackingAxisGap(style, grid_lanes_available_size_);

  // If an item is baseline aligned, placement is required in two passes because
  // track baselines must be computed before items can be aligned. In the
  // initial placement pass, compute track baselines by placing items to
  // determine their positions and baselines. Note that during this baseline
  // calculation pass, items are not added to the container; only baseline
  // information is computed and stored, since baselines are needed before items
  // can be properly aligned and placed.
  GridLanesRunningPositions running_positions(
      track_collection, style,
      ResolveFitToleranceForGridLanes(style, grid_lanes_available_size_));

  // Use a dummy baseline accumulator since we only care about storing
  // baselines on the track collection, not accumulating container baselines.
  std::optional<StackingBaselineAccumulator> stacking_baseline_accumulator;
  std::optional<GridBaselineAccumulator> grid_baseline_accumulator;
  BaselineAccumulator* baseline_accumulator;
  if (is_for_columns) {
    stacking_baseline_accumulator.emplace(
        running_positions, grid_axis_direction, style.GetFontBaseline());
    baseline_accumulator = &stacking_baseline_accumulator.value();
  } else {
    grid_baseline_accumulator.emplace(style.GetFontBaseline());
    baseline_accumulator = &grid_baseline_accumulator.value();
  }

  // Baseline calculation runs from `sizing_subtree` while track sizing data is
  // available. It skips child subgrid layout and does not consume finalized
  // inherited geometry; `layout_subtree` is only used during final placement.
  RunGridLanesPlacementPhase(sizing_subtree.GetGridItems(), &sizing_subtree,
                             /*layout_subtree=*/nullptr,
                             sizing_subtree.LayoutData(),
                             SizingConstraint::kLayout, stacking_axis_gap,
                             PlacementPhase::kCalculateBaselines,
                             baseline_accumulator, running_positions,
                             /*out_grid_lanes=*/nullptr);

  // Pass `nullopt` so that subgrids handle baseline alignment for both axes,
  // since a subgrid nested in grid-lanes may have a standalone axis.
  //
  // TODO(almaher): We will eventually need to handle this in a different
  // way once we support grid lanes subgrids.
  ComputeBaselineAlignmentForEachSubgrid(sizing_subtree, *this, layout_tree,
                                         /*opt_track_direction=*/std::nullopt,
                                         SizingConstraint::kLayout,
                                         /*is_measure_after_layout=*/true);
}

void GridLanesLayoutAlgorithm::ComputeSizingTreeInGridAxis(
    SizingConstraint sizing_constraint,
    const bool should_apply_inline_size_containment,
    GridSizingTree* sizing_tree,
    bool& needs_intrinsic_track_size,
    HeapVector<Member<LayoutBox>>* opt_oof_children,
    bool* opt_needs_additional_pass) {
  DCHECK(sizing_tree);
  const ComputedStyle& style = Style();

  needs_intrinsic_track_size = false;
  const auto* intrinsic_repeat_track_sizes =
      sizing_tree->Size() > 0
          ? sizing_tree->LayoutData().IntrinsicRepeatTrackSizes()
          : nullptr;
  const GridLineResolver line_resolver(
      style, ComputeAutomaticRepetitions(intrinsic_repeat_track_sizes,
                                         needs_intrinsic_track_size));

  *sizing_tree =
      should_apply_inline_size_containment
          ? BuildGridSizingTreeIgnoringChildren(*this, line_resolver,
                                                sizing_constraint,
                                                needs_intrinsic_track_size)
          : BuildGridSizingTree(*this, line_resolver, opt_oof_children,
                                sizing_constraint, needs_intrinsic_track_size);

  InitializeTrackSizes(sizing_tree);
  const auto sizing_subtree = GridSizingSubtree(sizing_tree);
  CompleteTrackSizingAlgorithmInStandaloneAxis(sizing_subtree,
                                               sizing_constraint);
  MeasureVirtualGridLanesItems(sizing_subtree, sizing_constraint,
                               needs_intrinsic_track_size);
  CompleteTrackSizingAlgorithm(
      sizing_constraint, sizing_tree, needs_intrinsic_track_size,
      /*only_for_grid_axis=*/false, opt_needs_additional_pass);
}

void GridLanesLayoutAlgorithm::CalculateIntrinsicTrackSizes(
    GridSizingTree& sizing_tree) const {
  const ComputedStyle& style = Style();
  GridTrackSizingDirection grid_axis_direction =
      style.GridLanesTrackSizingDirection();
  const bool is_for_columns = grid_axis_direction == kForColumns;
  const bool has_items = !sizing_tree.GetGridItems().IsEmpty();
  const auto& track_collection =
      sizing_tree.LayoutData().SizingCollection(grid_axis_direction);

  const GridTrackList& track_list =
      is_for_columns ? style.GridTemplateColumns().GetTrackList()
                     : style.GridTemplateRows().GetTrackList();

  // `repeat_size` is the number of tracks within the auto repeat definition,
  // and `repeat_track_count` is the total number of tracks when the
  // auto repeat is expanded.
  const wtf_size_t repeat_size = track_list.AutoRepeatTrackCount();
  const wtf_size_t repeat_track_count =
      Node().CachedPlacementData().line_resolver.AutoRepeatTrackCount(
          grid_axis_direction);

  const wtf_size_t auto_repeat_index = track_list.AutoRepeatTrackIndex();
  const wtf_size_t track_count_before_auto_repeat =
      track_list.TrackCountBeforeAutoRepeat();

  // Index of the auto repeat definition we are currently processing.
  wtf_size_t intrinsic_repeat_track_index = 0;
  for (wtf_size_t i = track_count_before_auto_repeat;
       i < track_count_before_auto_repeat + repeat_track_count - 1; ++i) {
    LayoutUnit track_size;
    if (has_items) {
      // We guarantee that during the track sizing pass to determine intrinsic
      // repeat track sizes, we have at least one single-span virtual item per
      // track, which guarantees one track per set.
      GridSet current_set = track_collection.GetSetAt(i);
      CHECK_EQ(current_set.track_count, 1U);
      track_size = current_set.GrowthLimit();
    }

    const GridTrackSize& track_definition = track_list.RepeatTrackSize(
        auto_repeat_index, intrinsic_repeat_track_index);

    sizing_tree.LayoutData().AppendIntrinsicRepeatTrackSize(track_definition,
                                                            track_size);

    if (intrinsic_repeat_track_index == repeat_size - 1) {
      // If there are no items, we only need to account for the track
      // definitions in one full repeat() expansion.
      if (!has_items) {
        break;
      }
      intrinsic_repeat_track_index = 0;
    } else {
      ++intrinsic_repeat_track_index;
    }
  }
}

// https://drafts.csswg.org/css-grid-2/#auto-repeat
wtf_size_t GridLanesLayoutAlgorithm::ComputeAutomaticRepetitions(
    const HashMap<GridTrackSize, LayoutUnit>* intrinsic_repeat_track_sizes,
    bool& needs_intrinsic_track_size) const {
  const ComputedStyle& style = Style();
  GridTrackSizingDirection grid_axis_direction =
      style.GridLanesTrackSizingDirection();
  const bool is_for_columns = grid_axis_direction == kForColumns;

  const GridTrackList& track_list =
      is_for_columns ? style.GridTemplateColumns().GetTrackList()
                     : style.GridTemplateRows().GetTrackList();

  if (!track_list.HasAutoRepeater()) {
    return 0;
  }

  // To determine an intrinsic track size within a repeat, we need to expand
  // them out to capture all possible automatic placements of each item, and
  // run track sizing to get the actual size [1]. Then we will run this again
  // with the actual intrinsic track size within a final track sizing pass
  // based on this size.
  //
  // According to the spec [1], the total number of tracks to expand to is
  // '2 + (largest span - 2)/(number of tracks in repeat())' rounded down.
  //
  // [1] https://www.w3.org/TR/css-grid-3/#masonry-intrinsic-repeat
  if (track_list.HasIntrinsicSizedRepeater() && !intrinsic_repeat_track_sizes) {
    CHECK(!needs_intrinsic_track_size);
    CHECK_GT(track_list.AutoRepeatTrackCount(), 0u);
    needs_intrinsic_track_size = true;

    const wtf_size_t largest_span = Node().ComputeLargestChildSpanSize();
    return 2 + (largest_span > 2
                    ? (largest_span - 2) / track_list.AutoRepeatTrackCount()
                    : 0);
  }

  // TODO(almaher): We will need special computation of automatic repetitions
  // for subgrid (see ComputeAutomaticRepetitionsForSubgrid()). Once this is
  // supported, we can move more of this method to the helper in
  // grid_layout_utils.cc.

  const LayoutUnit gutter_size = GridTrackSizingAlgorithm::CalculateGutterSize(
      style, grid_lanes_available_size_, grid_axis_direction);

  return CalculateAutomaticRepetitions(
      track_list, gutter_size,
      is_for_columns ? grid_lanes_available_size_.inline_size
                     : grid_lanes_available_size_.block_size,
      is_for_columns ? grid_lanes_min_available_size_.inline_size
                     : grid_lanes_min_available_size_.block_size,
      is_for_columns ? grid_lanes_max_available_size_.inline_size
                     : grid_lanes_max_available_size_.block_size,
      intrinsic_repeat_track_sizes);
}

ConstraintSpace GridLanesLayoutAlgorithm::CreateConstraintSpace(
    const GridItemData& grid_lanes_item,
    const LogicalSize& containing_size,
    const LogicalSize& fixed_available_size,
    LayoutResultCacheSlot result_cache_slot,
    const GridLayoutSubtree* opt_layout_subtree,
    bool min_block_size_should_encompass_intrinsic_size,
    std::optional<LayoutUnit> opt_child_block_offset) const {
  ConstraintSpaceBuilder builder(
      GetConstraintSpace(), grid_lanes_item.node.Style().GetWritingDirection(),
      /*is_new_fc=*/true, /*adjust_inline_size_if_needed=*/false);

  builder.SetCacheSlot(result_cache_slot);
  builder.SetIsPaintedAtomically(true);

  {
    LogicalSize available_size = containing_size;
    if (fixed_available_size.inline_size != kIndefiniteSize) {
      available_size.inline_size = fixed_available_size.inline_size;
      builder.SetIsFixedInlineSize(true);
    }

    if (fixed_available_size.block_size != kIndefiniteSize) {
      available_size.block_size = fixed_available_size.block_size;
      builder.SetIsFixedBlockSize(true);
    }
    builder.SetAvailableSize(available_size);
  }

  if (opt_layout_subtree) {
    DCHECK(grid_lanes_item.IsSubgrid());
    DCHECK(!opt_layout_subtree->HasUnresolvedGeometry());
    builder.SetGridLayoutSubtree(opt_layout_subtree);
  }

  builder.SetPercentageResolutionSize(containing_size);
  builder.SetInlineAutoBehavior(grid_lanes_item.column_auto_behavior);
  builder.SetBlockAutoBehavior(grid_lanes_item.row_auto_behavior);

  if (opt_child_block_offset && GetConstraintSpace().HasBlockFragmentation()) {
    if (min_block_size_should_encompass_intrinsic_size) {
      builder.SetMinBlockSizeShouldEncompassIntrinsicSize();
    }
    SetupSpaceBuilderForFragmentation(container_builder_, grid_lanes_item.node,
                                      *opt_child_block_offset, &builder);
  }
  return builder.ToConstraintSpace();
}

ConstraintSpace GridLanesLayoutAlgorithm::CreateConstraintSpaceForLayout(
    const SubgriddedItemData& subgridded_item,
    const GridLayoutSubtree* opt_layout_subtree,
    LogicalRect* containing_grid_area,
    LayoutUnit unavailable_block_size,
    bool min_block_size_should_encompass_intrinsic_size,
    std::optional<LayoutUnit> opt_child_block_offset,
    std::optional<LayoutUnit> opt_fixed_inline_size,
    LogicalSize fixed_available_size) const {
  const auto writing_mode = GetConstraintSpace().GetWritingMode();
  const bool is_for_columns =
      Style().GridLanesTrackSizingDirection() == kForColumns;
  const auto& track_collection = is_for_columns
                                     ? subgridded_item.Columns(writing_mode)
                                     : subgridded_item.Rows(writing_mode);

  auto containing_size = grid_lanes_available_size_;
  auto& grid_axis_size =
      is_for_columns ? containing_size.inline_size : containing_size.block_size;

  LayoutUnit start_offset;
  grid_axis_size =
      subgridded_item->CalculateAvailableSize(track_collection, &start_offset);
  if (containing_grid_area) {
    is_for_columns ? containing_grid_area->offset.inline_offset = start_offset
                   : containing_grid_area->offset.block_offset = start_offset;
    containing_grid_area->size = containing_size;
  }

  // Compensate the child constraints for consumed overflow without changing
  // the row geometry returned above.
  if (!is_for_columns) {
    containing_size.block_size =
        (containing_size.block_size - unavailable_block_size)
            .ClampNegativeToZero();
  }

  // Unlike grid, in grid-lanes, we are only constrained by the final track
  // sizing in one dimension. However, at track sizing, we may force a
  // block/inline constraint for orthogonal items. This logic ensures we enforce
  // the same constraint at layout, as well. Otherwise, we can end up with odd
  // layout and overflow of items that we don't get in grid.
  if (opt_fixed_inline_size) {
    const auto item_writing_mode =
        subgridded_item->node.Style().GetWritingMode();
    const bool is_parallel =
        IsParallelWritingMode(item_writing_mode, writing_mode);
    const bool used_block_constraint_at_track_sizing =
        is_for_columns ? !is_parallel : is_parallel;
    if (used_block_constraint_at_track_sizing) {
      if (is_parallel) {
        if (containing_size.inline_size == kIndefiniteSize) {
          CHECK_NE(containing_size.block_size, kIndefiniteSize);
          fixed_available_size.inline_size = *opt_fixed_inline_size;
        }
      } else {
        if (containing_size.block_size == kIndefiniteSize) {
          CHECK_NE(containing_size.inline_size, kIndefiniteSize);
          fixed_available_size.block_size = *opt_fixed_inline_size;
        }
      }
    }
  }

  ApplySubgridFixedAvailableSize(subgridded_item, containing_size,
                                 GetConstraintSpace().GetWritingDirection(),
                                 fixed_available_size);

  return CreateConstraintSpace(
      *subgridded_item, containing_size, fixed_available_size,
      LayoutResultCacheSlot::kLayout, opt_layout_subtree,
      min_block_size_should_encompass_intrinsic_size, opt_child_block_offset);
}

ConstraintSpace GridLanesLayoutAlgorithm::CreateConstraintSpaceForMeasure(
    const SubgriddedItemData& subgridded_item,
    std::optional<LayoutUnit> opt_fixed_inline_size,
    bool make_grid_axis_definite,
    bool is_for_min_max_sizing,
    const GridLayoutSubtree* opt_layout_subtree,
    bool is_for_subgrid_stacking) const {
  LogicalSize containing_size = grid_lanes_available_size_;
  const auto writing_mode = GetConstraintSpace().GetWritingMode();
  const auto grid_axis_direction = Style().GridLanesTrackSizingDirection();
  const bool is_parallel_with_root_grid =
      subgridded_item->is_parallel_with_root_grid;

  // Check against columns, as opposed to whether the item is parallel, because
  // the ConstraintSpaceBuilder takes care of handling orthogonal items.
  if (grid_axis_direction == kForColumns) {
    containing_size.inline_size = kIndefiniteSize;

    // Inline intrinsic measurement needs an indefinite inline size. Measuring
    // a subgrid's stacking extent instead preserves its inherited grid axis.
    if (make_grid_axis_definite &&
        (!is_parallel_with_root_grid || is_for_subgrid_stacking)) {
      containing_size.inline_size = subgridded_item->CalculateAvailableSize(
          subgridded_item.Columns(writing_mode));
    }

    // For subgridded items, derive the stacking-axis containing block from the
    // subgrid's tracks instead of the grid-lanes' own available size. This
    // ensures subgridded items are measured against the correct
    // subgrid-relative containing block.
    if (subgridded_item.ParentHasTrackCollection(kForRows, writing_mode)) {
      const auto& stacking_track_collection =
          subgridded_item.Rows(writing_mode);
      DCHECK_NE(
          subgridded_item->SetIndices(stacking_track_collection.Direction())
              .begin,
          kNotFound);
      containing_size.block_size =
          subgridded_item->CalculateAvailableSize(stacking_track_collection);
    }
  } else {
    if (is_for_min_max_sizing) {
      // In the row direction, we use this method to create a space for
      // measuring the min/max-content of the item, so we have to set the inline
      // size as indefinite to allow for text flow.
      containing_size.inline_size = kIndefiniteSize;
    }
    containing_size.block_size = kIndefiniteSize;

    // Keep an orthogonal item's inline size indefinite for inline intrinsic
    // measurement, but preserve inherited tracks for subgrid stacking.
    if (make_grid_axis_definite &&
        (is_parallel_with_root_grid || is_for_subgrid_stacking)) {
      containing_size.block_size = subgridded_item->CalculateAvailableSize(
          subgridded_item.Rows(writing_mode));
    }

    // For subgridded items, derive the stacking-axis containing block from the
    // subgrid's tracks instead of the grid-lanes' own available size. This
    // ensures subgridded items are measured against the correct
    // subgrid-relative containing block.
    if (subgridded_item.ParentHasTrackCollection(kForColumns, writing_mode)) {
      const auto& stacking_track_collection =
          subgridded_item.Columns(writing_mode);
      DCHECK_NE(
          subgridded_item->SetIndices(stacking_track_collection.Direction())
              .begin,
          kNotFound);
      containing_size.inline_size =
          subgridded_item->CalculateAvailableSize(stacking_track_collection);
    }
  }

  LogicalSize fixed_available_size = kIndefiniteLogicalSize;
  ApplySubgridFixedAvailableSize(subgridded_item, containing_size,
                                 GetConstraintSpace().GetWritingDirection(),
                                 fixed_available_size);

  if (opt_fixed_inline_size) {
    const auto item_writing_mode =
        subgridded_item->node.Style().GetWritingMode();
    if (IsParallelWritingMode(item_writing_mode, writing_mode)) {
      DCHECK_EQ(fixed_available_size.inline_size, kIndefiniteSize);
      fixed_available_size.inline_size = *opt_fixed_inline_size;
    } else {
      DCHECK_EQ(fixed_available_size.block_size, kIndefiniteSize);
      fixed_available_size.block_size = *opt_fixed_inline_size;
    }
  }

  return CreateConstraintSpace(
      *subgridded_item, containing_size, fixed_available_size,
      LayoutResultCacheSlot::kMeasure, opt_layout_subtree);
}

// static
LogicalRect GridLanesLayoutAlgorithm::ComputeOutOfFlowItemContainingRect(
    const GridPlacementData& placement_data,
    const GridLayoutData& layout_data,
    const ComputedStyle& grid_lanes_style,
    const LogicalRect& padding_box_rect,
    GridItemData* item) {
  DCHECK(item && item->IsOutOfFlow());
  const bool is_for_columns =
      grid_lanes_style.GridLanesTrackSizingDirection() == kForColumns;

  item->ComputeOutOfFlowItemPlacement(
      is_for_columns ? layout_data.Columns() : layout_data.Rows(),
      placement_data, grid_lanes_style);

  LogicalRect rect = padding_box_rect;

  const auto& placement =
      is_for_columns ? item->column_placement : item->row_placement;
  const auto& track_collection =
      is_for_columns ? layout_data.Columns() : layout_data.Rows();
  if (placement.range_index.begin != kNotFound) {
    DCHECK_NE(placement.offset_in_range.begin, kNotFound);
    const LayoutUnit offset =
        TrackStartOffset(track_collection, placement.range_index.begin,
                         placement.offset_in_range.begin);
    if (is_for_columns) {
      rect.ShiftInlineStartEdgeTo(offset);
    } else {
      rect.ShiftBlockStartEdgeTo(offset);
    }
  }
  if (placement.range_index.end != kNotFound) {
    DCHECK_NE(placement.offset_in_range.end, kNotFound);
    const LayoutUnit offset =
        TrackEndOffset(track_collection, placement.range_index.end,
                       placement.offset_in_range.end);
    if (is_for_columns) {
      rect.ShiftInlineEndEdgeTo(offset);
    } else {
      rect.ShiftBlockEndEdgeTo(offset);
    }
  }

  return rect;
}

}  // namespace blink

WTF_ALLOW_CLEAR_UNUSED_SLOTS_WITH_MEM_FUNCTIONS(
    blink::GridLanesFragmentationItem)
WTF_ALLOW_CLEAR_UNUSED_SLOTS_WITH_MEM_FUNCTIONS(blink::GridLanesPlacedItem)
WTF_ALLOW_CLEAR_UNUSED_SLOTS_WITH_MEM_FUNCTIONS(blink::ReadingFlowItem)
