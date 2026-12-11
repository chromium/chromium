// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be found
// in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_LANES_GRID_LANES_LAYOUT_ALGORITHM_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_LANES_GRID_LANES_LAYOUT_ALGORITHM_H_

#include "third_party/blink/renderer/core/layout/block_break_token.h"
#include "third_party/blink/renderer/core/layout/box_fragment_builder.h"
#include "third_party/blink/renderer/core/layout/grid/grid_track_sizing_algorithm.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/grid_lane_data.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/grid_lanes_item_group.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/grid_lanes_node.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/grid_lanes_running_positions.h"
#include "third_party/blink/renderer/core/layout/layout_algorithm.h"
#include "third_party/blink/renderer/core/layout/layout_result.h"

namespace blink {

class BaselineAccumulator;
class ComputedStyle;
class GapGeometry;
class GridItems;
class GridLayoutData;
class GridLayoutTree;
class GridLineResolver;
class GridSizingTrackCollection;
class GridSizingSubtree;
class GridSizingTree;
class SubgriddedItemData;
enum class GridItemContributionType;
struct GridItemData;
struct GridLanesCommittedGapItem;
struct GridLanesFragmentationItem;
struct GridLanesGapGeometryState;
struct GridLanesItemData;
struct GridLanesPlacedItem;
struct GridPlacementData;

class CORE_EXPORT GridLanesLayoutAlgorithm
    : public LayoutAlgorithm<GridLanesNode,
                             BoxFragmentBuilder,
                             BlockBreakToken> {
 public:
  explicit GridLanesLayoutAlgorithm(const LayoutAlgorithmParams& params);

  // Expose base class accessors needed by functions in grid_layout_utils.
  using LayoutAlgorithm::BorderScrollbarPadding;
  using LayoutAlgorithm::GetConstraintSpace;
  using LayoutAlgorithm::Node;
  using LayoutAlgorithm::Style;

  MinMaxSizesResult ComputeMinMaxSizes(const MinMaxSizesInput&);
  MinMaxSizesResult ComputeSubgridMinMaxSizes(
      const GridSizingSubtree& sizing_subtree);
  LayoutUnit ComputeSubgridIntrinsicBlockSize(
      const GridSizingSubtree& sizing_subtree,
      SizingConstraint sizing_constraint);
  const LayoutResult* Layout();
  void SetupRelayoutData(const GridLanesLayoutAlgorithm& previous,
                         RelayoutType relayout_type);

  GridLineResolver BuildGridLineResolver(
      const GridArea& subgrid_area,
      const GridLineResolver* parent_line_resolver,
      bool can_inherit_line_names_from_parent = true) const;

  // Computes the containing block rect for out-of-flow items placed
  // within the grid-lanes.
  static LogicalRect ComputeOutOfFlowItemContainingRect(
      const GridPlacementData& placement_data,
      const GridLayoutData& layout_data,
      const ComputedStyle& grid_lanes_style,
      const LogicalRect& padding_box_rect,
      GridItemData* item);

  // Builds the sizing collection for the given `track_direction`. For the
  // stacking axis this is a no-op. For the grid axis, this builds virtual items
  // and creates a track collection from virtual item contributions, setting the
  // track collection on `layout_data`. If `needs_intrinsic_track_size` is true,
  // that means that we are in the first track size pass required to compute
  // intrinsic track sizes within a repeat definition.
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
  ConstraintSpace CreateConstraintSpaceForLayout(
      const SubgriddedItemData& subgridded_item,
      const GridLayoutSubtree* opt_layout_subtree = nullptr,
      LogicalRect* containing_grid_area = nullptr,
      LayoutUnit unavailable_block_size = LayoutUnit(),
      bool min_block_size_should_encompass_intrinsic_size = false,
      std::optional<LayoutUnit> opt_child_block_offset = std::nullopt,
      std::optional<LayoutUnit> opt_fixed_inline_size = std::nullopt,
      LogicalSize fixed_available_size = kIndefiniteLogicalSize) const;

  LogicalSize GetGridAvailableSize() const {
    return grid_lanes_available_size_;
  }

  // Initializes the track sizes of a grid-lanes sizing subtree.
  void InitializeTrackSizes(
      const GridSizingSubtree& sizing_subtree,
      const SubgriddedItemData& opt_subgrid_data,
      const std::optional<GridTrackSizingDirection>& opt_track_direction) const;

  // Completes the track sizing algorithm for non-definite tracks of a
  // grid-lanes sizing subtree.
  void CompleteTrackSizingAlgorithm(
      const GridSizingSubtree& sizing_subtree,
      const SubgriddedItemData& opt_subgrid_data,
      GridTrackSizingDirection track_direction,
      SizingConstraint sizing_constraint,
      bool* opt_needs_additional_pass,
      bool needs_intrinsic_track_size = false) const;

 private:
  friend class GridLanesLayoutAlgorithmTest;

  enum class PlacementPhase {
    kCalculateBaselines,
    kFinalPlacement,
    kMeasureSubgridStacking,
  };

  struct RowExpansion {
    wtf_size_t row_idx;
    LayoutUnit amount;
  };

  struct FragmentationState;
  const LayoutResult* LayoutFragmented(FragmentationState&);

  // Offset subtracted from stitched-container block offsets to produce
  // fragment-local offsets (zero for the first fragment).
  LayoutUnit StitchedBlockOffset() const;

  // Returns the resolved border-box block size of the container across all
  // fragments, not the block size of the current fragment.
  LayoutUnit SetFinalFragmentGeometry(const GridLayoutData& layout_data,
                                      LayoutUnit total_intrinsic_block_size);
  const LayoutResult* BuildFragment(
      GridLayoutData& layout_data,
      GridSizingTree* sizing_tree,
      const GridLayoutSubtree* grid_layout_subtree,
      GridLanesDataVector& grid_lanes,
      LayoutUnit total_intrinsic_block_size,
      LayoutUnit block_size,
      HeapVector<Member<LayoutBox>>& oof_children,
      const GridLanesGapGeometryState* gap_geometry_state = nullptr);
  const LayoutResult* FinishLayout(const LayoutResult*);

  // Builds the grid-lanes sizing tree, runs track sizing (including any
  // intrinsic repeat passes), and baseline alignment. Grid items are moved out
  // via the `grid_items` parameter. `opt_oof_children` is an optional vector of
  // out-of-flow direct children of the grid-lanes container. If provided,
  // `out_total_intrinsic_block_size` receives the intrinsic block size for row
  // containers.
  GridSizingTree ComputeGridLanesSizingTree(
      SizingConstraint sizing_constraint,
      bool should_apply_inline_size_containment,
      GridItems** grid_items,
      HeapVector<Member<LayoutBox>>* opt_oof_children,
      LayoutUnit* out_total_intrinsic_block_size = nullptr);

  // Computes the grid-lanes geometry by running track sizing (including any
  // intrinsic repeat passes), baseline alignment, and finalization. Returns
  // the finalized layout subtree. Grid items are moved out via the `grid_items`
  // parameter. `opt_oof_children` is an optional vector of out-of-flow direct
  // children of the grid-lanes container. If provided,
  // `out_total_intrinsic_block_size` receives the intrinsic block size for row
  // containers.
  GridLayoutSubtree* ComputeGridLanesGeometry(
      SizingConstraint sizing_constraint,
      bool should_apply_inline_size_containment,
      GridItems** grid_items,
      HeapVector<Member<LayoutBox>>* opt_oof_children = nullptr,
      LayoutUnit* out_total_intrinsic_block_size = nullptr);

  // Prepares the direct items of a grid-lanes subgrid using its inherited
  // geometry. `opt_oof_children` is an optional vector of out-of-flow direct
  // children. If provided, `out_total_intrinsic_block_size` receives the
  // intrinsic block size for row containers.
  GridItems* PrepareGridLanesSubgridItems(
      bool should_apply_inline_size_containment,
      HeapVector<Member<LayoutBox>>* opt_oof_children = nullptr,
      LayoutUnit* out_total_intrinsic_block_size = nullptr);

  // This places all the items in the sizing tree. Each item's resolved position
  // is translated based on the cached start offset. Placement of the items is
  // finalized within this method. `running_positions` is an output parameter
  // that can be used to find the intrinsic inline size when the stacking axis
  // is the inline axis. `sizing_subtree` represents the grid-lanes container's
  // sizing subtree; its children are finalized on demand so subgridded tracks
  // are observed against the resolved placement in the case of auto placed
  // subgrids. `layout_subtree` instead supplies finalized inherited geometry
  // when `sizing_subtree` is absent. Exactly one of these subtrees must be
  // provided. `out_total_intrinsic_block_size` is set to the intrinsic content
  // block size of the complete, unfragmented container. If provided,
  // `out_grid_lanes` is populated with the final item placement data for each
  // track, used as a break-token snapshot for fragmentation and as the source
  // for gap decoration placement and reading-flow ordering.
  // `out_gap_geometry_state` receives the placement-derived inputs needed to
  // finalize gap geometry.
  void PlaceGridLanesItems(
      GridItems& grid_items,
      const GridSizingSubtree* sizing_subtree,
      const GridLayoutSubtree* layout_subtree,
      GridLayoutData& layout_data,
      GridLanesRunningPositions& running_positions,
      LayoutUnit* out_total_intrinsic_block_size,
      std::optional<SizingConstraint> sizing_constraint = std::nullopt,
      GridLanesDataVector* out_grid_lanes = nullptr,
      GridLanesGapGeometryState* out_gap_geometry_state = nullptr);
  // Lays out the items in `grid_lanes` for the current fragment.
  // `total_intrinsic_block_size` is the intrinsic block size of the complete,
  // unfragmented container; it is updated if items or rows expand as a result
  // of fragmentation.
  LayoutResult::EStatus PlaceGridLanesItemsForFragmentation(
      GridLanesDataVector& grid_lanes,
      const GridLayoutSubtree& layout_subtree,
      LayoutUnit stitched_offset,
      wtf_size_t* first_eligible_row_idx,
      LayoutUnit* total_intrinsic_block_size,
      HeapVector<GridLanesCommittedGapItem>* gap_items);

  // Returns one item's layout result and geometry, and records row break
  // values.
  GridLanesFragmentationItem LayoutItemForFragmentation(
      const GridLanesItemData& grid_lanes_item,
      const BlockBreakToken* item_break_token,
      wtf_size_t grid_lane_idx,
      LogicalOffset item_offset,
      const EarlyBreak* item_early_break,
      const GridLanesDataVector& grid_lanes,
      const GridLayoutSubtree& layout_subtree,
      Vector<EBreakBetween>& row_break_between);

  LayoutUnit CalculateRowExpansion(
      base::span<const GridLanesFragmentationItem> row_items,
      LayoutUnit fragmentainer_space) const;

  struct Breakpoint {
    Breakpoint(wtf_size_t row,
               LayoutUnit row_offset,
               bool is_forced_break,
               BreakAppeal appeal = kBreakAppealPerfect)
        : row(row),
          row_offset(row_offset),
          is_forced_break(is_forced_break),
          appeal(appeal) {}

    wtf_size_t row;
    LayoutUnit row_offset;
    bool is_forced_break;
    BreakAppeal appeal;
  };

  struct RowFragmentationDecision {
    STACK_ALLOCATED();

   public:
    std::optional<Breakpoint> breakpoint;
    const EarlyBreak* early_break = nullptr;
    std::optional<RowExpansion> expansion;
  };

  // Selects the first break or eligible row growth in this pass.
  RowFragmentationDecision EvaluateRowsForFragmentation(
      const HeapVector<GridLanesFragmentationItem>& row_items,
      const Vector<EBreakBetween>& row_break_between,
      wtf_size_t first_eligible_row_idx);

  // Returns the consumed block size in stitched-container coordinates,
  // excluding cloned box decorations from preceding fragments.
  LayoutUnit OffsetInStitchedContainer() const;

  // Commits items before the selected row break and updates the
  // continuation state and intrinsic size of the current fragment.
  LayoutResult::EStatus FinishRowFragmentation(
      const HeapVector<GridLanesFragmentationItem>& row_items,
      const Vector<EBreakBetween>& row_break_between,
      GridLanesDataVector& grid_lanes,
      wtf_size_t* first_eligible_row_idx,
      LayoutUnit* total_intrinsic_block_size);

  void SetReadingFlowNodes(const GridItems& grid_items,
                           const GridLanesDataVector& grid_lanes);

  // Iterates through and lays out each item in `grid_lanes_items`. If
  // `placement_phase` is kCalculateBaselines, this method measures items and
  // stores their baseline contributions to compute track baselines, but does
  // not add item layout results to the container. If `placement_phase` is
  // kFinalPlacement, this method performs final placement and alignment using
  // the previously computed track baselines, and collects finalized item layout
  // results. This ensures baseline information is available before items are
  // positioned or added to the builder. The `running_positions` output tracks
  // cumulative positions along the stacking axis for each track. The
  // `baseline_accumulator` output parameter accumulates container-level
  // baselines from the items. Exactly one of `sizing_subtree` or
  // `layout_subtree` provides child subgrid geometry. kMeasureSubgridStacking
  // instead uses sizing-only subgrid contributions, sharing placement state
  // updates without finalizing unresolved geometry or adding fragments.
  void RunGridLanesPlacementPhase(
      GridItems& grid_items,
      const GridSizingSubtree* sizing_subtree,
      const GridLayoutSubtree* layout_subtree,
      GridLayoutData& layout_data,
      std::optional<SizingConstraint> sizing_constraint,
      LayoutUnit stacking_axis_gap,
      PlacementPhase placement_phase,
      BaselineAccumulator* baseline_accumulator,
      GridLanesRunningPositions& running_positions,
      GridLanesDataVector* out_grid_lanes = nullptr,
      HeapVector<GridLanesPlacedItem>* out_placed_items = nullptr);

  // Measures items nested in a subgrid and stores their per-track baselines.
  void StoreSubgriddedItemBaselines(GridItems& grid_items,
                                    const GridSizingSubtree& sizing_subtree,
                                    GridLayoutData& layout_data,
                                    SizingConstraint sizing_constraint);

  // Creates a constraint space for relaying out a stretch-aligned item with
  // its stretched stacking-axis size.
  ConstraintSpace CreateConstraintSpaceForStretch(
      const AlignmentCandidate& candidate,
      const GridLanesPlacedItem& placed_item);

  // Re-lays out a single item with stretch alignment in the stacking axis to
  // fill the track opening after it.
  void RelayoutStackingAxisStretchItem(const AlignmentCandidate& candidate,
                                       GridLanesPlacedItem& placed_item,
                                       LogicalOffset item_offset);

  // Computes and applies stacking axis alignment offsets, and relayouts items
  // that are stretch aligned with their stretched size. Track openings must
  // already be finalized. If provided, `grid_lanes` contains the persisted item
  // placement data to update during fragmentation collection. It is also used
  // for building gap decorations.
  void ApplyStackingAxisAlignment(
      GridLanesRunningPositions& running_positions,
      GridLanesDataVector* grid_lanes = nullptr,
      HeapVector<GridLanesPlacedItem>* placed_items = nullptr);

  // Places all out-of-flow (OOF) grid-lanes items. For each item, this method
  // computes the size and location of the containing block rectangle within the
  // grid-lanes container, calculates alignment offsets using item alignment
  // properties, and adds the item as an out-of-flow candidate via
  // `AddOutOfFlowChildCandidate`. `oof_children` is a required input vector
  // containing the layout boxes of OOF grid-lanes items. If 'fill-reverse' is
  // enabled, this method will also apply the necessary reverse offsets to the
  // OOF items so that they are positioned correctly along the stacking axis.
  //
  // When block fragmented, `oof_children` is also an output param: candidates
  // that don't belong in this fragment are left in the output vector, to be
  // handled by a subsequent fragment.
  void PlaceOutOfFlowItems(const GridLayoutData& layout_data,
                           LayoutUnit block_size,
                           HeapVector<Member<LayoutBox>>& oof_children);

  // Helper that calls the method above for the entire grid sizing tree. If
  // `only_for_grid_axis` is true, only the grid axis is re-initialized.
  void InitializeTrackSizes(GridSizingTree* sizing_tree,
                            bool only_for_grid_axis = false) const;

  // Creates a sizing tree based on the given `sizing_constraint` and
  // populates `sizing_tree` with the result. If
  // `should_apply_inline_size_containment` is true, build tracks without using
  // any items. `opt_oof_children` is an optional vector of out-of-flow direct
  // children of the grid-lanes container that this method will populate.
  // `needs_intrinsic_track_size` is an out parameter set to true if we hit an
  // intrinsic sized track within a repeat() definition and need to run an
  // additional track sizing pass to calculate the intrinsic track size.
  void ComputeSizingTreeInGridAxis(
      SizingConstraint sizing_constraint,
      const bool should_apply_inline_size_containment,
      GridSizingTree* sizing_tree,
      bool& needs_intrinsic_track_size,
      HeapVector<Member<LayoutBox>>* opt_oof_children = nullptr,
      bool* opt_needs_additional_pass = nullptr);

  // Helper that calls the method above for the entire grid sizing tree. If
  // `only_for_grid_axis` is true, only the subgrids' grid-axis tracks are
  // re-completed.
  void CompleteTrackSizingAlgorithm(
      SizingConstraint sizing_constraint,
      GridSizingTree* sizing_tree,
      bool needs_intrinsic_track_size,
      bool only_for_grid_axis = false,
      bool* opt_needs_additional_pass = nullptr) const;

  // Completes track sizing for the standalone axis of subgrids in
  // `sizing_subtree`. This only applies when the grid-lanes' grid axis is rows
  // (or when the standalone axis is columns); for column grid-lanes the
  // standalone-axis (row) sizing is handled later because Grid requires columns
  // to be sized before rows.
  void CompleteTrackSizingAlgorithmInStandaloneAxis(
      const GridSizingSubtree& sizing_subtree,
      SizingConstraint sizing_constraint) const;

  // Rebuilds an auto-placed subgrid's inherited track collection against
  // the resolved parent tracks at its placed position. For grid subgrids,
  // also re-runs track sizing on the standalone axis so any sizes derived
  // from the subgridded tracks (e.g., aspect-ratio children) observe the
  // resolved values.
  //
  // `subgrid_axis_direction` is the subgridded axis in the subgrid's own
  // coordinates.
  template <typename LayoutAlgorithmType>
  void RebuildSubgridLayoutDataForResolvedPlacement(
      const GridItemData& subgrid_item,
      const GridLayoutData& parent_layout_data,
      const GridSizingSubtree& child_sizing_subtree,
      GridTrackSizingDirection subgrid_axis_direction,
      SizingConstraint sizing_constraint) const;

  // Returns the existing layout subtree or a copy with refreshed inherited
  // tracks for a grid-lanes child. Used when laying out nested subgrids within
  // a grid-lanes subgrid.
  GridLayoutSubtree* RefreshSubgridInheritedTracksForResolvedPlacement(
      const GridItemData& subgrid_item,
      const GridLayoutData& parent_layout_data,
      GridLayoutSubtree* layout_subtree) const;

  // Rebuilds a regular grid child's sizing tree to re-size its standalone
  // tracks. Used when laying out nested subgrids within a grid-lanes subgrid.
  GridSizingTree BuildSubgridSizingTreeForResolvedPlacement(
      const GridItemData& subgrid_item,
      const GridLayoutData& parent_layout_data,
      SizingConstraint sizing_constraint) const;

  // Resolves non-definite track sizes for the grid axis.
  void ComputeUsedTrackSizes(const GridSizingSubtree& sizing_subtree,
                             SizingConstraint sizing_constraint,
                             bool needs_intrinsic_track_size) const;

  // Performs the final baseline alignment pass of a sizing subtree in the grid
  // axis.
  void ComputeBaselineAlignment(const GridLayoutTree* layout_tree,
                                const GridSizingSubtree& sizing_subtree);

  // Helper that calls the method above for the entire grid sizing tree.
  void CompleteFinalBaselineAlignment(GridSizingTree* sizing_tree);

  // Populate `sizing_tree` with the track sizes of an auto repeat that has
  // intrinsic track size(s). This method assumes that such an auto repeat
  // exists in the sizing tree's track collection.
  void CalculateIntrinsicTrackSizes(GridSizingTree& sizing_tree) const;

  // If `intrinsic_repeat_track_sizes` is non-null, this indicates the track
  // size(s) to use for intrinsic sized track(s) inside a repeat() track
  // definition. If we hit an intrinsic sized track within a repeat() definition
  // and don't provide `intrinsic_repeat_track_sizes`, then
  // `needs_intrinsic_track_size` will be set to true, indicating that another
  // track sizing pass will be required once we've computed the intrinsic track
  // size.
  wtf_size_t ComputeAutomaticRepetitions(
      const HashMap<GridTrackSize, LayoutUnit>* intrinsic_repeat_track_sizes,
      bool& needs_intrinsic_track_size) const;

  // From https://drafts.csswg.org/css-grid-3/#track-sizing-performance:
  //   "... synthesize a virtual masonry item that has the maximum of every
  //   intrinsic size contribution among the items in that group."
  // This method returns a collection of virtual items, with empty intrinsic
  // contribution sizes, as these get calculated after track initialization has
  // occurred. If `needs_intrinsic_track_size` is true, that means that we are
  // in the first track size pass required to compute intrinsic track sizes
  // within a repeat definition, which requires adjustments to virtual item
  // creation and track sizing per
  // https://www.w3.org/TR/css-grid-3/#masonry-intrinsic-repeat.
  VirtualItems* BuildVirtualGridLanesItems(
      const GridLineResolver& line_resolver,
      const GridItems& grid_lanes_items,
      const bool needs_intrinsic_track_size,
      const wtf_size_t auto_repetition_count,
      wtf_size_t& start_offset) const;

  // Computes the block-axis contribution of a virtual grid-lanes item for track
  // sizing. Also computes a baseline shim for the item and sets `baseline_shim`
  // to that value, which accounts for extra space needed to align the item's
  // baseline with the shared baseline of its track.
  LayoutUnit ComputeGridLanesItemBlockContribution(
      const GridSizingSubtree& sizing_subtree,
      GridTrackSizingDirection track_direction,
      SizingConstraint sizing_constraint,
      const ConstraintSpace space_for_measure,
      GridItemData* virtual_item,
      const bool needs_intrinsic_track_size,
      LayoutUnit shared_baseline,
      LayoutUnit& baseline_shim) const;

  ConstraintSpace CreateConstraintSpace(
      const GridItemData& grid_lanes_item,
      const LogicalSize& containing_size,
      const LogicalSize& fixed_available_size,
      LayoutResultCacheSlot result_cache_slot,
      const GridLayoutSubtree* opt_layout_subtree = nullptr,
      bool min_block_size_should_encompass_intrinsic_size = false,
      std::optional<LayoutUnit> opt_child_block_offset = std::nullopt) const;

  // Return the inline contribution of `subgridded_item` calculated to either
  // the min-width or the max-width based on `sizing_constraint`.
  // `opt_layout_subtree` supplies the child's finalized geometry so grid-lanes
  // subgrids compute their inline contribution using inherited tracks.
  // `sizing_subtree` may be empty except for regular grid subgrids, which
  // require it to compute intrinsic track sizes in their standalone axis.
  LayoutUnit CalculateItemInlineContribution(
      const GridSizingSubtree& sizing_subtree,
      const SubgriddedItemData& subgridded_item,
      SizingConstraint sizing_constraint,
      const GridLayoutSubtree* opt_layout_subtree);

  // Stacking measurement preserves the inherited grid-axis constraint, even
  // when that axis is inline in the item's writing mode.
  ConstraintSpace CreateConstraintSpaceForMeasure(
      const SubgriddedItemData& subgridded_item,
      std::optional<LayoutUnit> opt_fixed_inline_size = std::nullopt,
      bool make_grid_axis_definite = false,
      bool is_for_min_max_sizing = false,
      const GridLayoutSubtree* opt_layout_subtree = nullptr,
      bool is_for_subgrid_stacking = false) const;

  // Computes the shared baseline for items within a single virtual item group
  // (i.e., items that share the same span and baseline alignment). Returns the
  // maximum baseline among all items in the group.
  LayoutUnit ComputeSharedBaselineForGroup(
      const GridSizingSubtree& sizing_subtree,
      const GridItems::GridItemDataVector& group_items,
      GridTrackSizingDirection grid_axis_direction,
      SizingConstraint sizing_constraint) const;

  // From https://drafts.csswg.org/css-grid-3/#track-sizing-performance:
  //   "... synthesize a virtual masonry item that has the maximum of every
  //   intrinsic size contribution among the items in that group."
  // This method calculates the intrinsic contribution sizes and per-track
  // shared baselines for each virtual item group and updates the corresponding
  // virtual item(s) associated with each group accordingly, which will be used
  // to resolve the grid axis' track sizes. If `needs_intrinsic_track_size` is
  // true, that means that we are in the first track size pass required to
  // compute intrinsic track sizes within a repeat definition, which requires
  // adjustments to virtual item creation and track sizing per
  // https://www.w3.org/TR/css-grid-3/#masonry-intrinsic-repeat.
  void MeasureVirtualGridLanesItems(const GridSizingSubtree& sizing_subtree,
                                    SizingConstraint sizing_constraint,
                                    bool needs_intrinsic_track_size) const;

  // Lays out `grid_lanes_item` for measurement using `space_for_measure`. If
  // the available inline size is indefinite (e.g., for an orthogonal virtual
  // item), falls back to using the item's max-content contribution as its
  // inline size.
  const LayoutResult* LayoutItemForMeasureWithFallback(
      const GridSizingSubtree& sizing_subtree,
      GridItemData* grid_lanes_item,
      const ConstraintSpace& space_for_measure,
      SizingConstraint sizing_constraint) const;

  LayoutUnit ComputeIntrinsicBlockSizeIgnoringChildren();

  LayoutUnit ComputeSubgridStackingSize(const GridSizingSubtree& sizing_subtree,
                                        SizingConstraint sizing_constraint);

  // Returns the item's stacking-axis size when measuring a grid-lanes subgrid
  // with a regular grid parent.
  LayoutUnit ComputeSubgridItemStackingSize(
      const GridSizingSubtree& child_subtree,
      const SubgriddedItemData& item,
      const ConstraintSpace& space,
      SizingConstraint sizing_constraint);

  // For a `track-reverse` scroll container whose track area overflows, bake the
  // reversed shift into the grid-axis track offsets, so the tracks land in
  // negative coordinates and scrollable overflow originates from the end edge.
  void ApplyTrackReverseOverflowShift(GridLayoutData* layout_data,
                                      LayoutUnit total_intrinsic_block_size);

  GridLanesGapGeometryState ComputeGapGeometryState(
      LayoutUnit stacking_axis_gap,
      LayoutUnit effective_stacking_axis_size,
      LayoutUnit content_alignment_translation,
      bool is_fill_reverse) const;

  std::optional<LayoutUnit> contain_intrinsic_block_size_;
  LayoutUnit intrinsic_block_size_;
  LayoutUnit stacking_axis_size_;
  HeapVector<Member<EarlyBreak>> column_early_breaks_;
  FragmentationState* row_growth_relayout_state_ = nullptr;

  LogicalSize grid_lanes_available_size_;
  LogicalSize grid_lanes_min_available_size_;
  LogicalSize grid_lanes_max_available_size_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_LANES_GRID_LANES_LAYOUT_ALGORITHM_H_
