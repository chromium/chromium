// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_LANES_GRID_LANES_GAP_ACCUMULATOR_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_LANES_GRID_LANES_GAP_ACCUMULATOR_H_

#include <optional>

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/grid_lane_data.h"
#include "third_party/blink/renderer/platform/geometry/layout_unit.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

namespace blink {

class BoxFragmentBuilder;
class ComputedStyle;
class CrossGap;
class GapGeometry;
class GridLanesGapGeometry;
class GridLayoutTrackCollection;
struct BoxStrut;
struct GridLanesOccupancyEvent;
struct LogicalRect;

// Placement-derived inputs used to build grid-lanes gap geometry.
// TODO(layout-dev): Investigate if making this Oilpan-allocated improves
// performance.
struct GridLanesGapGeometryState {
  struct StackingContentBounds {
    LayoutUnit start;
    LayoutUnit end;
  };

  LayoutUnit stacking_gap;
  LayoutUnit border_scrollbar_padding_start;
  LayoutUnit effective_stacking_size;
  LayoutUnit content_alignment_translation;
  bool is_fill_reverse = false;
  std::optional<StackingContentBounds> explicit_content_bounds;
};

// One committed piece of an in-flow item, shared by every lane it spans.
struct GridLanesCommittedGapItem {
  DISALLOW_NEW();

  void Trace(Visitor* visitor) const { visitor->Trace(item); }
  // Offset that maps a stitched coordinate anchored at this item's start or
  // end border edge to fragment-local coordinates. Includes both the
  // fragment's stitched-offset translation and any fragmentation shift.
  LayoutUnit StitchedToLocalStartOffset() const;
  LayoutUnit StitchedToLocalEndOffset() const;

  Member<const GridLanesItemData> item;
  // Fragment-local border-box offsets, excluding relative positioning and
  // margins.
  LayoutUnit border_box_block_start;
  LayoutUnit border_box_block_end;
  bool has_box_start;
  bool has_box_end;
  bool is_overflow_only;
};

// Builds gap-decoration geometry and related state for grid-lanes.
// Real cross gaps are stacking-axis gutters based on placement before item
// self-alignment. Artificial cross gaps record final item boundaries and
// positions one stacking gap before and after spanners.
class CORE_EXPORT GridLanesGapAccumulator {
  STACK_ALLOCATED();

 public:
  explicit GridLanesGapAccumulator(const ComputedStyle& style);

  // Builds `MainGap` geometry for gutters between grid-axis tracks, parallel to
  // the stacking axis. See
  // `third_party/blink/renderer/core/layout/gap/README.md` for Blink's
  // Main/Cross model.
  void BuildMainGaps(const GridLayoutTrackCollection& grid_axis_tracks);

  bool HasMainGaps() const;

  // Builds `CrossGap` geometry and empty openings from the placed-item lane
  // graph.
  const GapGeometry* FinalizeGapGeometry(const GridLanesDataVector& grid_lanes,
                                         const GridLanesGapGeometryState& state,
                                         LayoutUnit stacking_content_start,
                                         LayoutUnit stacking_content_end,
                                         const BoxFragmentBuilder& builder);

  // Builds geometry from the children committed to one accepted fragment.
  const GapGeometry* FinalizeFragmentGapGeometry(
      const GridLanesGapGeometryState& state,
      const HeapVector<GridLanesCommittedGapItem>& items,
      const BoxFragmentBuilder& builder);

 private:
  enum class StackingAxisClipping {
    kNone,
    kFragment,
  };

  struct FragmentBreakBounds {
    LayoutUnit block_start = LayoutUnit::Min();
    LayoutUnit block_end = LayoutUnit::Max();

    bool Contains(LayoutUnit start, LayoutUnit end) const {
      return start >= block_start && end <= block_end;
    }
  };

  // Per-lane item summary used to build empty openings, artificial boundaries,
  // and spanner blocking without reading back into the lane graph.
  struct LaneItem {
    wtf_size_t child_index;
    LayoutUnit forward_stacking_start;
    // Placement end in forward stacking order (includes trailing stacking gap).
    LayoutUnit forward_stacking_end;
    bool is_item_start = false;
    bool is_spanner = false;
    bool has_box_start = true;
    bool has_box_end = true;
    bool has_gutter_before = false;
    bool has_gutter_after = false;
  };
  struct Lane {
    Vector<LaneItem> items;
    Vector<CrossGap> gutters;
  };
  // Minimum opening size directly below each item across its spanned lanes,
  // indexed by builder child index.
  using ItemAlignmentSpaces = Vector<ItemAlignmentSpace>;

  // Final stacking-axis offset of the gutter preceding `item`.
  LayoutUnit FinalGutterCenter(const GridLanesItemData& item,
                               const GridLanesGapGeometryState& state) const;

  bool HasCrossGaps() const;

  // Reads final child border-box bounds in both logical axes, including
  // stretch.
  LogicalRect FinalItemBounds(wtf_size_t child_index,
                              const BoxFragmentBuilder& builder) const;

