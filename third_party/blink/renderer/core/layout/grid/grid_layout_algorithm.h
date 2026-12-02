// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_GRID_LAYOUT_ALGORITHM_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_GRID_LAYOUT_ALGORITHM_H_

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/layout/block_break_token.h"
#include "third_party/blink/renderer/core/layout/box_fragment_builder.h"
#include "third_party/blink/renderer/core/layout/grid/grid_node.h"
#include "third_party/blink/renderer/core/layout/grid/grid_sizing_tree.h"
#include "third_party/blink/renderer/core/layout/grid/grid_track_sizing_algorithm.h"
#include "third_party/blink/renderer/core/layout/layout_algorithm.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

enum class GridItemContributionType;
class ConstraintSpace;
class GridGapGeometry;
struct GridItemPlacementData;

class CORE_EXPORT GridLayoutAlgorithm
    : public LayoutAlgorithm<GridNode, BoxFragmentBuilder, BlockBreakToken> {
 public:
  explicit GridLayoutAlgorithm(const LayoutAlgorithmParams& params);

  // Expose base class accessors needed by functions in grid_layout_utils.
  using LayoutAlgorithm::BorderScrollbarPadding;
  using LayoutAlgorithm::GetConstraintSpace;
  using LayoutAlgorithm::Node;
  using LayoutAlgorithm::Style;

  const LayoutResult* Layout();
  MinMaxSizesResult ComputeMinMaxSizes(const MinMaxSizesInput&);

  LayoutUnit ComputeSubgridIntrinsicBlockSize(
      const GridSizingSubtree& sizing_subtree,
      SizingConstraint sizing_constraint) const;
  MinMaxSizes ComputeSubgridMinMaxSizes(
      const GridSizingSubtree& sizing_subtree) const;

  // Computes the containing block rect of out of flow items from stored data in
  // |GridLayoutData|.
  static LogicalRect ComputeOutOfFlowItemContainingRect(
      const GridPlacementData& placement_data,
      const GridLayoutData& layout_data,
      const ComputedStyle& grid_style,
      const LogicalRect& padding_box_rect,
      GridItemData* item);

  // TODO(layout-dev): It would be cleaner to split out creating the line
  // resolver and merging it with the parent line names (in the case of
  // subgrids) as separate methods. This would allow us to skip the latter in
  // the case of `can_inherit_line_names_from_parent` rather than needing to
  // pass that in.
  GridLineResolver BuildGridLineResolver(
      const GridArea& subgrid_area = GridArea(),
      const GridLineResolver* opt_parent_line_resolver = nullptr,
      bool can_inherit_line_names_from_parent = true) const;

  // Builds a sizing track collection for `track_direction` and sets it on
  // `layout_data`, including virtual contributions from grid-lanes subgrids.
  // The sizing arguments keep the same signature as grid-lanes.
  void BuildSizingCollection(
      GridTrackSizingDirection track_direction,
      const GridLineResolver& line_resolver,
      GridItems& grid_items,
      GridLayoutData& layout_data,
      SizingConstraint sizing_constraint = SizingConstraint::kLayout,
      bool needs_intrinsic_track_size = false,
      VirtualItems** opt_virtual_items = nullptr) const;

  // `containing_grid_area` is an optional out parameter that holds the computed
  // grid area (offset and size) of the specified grid item.
  // `opt_fixed_inline_size` isn't used here, but is needed to maintain the same
  // method signature as grid lanes for common use.
  ConstraintSpace CreateConstraintSpaceForLayout(
      const SubgriddedItemData& subgridded_item,
      const GridLayoutSubtree* opt_layout_subtree = nullptr,
      LogicalRect* containing_grid_area = nullptr,
      LayoutUnit unavailable_block_size = LayoutUnit(),
      bool min_block_size_should_encompass_intrinsic_size = false,
      std::optional<LayoutUnit> opt_child_block_offset = std::nullopt,
      std::optional<LayoutUnit> opt_fixed_inline_size = std::nullopt) const;

  LogicalSize GetGridAvailableSize() const { return grid_available_size_; }

  // Initializes the track sizes of a grid sizing subtree.
  void InitializeTrackSizes(const GridSizingSubtree& sizing_subtree,
                            const SubgriddedItemData& opt_subgrid_data,
                            const std::optional<GridTrackSizingDirection>&
                                opt_track_direction = std::nullopt) const;

  // Computes and caches the used track sizes of a grid sizing subtree.
  void CompleteTrackSizingAlgorithm(
      const GridSizingSubtree& sizing_subtree,
      const SubgriddedItemData& opt_subgrid_data,
      GridTrackSizingDirection track_direction,
      SizingConstraint sizing_constraint,
      bool* opt_needs_additional_pass = nullptr) const;

  // Performs the final baseline alignment pass of a grid sizing subtree.
  void ComputeBaselineAlignment(
      const GridLayoutTree* layout_tree,
      const GridSizingSubtree& sizing_subtree,
      const SubgriddedItemData& opt_subgrid_data,
      const std::optional<GridTrackSizingDirection>& opt_track_direction,
      SizingConstraint sizing_constraint,
      bool is_measure_after_layout = false) const;

  // Resolves deferred nested-subgrid baselines with a bottom-up pass, so that
  // each grid sees finalized children when it's measured.
  void ResolveBaselinesInStandaloneAxes(
      const GridSizingSubtree& sizing_subtree,
      GridSizingTree* sizing_tree,
      SizingConstraint sizing_constraint,
      bool is_measure_after_layout = false) const;

 private:
  friend class GridLayoutAlgorithmTest;

  const LayoutResult* LayoutInternal();

  const GridLayoutSubtree* ComputeGridGeometry(
      GridItems** grid_items,
      LayoutUnit* intrinsic_block_size,
      HeapVector<Member<LayoutBox>>* oof_children);

  LayoutUnit ComputeIntrinsicBlockSizeIgnoringChildren() const;

  wtf_size_t ComputeAutomaticRepetitions(
      const GridSpan& subgrid_span,
      GridTrackSizingDirection track_direction) const;

  // Returns the size that a grid item will distribute across the tracks with an
  // intrinsic sizing function it spans in the relevant track direction.
  // `opt_virtual_item_contributions` collects group contributions for
  // virtual items representing children of grid-lanes subgrids.
  LayoutUnit ContributionSizeForGridItem(
      const GridSizingSubtree& sizing_subtree,
      GridItemContributionType contribution_type,
      GridTrackSizingDirection track_direction,
      SizingConstraint sizing_constraint,
      GridItemData* grid_item,
      GridItemData::VirtualItemContributions* opt_virtual_item_contributions =
          nullptr) const;

  void MeasureGridLanesSubgridGroups(const GridSizingSubtree& sizing_subtree,
                                     GridTrackSizingDirection track_direction,
                                     SizingConstraint sizing_constraint) const;

  // Subgrids compute auto repetitions differently than standalone grids.
  wtf_size_t ComputeAutomaticRepetitionsForSubgrid(
      wtf_size_t subgrid_span_size,
      GridTrackSizingDirection track_direction) const;

  // Selects which baseline-collection phase a call performs; each phase
  // includes a different subset of grid items.
  enum class BaselineCollectionPhase {
    kBaselinesForTrackSizing,
    kFinalBaselines,
    kBaselinesForStandaloneAxes,
  };

  // Determines the major/minor alignment baselines for each row/column based on
  // each item in `grid_items`, and stores the results in `track_collection`.
  void ComputeGridItemBaselines(const GridLayoutTree* layout_tree,
                                const GridSizingSubtree& sizing_subtree,
                                GridTrackSizingDirection track_direction,
                                SizingConstraint sizing_constraint,
                                BaselineCollectionPhase phase,
                                bool is_measure_after_layout) const;

  // Helper that calls the method above for the entire grid sizing tree.
  void InitializeTrackSizes(GridSizingTree* sizing_tree,
                            const std::optional<GridTrackSizingDirection>&
                                opt_track_direction = std::nullopt) const;

  // Helper that instances a `GridTrackSizingAlgorithm` with a wrapper for
  // `ContributionSizeForGridItem` to compute the used track sizes.
  void ComputeUsedTrackSizes(const GridSizingSubtree& sizing_subtree,
                             GridTrackSizingDirection track_direction,
                             SizingConstraint sizing_constraint) const;

  // Helper that calls the method above for the entire grid sizing tree.
  void CompleteTrackSizingAlgorithm(
      GridTrackSizingDirection track_direction,
      SizingConstraint sizing_constraint,
      GridSizingTree* sizing_tree,
      bool* opt_needs_additional_pass = nullptr) const;

  // Helper that calls the method above for the entire grid sizing tree.
  void CompleteFinalBaselineAlignment(GridSizingTree* sizing_tree) const;

  LayoutUnit ComputeSubgridIntrinsicSize(
      const GridSizingSubtree& sizing_subtree,
      GridTrackSizingDirection track_direction,
      SizingConstraint sizing_constraint) const;

  ConstraintSpace CreateConstraintSpace(
      LayoutResultCacheSlot cache_slot,
      const GridItemData& grid_item,
      const LogicalSize& containing_grid_area_size,
      const LogicalSize& fixed_available_size,
      const GridLayoutSubtree* opt_layout_subtree = nullptr,
      bool min_block_size_should_encompass_intrinsic_size = false,
      std::optional<LayoutUnit> opt_child_block_offset = std::nullopt) const;

  ConstraintSpace CreateConstraintSpaceForMeasure(
      const SubgriddedItemData& subgridded_item,
      GridTrackSizingDirection track_direction,
      std::optional<LayoutUnit> opt_fixed_inline_size = std::nullopt) const;

  // Layout the `grid_items`, and add them to the builder.
  //
  // If `out_grid_items_placement_data` is present determine the offset for
  // each of the `grid_items` but *don't* add the resulting fragment to the
  // builder.
  //
  // This is used for fragmentation which requires us to know the final offset
  // of each item before fragmentation occurs.
  //
  // Similarly, if `out_unfragmented_gap_geometry` is present compute the
  // offsets of all gaps in an unfragmented context but don't add the result
  // to the builder. `out_track_idx_to_set_idx` is present to tell us which
  // set a particular track index belongs to, which is needed for knowing the
  // row offset adjustments for each track during fragmentation.
  void PlaceGridItems(
      const GridItems& grid_items,
      const GridLayoutSubtree& layout_subtree,
      Vector<EBreakBetween>* out_row_break_between,
      Vector<GridItemPlacementData>* out_grid_items_placement_data = nullptr,
      const GridGapGeometry** out_unfragmented_gap_geometry = nullptr,
      Vector<wtf_size_t>* out_track_idx_to_set_idx = nullptr);

  // Layout the |grid_items| for fragmentation (when there is a known
  // fragmentainer size).
  //
  // This will go through all the grid_items and place fragments which belong
  // within this fragmentainer.
  void PlaceGridItemsForFragmentation(
      const GridItems& grid_items,
      const GridLayoutSubtree& layout_subtree,
      const Vector<EBreakBetween>& row_break_between,
      const GridGapGeometry* full_gap_geometry,
      const Vector<wtf_size_t>* track_idx_to_set_idx,
      Vector<wtf_size_t>* column_gaps_segment_ranges_start_indices,
      Vector<GridItemPlacementData>* grid_item_placement_data,
      Vector<LayoutUnit>* row_offset_adjustments,
      LayoutUnit* intrinsic_block_size,
      LayoutUnit* offset_in_stitched_container,
      LayoutUnit* cumulative_gap_offset_adjustment,
      wtf_size_t* first_unprocessed_row_gap_idx);

  // Computes the static position, grid area and its offset of out of flow
  // elements in the grid (as provided by `oof_children`).
  void PlaceOutOfFlowItems(const GridLayoutData& layout_data,
                           const LayoutUnit block_size,
                           HeapVector<Member<LayoutBox>>& oof_children);

  // Set reading flow nodes so they can be accessed by `LayoutBox`.
  void SetReadingFlowNodes(const GridItems& grid_items);

  LogicalSize grid_available_size_;
  LogicalSize grid_min_available_size_;
  LogicalSize grid_max_available_size_;

  std::optional<LayoutUnit> contain_intrinsic_block_size_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_GRID_LAYOUT_ALGORITHM_H_