  // Computes each item's minimum available stacking-axis alignment space across
  // its spanned lanes, matching `GridLanesRunningPositions`'s alignment rules.
  ItemAlignmentSpaces ComputeItemAlignmentSpaces(
      const Vector<Lane>& lanes,
      const GridLanesGapGeometryState& state,
      wtf_size_t item_count) const;

  // Stores empty placement openings in every non-collapsed lane.
  // We consider an opening empty if no item is above it, or if the item above
  // it has no available alignment space across its whole span. Otherwise the
  // whole opening is occupied.
  void BuildEmptyOpenings(const Vector<Lane>& lanes,
                          const ItemAlignmentSpaces& item_alignment_spaces,
                          const GridLanesGapGeometryState& state);

  // Builds ordered cross gaps for final item bounds and positions one stacking
  // gap before and after spanners. Redundant spanner offsets are filtered
  // before creating cross gaps. Item-boundary types require available alignment
  // space. Actual item entry/exit events are stored separately in `occupancy`.
  // Non-start spanner entries also record spans blocking the preceding main
  // gap in `blocked_intervals`.
  Vector<CrossGap> BuildArtificialCrossGaps(
      wtf_size_t compact_track_index,
      const Vector<Lane>& lanes,
      const ItemAlignmentSpaces& item_alignment_spaces,
      const GridLanesGapGeometryState& state,
      const BoxFragmentBuilder& builder,
      StackingAxisClipping clipping,
      Vector<GridLanesOccupancyEvent>& occupancy,
      Vector<TrackOpeningCoordinates>& blocked_intervals) const;

  // Merges ordered gutters and boundaries into geometry for adjacent main gaps.
  void AppendLaneCrossGaps(const Vector<CrossGap>& gutters,
                           const Vector<CrossGap>& boundaries,
                           wtf_size_t compact_track_index);

  // Appends one real cross gap at `center` in the lane at
  // `compact_track_index`.
  void AppendGutter(LayoutUnit center,
                    wtf_size_t compact_track_index,
                    Vector<CrossGap>& lane_cross_gaps) const;

  // Records spanner-blocked ranges between two lanes.
  // Spanners in the current lane that also cover the previous lane block the
  // main gap between them, with stacking-axis clearance on each side.
  void RecordMainGapSegmentStates(
      wtf_size_t main_gap_index,
      LayoutUnit stacking_gap,
      Vector<TrackOpeningCoordinates>& blocked_intervals);

  // Flattens one lane's item tree and collects its ordered placement gutters.
  Lane CollectLane(const GridLanesDataVector& grid_lanes,
                   wtf_size_t raw_track_index,
                   wtf_size_t compact_track_index,
                   const GridLanesGapGeometryState& state) const;

  // Flattens the lane graph and collects ordered placement gutters by lane.
  void CollectLaneEntries(const GridLanesDataVector& grid_lanes,
                          const GridLanesGapGeometryState& state,
                          Vector<Lane>& lanes);

  // Resolves the stacking-axis content box for one column fragment.
  // Returns std::nullopt when the resulting content interval is empty.
  static std::optional<GridLanesGapGeometryState::StackingContentBounds>
  ComputeFragmentContentBounds(
      const HeapVector<GridLanesCommittedGapItem>& items,
      const BoxFragmentBuilder& builder,
      const BoxStrut& border_scrollbar_padding,
      const FragmentBreakBounds& break_bounds);

  // Records each committed piece in its spanned lanes. Gutter adjacency uses
  // placement order, not the final positions of the boxes.
  void CollectFragmentLaneItems(
      const HeapVector<GridLanesCommittedGapItem>& fragment_items,
      Vector<Lane>& lanes) const;

  // Computes fragment-local row gutters from adjacent committed pieces.
  void BuildFragmentLaneGaps(
      const GridLanesGapGeometryState& state,
      const HeapVector<GridLanesCommittedGapItem>& fragment_items,
      const FragmentBreakBounds& break_bounds,
      Vector<Lane>& lanes);

  // Builds real and artificial `CrossGap`s grouped by track in ascending track
  // order, and records spanner-blocked ranges between neighboring lanes.
  const GapGeometry* BuildCrossGaps(
      const Vector<Lane>& lanes,
      const ItemAlignmentSpaces& item_alignment_spaces,
      const GridLanesGapGeometryState& state,
      const BoxFragmentBuilder& builder,
      StackingAxisClipping clipping);

  // Records stacking-axis content bounds and gutter size on `gap_geometry_`.
  void SetStackingAxisGeometry(LayoutUnit start,
                               LayoutUnit end,
                               LayoutUnit stacking_gap);
  GridLanesGapGeometry* gap_geometry_;

  const GridLayoutTrackCollection* tracks_ = nullptr;
};

}  // namespace blink

WTF_ALLOW_CLEAR_UNUSED_SLOTS_WITH_MEM_FUNCTIONS(
    blink::GridLanesCommittedGapItem)

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_LANES_GRID_LANES_GAP_ACCUMULATOR_H_
