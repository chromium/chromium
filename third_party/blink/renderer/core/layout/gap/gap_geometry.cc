// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/gap/gap_geometry.h"

#include <algorithm>

#include "base/notreached.h"
#include "third_party/blink/renderer/core/css/css_gap_decoration_property_utils.h"
#include "third_party/blink/renderer/core/layout/gap/gap_utils.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/style/gap_data_list.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder_stream.h"

namespace blink {

bool GapGeometry::operator==(const GapGeometry& other) const {
  // The container types must be equal before the subclass comparison below.
  if (container_type_ != other.container_type_ ||
      inline_gap_size_ != other.inline_gap_size_ ||
      block_gap_size_ != other.block_gap_size_ ||
      min_gap_offset_ != other.min_gap_offset_ ||
      max_gap_offset_ != other.max_gap_offset_ ||
      spanner_main_gap_count_ != other.spanner_main_gap_count_ ||
      gap_placement_reversal_ != other.gap_placement_reversal_ ||
      content_inline_start_ != other.content_inline_start_ ||
      content_inline_end_ != other.content_inline_end_ ||
      content_block_start_ != other.content_block_start_ ||
      content_block_end_ != other.content_block_end_ ||
      main_direction_ != other.main_direction_ ||
      main_gaps_ != other.main_gaps_ || cross_gaps_ != other.cross_gaps_) {
    return false;
  }

  return HasEqualSubclassFields(other);
}

bool GapGeometry::IsPaintableGap(GridTrackSizingDirection direction,
                                 wtf_size_t gap_index) const {
  return IsMainDirection(direction) ? !main_gaps_[gap_index].IsSpannerMainGap()
                                    : !cross_gaps_[gap_index].IsArtificial();
}

wtf_size_t GapGeometry::PaintableGapCount(
    GridTrackSizingDirection direction) const {
  if (IsMainDirection(direction)) {
    CHECK_LE(spanner_main_gap_count_, main_gaps_.size());
    return main_gaps_.size() - spanner_main_gap_count_;
  }
  if (GetContainerType() != kGridLanes || cross_gaps_.empty()) {
    return cross_gaps_.size();
  }

  // The last non-collapsed lane has index MainGapCount(). Its cumulative slot
  // range ends at the total paintable cross-gap count.
  const GapIndexRange last_lane_range =
      PaintableCrossGapRangeForOwner(MainGapCount());
  return last_lane_range.start + last_lane_range.count;
}

wtf_size_t GapGeometry::CountSpannerMainGaps(const MainGaps& main_gaps) {
  wtf_size_t count = 0;
  for (const MainGap& main_gap : main_gaps) {
    if (main_gap.IsSpannerMainGap()) {
      ++count;
    }
  }
  return count;
}

bool GapGeometry::NeedsDecorationValueAssignmentMapping(
    GridTrackSizingDirection track_direction) const {
  // Grid-lanes `CrossGap`s use lane-local assignment slots, so each lane must
  // map its first geometric gap back to slot zero, even without reversal.
  if (GetContainerType() == kGridLanes && !IsMainDirection(track_direction)) {
    return true;
  }
  if (!gap_placement_reversal_) {
    return false;
  }
  return !IsMainDirection(track_direction) ||
         gap_placement_reversal_->reverse_main_assignment_order;
}

GapGeometry::DecorationValueCursor::DecorationValueCursor(
    const GapGeometry& gap_geometry,
    const PhysicalBoxFragment& box_fragment,
    GridTrackSizingDirection track_direction)
    : gap_geometry_(gap_geometry), track_direction_(track_direction) {
  CHECK_EQ(&gap_geometry, box_fragment.GetGapGeometry());
  if (!gap_geometry.IsMainDirection(track_direction)) {
    if (gap_geometry.CrossGapsHaveOwners()) {
      cross_gap_owner_index_ = 0u;
    }
    // A stored assignment gives each cross gap its slot in the full container's
    // sequence, so use the stored count and skip stitching.
    if (const StoredCrossGapDecorationValues* stored_values =
            gap_geometry.GetStoredCrossGapDecorationValues()) {
      gap_slot_count_ = stored_values->gap_slot_count;
      return;
    }
  }
  // We only need to check rows because fragmentation splits the box along
  // the block axis. A row gap suppressed at a break still uses a slot, so
  // later row gaps keep their decoration values.
  if (track_direction == kForRows && !box_fragment.IsOnlyForNode()) {
    if (const std::optional<wtf_size_t> stitched_count =
            gap_geometry.StitchedRowGapCount(box_fragment)) {
      gap_slot_count_ = *stitched_count;
      fragment_to_stitch_ = &box_fragment;
      return;
    }
  }
  gap_slot_count_ = gap_geometry.PaintableGapCount(track_direction);
}

GapGeometry::DecorationValueAssignment
GapGeometry::DecorationValueCursor::AdvanceToGap(wtf_size_t gap_index) {
  CHECK(gap_geometry_.IsPaintableGap(track_direction_, gap_index));
  if (cross_gap_owner_index_) {
    gap_geometry_.AdvanceCrossGapOwnerCursor(gap_index,
                                             *cross_gap_owner_index_);
  }
  const wtf_size_t paint_order_gap_index = paint_order_gap_index_++;
  // The owner tells column flex which line's starting row gap index to use.
  const wtf_size_t stitched_gap_index =
      fragment_to_stitch_ ? gap_geometry_.StitchedRowGapIndex(
                                *fragment_to_stitch_, paint_order_gap_index,
                                cross_gap_owner_index_)
                          : paint_order_gap_index;
  return gap_geometry_.DecorationValueAssignmentForGap(
      track_direction_, gap_index, stitched_gap_index, gap_slot_count_,
      cross_gap_owner_index_);
}

wtf_size_t GapGeometry::StitchedRowGapIndex(
    const PhysicalBoxFragment& box_fragment,
    wtf_size_t paint_order_gap_index,
    std::optional<wtf_size_t> cross_gap_owner_index) const {
  NOTREACHED();
}

GapGeometry::DecorationValueAssignment
GapGeometry::DecorationValueAssignmentForGap(
    GridTrackSizingDirection track_direction,
    wtf_size_t fragment_relative_gap_index,
    wtf_size_t stitched_gap_index,
    wtf_size_t gap_slot_count,
    std::optional<wtf_size_t> cross_gap_owner_index) const {
  CHECK_LT(stitched_gap_index, gap_slot_count);

  if (IsMainDirection(track_direction)) {
    // Main gaps use one container-wide assignment sequence for their color,
    // style, and width lists. If placement reverses their order, mirror the
    // stitched gap index before selecting values from those lists.
    const wtf_size_t decoration_value_index =
        NeedsDecorationValueAssignmentMapping(track_direction)
            ? DecorationValueIndexForReversedMainGap(stitched_gap_index,
                                                     gap_slot_count)
            : stitched_gap_index;
    return {decoration_value_index, gap_slot_count};
  }

  // Each entry in `StoredCrossGapDecorationValues::value_indices` stores the
  // `CrossGap`'s index in the complete decoration value sequence after flex
  // reversals are applied. This can differ from `stitched_gap_index`, which
  // remains in geometric paint order. Use the entry keyed by
  // `fragment_relative_gap_index` because fragmentation can change the gap's
  // fragment-relative geometric index.
  if (const StoredCrossGapDecorationValues* stored_values =
          GetStoredCrossGapDecorationValues()) {
    CHECK_EQ(gap_slot_count, stored_values->gap_slot_count);
    CHECK_LT(fragment_relative_gap_index, stored_values->value_indices.size());
    return {stored_values->value_indices[fragment_relative_gap_index],
            gap_slot_count};
  }

  // Grid-lanes assigns gap-decoration values to `CrossGap`s independently per
  // lane. Rules never continue across lanes, so the owning lane's `CrossGap`
  // count replaces the container-wide `gap_slot_count`.
  if (GetContainerType() == kGridLanes) {
    CHECK(cross_gap_owner_index.has_value());
    const GapIndexRange owner_range =
        PaintableCrossGapRangeForOwner(*cross_gap_owner_index);
    CHECK_GE(stitched_gap_index, owner_range.start);
    wtf_size_t local_decoration_value_index =
        stitched_gap_index - owner_range.start;
    CHECK_LT(local_decoration_value_index, owner_range.count);

    if (gap_placement_reversal_ &&
        gap_placement_reversal_->reverse_within_owner) {
      // `fill-reverse` starts assignment at the opposite end of each lane, so
      // mirror the lane-local index within that lane's slot sequence.
      local_decoration_value_index =
          owner_range.count - 1 - local_decoration_value_index;
    }
    return {local_decoration_value_index, owner_range.count};
  }

  // Flex `CrossGap`s are assigned from one sequence spanning the whole
  // container.
  if (!NeedsDecorationValueAssignmentMapping(track_direction)) {
    return {stitched_gap_index, gap_slot_count};
  }
  CHECK(cross_gap_owner_index.has_value());
  return {DecorationValueIndexForCrossGap(
              stitched_gap_index, CrossGapRangeForOwner(*cross_gap_owner_index),
              gap_slot_count),
          gap_slot_count};
}

void GapGeometry::AdvanceCrossGapOwnerCursor(wtf_size_t cross_gap_index,
                                             wtf_size_t& owner_index) const {
  const wtf_size_t main_gap_count = MainGapCount();
  while (owner_index < main_gap_count) {
    const MainGap& main_gap = main_gaps_[owner_index];
    if (main_gap.HasCrossGapsBefore() &&
        cross_gap_index <= main_gap.GetCrossGapBeforeEnd()) {
      return;
    }
    ++owner_index;
  }
}

GapGeometry::GapIndexRange GapGeometry::CrossGapRangeForOwner(
    wtf_size_t owner_index) const {
  if (main_gaps_.empty()) {
    CHECK_EQ(owner_index, 0u);
    CHECK(!cross_gaps_.empty());
    return {0, cross_gaps_.size()};
  }

  if (owner_index < main_gaps_.size()) {
    const MainGap& main_gap = main_gaps_[owner_index];
    CHECK(main_gap.HasCrossGapsBefore());
    return {main_gap.GetCrossGapBeforeStart(),
            main_gap.GetCrossGapBeforeCount()};
  }

  CHECK_EQ(owner_index, main_gaps_.size());
  const MainGap& last_main_gap = main_gaps_.back();
  CHECK(last_main_gap.HasCrossGapsAfter());
  return {last_main_gap.GetCrossGapAfterStart(),
          last_main_gap.GetCrossGapAfterCount()};
}

wtf_size_t GapGeometry::DecorationValueIndexForReversedMainGap(
    wtf_size_t stitched_gap_index,
    wtf_size_t gap_slot_count) const {
  CHECK(gap_placement_reversal_);
  CHECK(gap_placement_reversal_->reverse_main_assignment_order);
  CHECK_LT(stitched_gap_index, gap_slot_count);
  // Mirror the zero-based geometric index within the assignment sequence, so
  // the first geometric gap uses the last slot and vice versa.
  return gap_slot_count - 1 - stitched_gap_index;
}

wtf_size_t GapGeometry::DecorationValueIndexForCrossGap(
    wtf_size_t stitched_gap_index,
    GapIndexRange line_range,
    wtf_size_t gap_slot_count) const {
  CHECK(gap_placement_reversal_);
  CHECK_LT(stitched_gap_index, gap_slot_count);
  CHECK_GE(stitched_gap_index, line_range.start);
  CHECK_LE(line_range.count, gap_slot_count - line_range.start);

  // Geometric order is the order in which gaps are stored and painted, based
  // on their logical positions in the container.
  const wtf_size_t geometric_index_in_line =
      stitched_gap_index - line_range.start;
  CHECK_LT(geometric_index_in_line, line_range.count);

  // Next, reverse the gap's index within its line for a reversed
  // `flex-direction`.
  wtf_size_t placement_index_in_line = geometric_index_in_line;
  if (gap_placement_reversal_->reverse_within_owner) {
    placement_index_in_line = line_range.count - 1 - placement_index_in_line;
  }

  // Finally, move the complete line group to its placement-order position for
  // `wrap-reverse`.
  const wtf_size_t line_start_in_placement_order =
      gap_placement_reversal_->reverse_main_assignment_order
          ? gap_slot_count - line_range.start - line_range.count
          : line_range.start;
  const wtf_size_t decoration_value_index =
      line_start_in_placement_order + placement_index_in_line;
  return decoration_value_index;
}

void GapGeometry::UpdateGapBounds(LayoutUnit offset,
                                  GridTrackSizingDirection direction) {
  if (direction == kForColumns) {
    min_gap_offset_.inline_offset =
        std::min(min_gap_offset_.inline_offset, offset);
    max_gap_offset_.inline_offset =
        std::max(max_gap_offset_.inline_offset, offset);
  } else {
    min_gap_offset_.block_offset =
        std::min(min_gap_offset_.block_offset, offset);
    max_gap_offset_.block_offset =
        std::max(max_gap_offset_.block_offset, offset);
  }
}

void GapGeometry::UpdateCrossGapBounds(const CrossGap& gap) {
  // Artificial cross gaps (grid-lanes item/spanner boundaries) are never
  // painted as cross rules, so they can't overflow.
  if (gap.IsArtificial()) {
    return;
  }
  const GridTrackSizingDirection cross_direction =
      OppositeDirection(main_direction_);
  UpdateGapBounds(gap.GetGapOffset(cross_direction), cross_direction);
  // Flex and multicol store a rule endpoint in the other coordinate. Grid
  // leaves it unused, and grid-lanes stores a lane coordinate instead.
  if (container_type_ == kFlex || container_type_ == kMultiColumn) {
    UpdateGapBounds(gap.GetGapOffset(main_direction_), main_direction_);
  }
}

void GapGeometry::RecomputeGapBounds() {
  min_gap_offset_ = {LayoutUnit::Max(), LayoutUnit::Max()};
  max_gap_offset_ = {LayoutUnit::Min(), LayoutUnit::Min()};
  for (const MainGap& gap : main_gaps_) {
    UpdateGapBounds(gap.GetGapOffset(), main_direction_);
  }
  for (const CrossGap& gap : cross_gaps_) {
    UpdateCrossGapBounds(gap);
  }
}

PhysicalRect GapGeometry::ComputeInkOverflowForGaps(
    WritingDirectionMode writing_direction,
    const PhysicalSize& container_size,
    LayoutUnit inline_thickness,
    LayoutUnit block_thickness,
    const GapDecorationInkOutsets& outsets) const {
  // One of the two gap lists must be non-empty. If both are empty,
  // it means there are no gaps in the container, hence we wouldn't have a
  // gap geometry.
  CHECK(!main_gaps_.empty() || !cross_gaps_.empty());

  const LayoutUnit inline_min =
      std::min({content_inline_start_, content_inline_end_,
                min_gap_offset_.inline_offset});
  const LayoutUnit inline_max =
      std::max({content_inline_start_, content_inline_end_,
                max_gap_offset_.inline_offset});
  const LayoutUnit block_min = std::min(
      {content_block_start_, content_block_end_, min_gap_offset_.block_offset});
  const LayoutUnit block_max = std::max(
      {content_block_start_, content_block_end_, max_gap_offset_.block_offset});

  // Inflate the bounds to account for the gap decorations thickness and any
  // negative insets that push decorations past the content box edges.
  const LayoutUnit inline_start =
      inline_min - (inline_thickness / 2 + outsets.inline_start);
  const LayoutUnit inline_end = inline_max +
                                (inline_thickness - inline_thickness / 2) +
                                outsets.inline_end;
  const LayoutUnit block_start =
      block_min - (block_thickness / 2 + outsets.block_start);
  const LayoutUnit block_end =
      block_max + (block_thickness - block_thickness / 2) + outsets.block_end;

  WritingModeConverter converter(writing_direction, container_size);
  PhysicalRect overflow(
      converter.ToPhysical(LogicalOffset(inline_start, block_start),
                           PhysicalSize()),
      PhysicalSize());
  // Unite opposite physical corners directly so saturated bounds favor physical
  // right/bottom across RTL and vertical writing modes.
  overflow.UniteEvenIfEmpty(
      PhysicalRect(converter.ToPhysical(LogicalOffset(inline_end, block_end),
                                        PhysicalSize()),
                   PhysicalSize()));
  return overflow;
}

LayoutUnit GapGeometry::MaxInsetWidthBound(
    GridTrackSizingDirection direction) const {
  // Column rules cross row gaps; row rules cross column gaps.
  const LayoutUnit base_size =
      direction == kForColumns ? block_gap_size_ : inline_gap_size_;

  if (!IsMainDirection(direction)) {
    return base_size;
  }

  const LayoutUnit single_gap_size =
      std::max(base_size, MaxCrossGapSize().value_or(LayoutUnit::Min()));

  // Grid and multicol cross gaps align across the container, so junctions are
  // never wider than one gap. In flex and grid-lanes, cross gaps on adjacent
  // lines or lanes need not align and can overlap along a main gap, and
  // percentage insets resolve against that combined overlap window.
  if ((container_type_ == ContainerType::kFlex ||
       container_type_ == ContainerType::kGridLanes) &&
      !main_gaps_.empty()) {
    const GridTrackSizingDirection cross_direction =
        OppositeDirection(direction);
    const wtf_size_t paintable_cross_gaps = PaintableGapCount(cross_direction);
    if (paintable_cross_gaps >= 2) {
      const LayoutUnit cross_min = cross_direction == kForColumns
                                       ? min_gap_offset_.inline_offset
                                       : min_gap_offset_.block_offset;
      const LayoutUnit cross_max = cross_direction == kForColumns
                                       ? max_gap_offset_.inline_offset
                                       : max_gap_offset_.block_offset;
      DCHECK_LE(cross_min, cross_max);
      // An overlap window cannot exceed the outer extent from the first to the
      // last cross gap, or the combined width of all paintable cross gaps.
      const LayoutUnit first_to_last_gap_width =
          (cross_max - cross_min) + single_gap_size;
      const LayoutUnit total_cross_gap_width =
          single_gap_size * paintable_cross_gaps;
      return std::min(first_to_last_gap_width, total_cross_gap_width);
    }
  }
  return single_gap_size;
}

String GapGeometry::ToString(bool verbose) const {
  StringBuilder builder;
  builder << "MainGaps: [";
  for (const auto& main_gap : main_gaps_) {
    builder << main_gap.ToString(verbose) << ", ";
  }
  builder << "] ";
  builder << "CrossGaps: [";
  for (const auto& cross_gap : cross_gaps_) {
    builder << cross_gap.ToString(verbose) << ", ";
  }
  builder << "] ";
  return builder.ReleaseString();
}

LayoutUnit GapGeometry::ComputeInsetEnd(
    const ComputedStyle& style,
    bool is_cap_intersection,
    bool is_column_gap,
    bool is_main,
    bool has_joining_decoration,
    LayoutUnit cross_gap_width,
    LayoutUnit cross_decoration_width) const {
  // Inset values are used to offset the end points of gap decorations.
  // Percentage values are resolved against the crossing gap width of the
  // intersection point.
  // https://drafts.csswg.org/css-gaps-1/#propdef-column-rule-inset
  const Length& inset =
      is_cap_intersection ? (is_column_gap ? style.ColumnRuleInsetCapEnd()
                                           : style.RowRuleInsetCapEnd())
                          : (is_column_gap ? style.ColumnRuleInsetJunctionEnd()
                                           : style.RowRuleInsetJunctionEnd());

  if (inset.IsOverlapJoin()) {
    return ComputeOverlapJoinInset(has_joining_decoration, is_main,
                                   cross_gap_width, cross_decoration_width);
  }
  return ValueForLength(inset, cross_gap_width);
}

LayoutUnit GapGeometry::ComputeInsetStart(
    const ComputedStyle& style,
    bool is_cap_intersection,
    bool is_column_gap,
    bool is_main,
    bool has_joining_decoration,
    LayoutUnit cross_gap_width,
    LayoutUnit cross_decoration_width) const {
  // Inset values are used to offset the end points of gap decorations.
  // Percentage values are resolved against the crossing gap width of the
  // intersection point.
  // https://drafts.csswg.org/css-gaps-1/#propdef-column-rule-inset
  const Length& inset =
      is_cap_intersection
          ? (is_column_gap ? style.ColumnRuleInsetCapStart()
                           : style.RowRuleInsetCapStart())
          : (is_column_gap ? style.ColumnRuleInsetJunctionStart()
                           : style.RowRuleInsetJunctionStart());

  if (inset.IsOverlapJoin()) {
    return ComputeOverlapJoinInset(has_joining_decoration, is_main,
                                   cross_gap_width, cross_decoration_width);
  }
  return ValueForLength(inset, cross_gap_width);
}

LayoutUnit GapGeometry::ComputeOverlapJoinInset(
    bool has_joining_decoration,
    bool is_main,
    LayoutUnit cross_gap_width,
    LayoutUnit cross_decoration_width) const {
  if (!has_joining_decoration) {
    return LayoutUnit();
  }

  if (!OverlapJoinUsesCrossDecorationWidth(is_main)) {
    return -cross_gap_width / 2;
  }

  // Otherwise, extend by half the cross gap width plus half the cross
  // decoration width to meet the crossing rule's far edge.
  return (-cross_gap_width / 2) - (cross_decoration_width / 2);
}

void GapGeometry::SetContentInlineOffsets(LayoutUnit start_offset,
                                          LayoutUnit end_offset) {
  content_inline_start_ = start_offset;
  content_inline_end_ = end_offset;
}

void GapGeometry::SetContentBlockOffsets(LayoutUnit start_offset,
                                         LayoutUnit end_offset) {
  content_block_start_ = start_offset;
  content_block_end_ = end_offset;
}

LayoutUnit GapGeometry::GetGapCenterOffset(GridTrackSizingDirection direction,
                                           wtf_size_t gap_index) const {
  if (IsMainDirection(direction)) {
    LayoutUnit center = GetMainGaps()[gap_index].GetGapOffset();
    return center;
  } else {
    return direction == kForColumns
               ? GetCrossGaps()[gap_index].GetGapOffset().inline_offset
               : GetCrossGaps()[gap_index].GetGapOffset().block_offset;
  }
}

void GapGeometry::GenerateIntersectionListForGap(
    GridTrackSizingDirection direction,
    wtf_size_t gap_index,
    std::optional<wtf_size_t> cross_gap_owner_index,
    RuleVisibilityItems rule_visibility,
    Vector<GapIntersection>& intersections) const {
  // Reset the buffer's logical size but keep capacity, so we can reuse
  // a single Vector across loop iterations without reallocating.
  intersections.Shrink(0);
  if (IsMainDirection(direction)) {
    BuildMainIntersectionList(direction, gap_index, rule_visibility,
                              intersections);
  } else {
    BuildCrossIntersectionList(direction, gap_index, cross_gap_owner_index,
                               intersections);
  }
}

void GapGeometry::BuildMainIntersectionList(
    GridTrackSizingDirection direction,
    wtf_size_t gap_index,
    RuleVisibilityItems rule_visibility,
    Vector<GapIntersection>& intersections) const {
  GapSegmentStateCursor cursor(
      GetGapSegmentStateRangesForGap(direction, gap_index));
  if (!IsPaintableGap(direction, gap_index)) {
    return;
  }

  GenerateMainIntersectionList(direction, gap_index, rule_visibility, cursor,
                               intersections);
  // Grid-lanes generates actual occupancy only for
  // `rule-visibility-items: between`. Its visibility hook adds
  // placement-opening state for `rule-visibility-items: around`.
  MarkEmptySegments(direction, gap_index, rule_visibility, intersections);
}

void GapGeometry::GenerateMainIntersectionListForGridAndMulticol(
    GridTrackSizingDirection direction,
    GapSegmentStateCursor& cursor,
    Vector<GapIntersection>& intersections) const {
  intersections.reserve(GetCrossGaps().size() + 2);

  LayoutUnit content_start =
      direction == kForColumns ? content_block_start_ : content_inline_start_;
  intersections.emplace_back(content_start, cursor.GetNextGapSegmentState());

  // Grid tracks and multicol columns align, so every main gap intersects every
  // cross gap.
  CHECK_EQ(GetMainDirection(), kForRows);
  for (const auto& cross_gap : GetCrossGaps()) {
    intersections.emplace_back(cross_gap.GetGapOffset().inline_offset,
                               cursor.GetNextGapSegmentState());
  }

  LayoutUnit content_end =
      direction == kForColumns ? content_block_end_ : content_inline_end_;
  intersections.emplace_back(content_end, cursor.GetNextGapSegmentState());
}

void GapGeometry::BuildCrossIntersectionList(
    GridTrackSizingDirection direction,
    wtf_size_t gap_index,
    std::optional<wtf_size_t> cross_gap_owner_index,
    Vector<GapIntersection>& intersections) const {
  GapSegmentStateCursor cursor(
      GetGapSegmentStateRangesForGap(direction, gap_index));

  GenerateCrossIntersectionList(direction, gap_index, cross_gap_owner_index,
                                cursor, intersections);
}

bool GapGeometry::IsIntersectionAtContainerEdge(
    wtf_size_t gap_index,
    wtf_size_t intersection_index,
    wtf_size_t intersection_count,
    bool is_main_gap,
    const Vector<GapIntersection>& intersections) const {
  CHECK_GT(intersection_count, 0u);
  const wtf_size_t last_intersection_index = intersection_count - 1;
  // For main-axis gaps, and for grid and multicol cross-axis gaps, the first
  // and last intersections are considered edges.
  if (is_main_gap || GetContainerType() == ContainerType::kGrid ||
      GetContainerType() == ContainerType::kMultiColumn) {
    return intersection_index == 0 ||
           intersection_index == last_intersection_index;
  }

  if (GetContainerType() == ContainerType::kGridLanes) {
    CHECK(!is_main_gap);
    // An intersection in grid-lanes is at the container edge iff it carries no
    // `main_gap_index` association.
    return !intersections[intersection_index].HasMainGapIndex();
  }

  if (GetContainerType() == ContainerType::kFlex) {
    CHECK(!is_main_gap);
    // For flex cross-axis gaps:
    // - First, determine the edge state of the gap (start, end, or both).
    // - Based on this state, decide which intersections qualify as edges:
    //     * kBoth: Both first and last intersections are edges.
    //     * kStart: Only the first intersection is an edge.
    //     * kEnd: Only the last intersection is an edge.
    CrossGap::EdgeIntersectionState cross_gap_edge_state =
        GetCrossGaps()[gap_index].GetEdgeIntersectionState();
    if (cross_gap_edge_state == CrossGap::EdgeIntersectionState::kBoth) {
      return intersection_index == 0 ||
             intersection_index == last_intersection_index;
    } else if (cross_gap_edge_state ==
               CrossGap::EdgeIntersectionState::kStart) {
      return intersection_index == 0;
    } else if (cross_gap_edge_state == CrossGap::EdgeIntersectionState::kEnd) {
      return intersection_index == last_intersection_index;
    }
  }

  return false;
}

bool GapGeometry::IsSpannerBoundaryIntersection(wtf_size_t intersection_index,
                                                bool is_main_gap) const {
  // Junction intersection `i` of a multicol `CrossGap` corresponds to main gap
  // `i - 1`. Only multicol has spanner main gaps.
  if (spanner_main_gap_count_ == 0 || is_main_gap || intersection_index == 0 ||
      intersection_index > main_gaps_.size()) {
    return false;
  }

  return main_gaps_[intersection_index - 1].IsSpannerMainGap();
}

bool GapGeometry::IsCapIntersection(
    GridTrackSizingDirection cross_direction,
    wtf_size_t gap_index,
    wtf_size_t intersection_index,
    bool is_main_gap,
    RuleVisibilityItems rule_visibility,
    RuleVisibilityItems cross_rule_visibility,
    const Vector<GapIntersection>& intersections) const {
  return IsIntersectionAtContainerEdge(gap_index, intersection_index,
                                       intersections.size(), is_main_gap,
                                       intersections) ||
         IsSpannerBoundaryIntersection(intersection_index, is_main_gap) ||
         intersections[intersection_index].IsArtificial() ||
         !CSSGapDecorationUtils::HasCrossGapSegment(
             cross_direction, gap_index, intersection_index, rule_visibility,
             cross_rule_visibility, *this, intersections);
}

Vector<int> GapGeometry::ResolveCrossDecorationWidths(
    const PhysicalBoxFragment& box_fragment,
    GridTrackSizingDirection cross_direction,
    const GapDataList<int>& cross_rule_widths) const {
  CHECK_EQ(this, box_fragment.GetGapGeometry());

  // Keep one entry per stored gap so intersection lookups can index directly by
  // geometric gap index. Non-paintable entries stay 0 and consume no slots.
  const wtf_size_t cross_gap_count = GapCount(cross_direction);
  Vector<int> widths(cross_gap_count, 0);
  // Skip cursor and accessor setup when there are no paintable gaps in this
  // direction (for example, empty axes, spanner boundaries, or artificial
  // cross gaps), so all entries remain 0.
  if (!PaintableGapCount(cross_direction)) {
    return widths;
  }

  DecorationValueCursor cursor(*this, box_fragment, cross_direction);
  GapDataListValueAccessor<int> accessor(cross_rule_widths.GetGapDataList(),
                                         cursor.InitialGapSlotCount());
  cursor.ForEachPaintableGap([&](wtf_size_t gap_index,
                                 DecorationValueAssignment assignment,
                                 std::optional<wtf_size_t>) {
    // Update the slot count per assignment so `repeat(auto, ...)` resolves
    // against each lane's gutter count in grid-lanes.
    accessor.SetGapSlotCount(assignment.gap_count);
    widths[gap_index] = accessor.ValueAt(assignment.value_index);
  });
  return widths;
}

LayoutUnit GapGeometry::GetCrossDecorationWidthForIntersection(
    wtf_size_t gap_index,
    wtf_size_t intersection_index,
    bool is_main_gap,
    const Vector<GapIntersection>& intersections,
    const Vector<int>& cross_decoration_widths) const {
  CHECK(OverlapJoinUsesCrossDecorationWidth(is_main_gap));
  CHECK(!IsIntersectionAtContainerEdge(gap_index, intersection_index,
                                       intersections.size(), is_main_gap,
                                       intersections));
  CHECK(!IsSpannerBoundaryIntersection(intersection_index, is_main_gap));
  CHECK(!intersections[intersection_index].IsArtificial());

  if (is_main_gap) {
    if (const std::optional<LayoutUnit> cross_decoration_width =
            CrossDecorationWidthAtMainGapIntersection(
                gap_index, intersection_index, intersections,
                cross_decoration_widths)) {
      return *cross_decoration_width;
    }
  }

  // For flex cross gaps, the intersection carries the associated main gap
  // index directly, since cross gaps don't map 1:1 to main gaps by position.
  // Grid-lanes `CrossGap` interior points likewise carry a `main_gap_index`.
  const GapIntersection& intersection = intersections[intersection_index];
  if (intersection.HasMainGapIndex()) {
    CHECK(GetContainerType() == ContainerType::kGridLanes ||
          GetContainerType() == ContainerType::kFlex);
    return LayoutUnit(cross_decoration_widths[intersection.GetMainGapIndex()]);
  }

  // For grid and multicol, junction intersection `i` corresponds to cross gap
  // `i - 1`.
  CHECK_GT(intersection_index, 0u);
  return LayoutUnit(cross_decoration_widths[intersection_index - 1]);
}

LayoutUnit GapGeometry::GetMaxInsetWidth(
    GridTrackSizingDirection track_direction,
    wtf_size_t gap_index,
    wtf_size_t intersection_index,
    bool is_main_gap,
    const Vector<GapIntersection>& intersections) const {
  const GapIntersection& intersection = intersections[intersection_index];
  // Flex and grid-lanes main-direction overlap intersections use the full
  // window. Other intersections use the width of the crossing gutter.
  if ((GetContainerType() != ContainerType::kFlex &&
       GetContainerType() != ContainerType::kGridLanes) ||
      !IsMainDirection(track_direction) || !intersection.HasOverlapState()) {
    return GetCrossWidthForIntersection(track_direction, gap_index,
                                        intersection_index, is_main_gap,
                                        intersections);
  }

  CHECK(!IsIntersectionAtContainerEdge(gap_index, intersection_index,
                                       intersections.size(), is_main_gap,
                                       intersections));

  // For flex and grid-lanes main-direction overlap intersections, compute the
  // interior width as the size of the overlap window, which is defined by the
  // two intersections that bound it. The start and end of the window are
  // determined by their offsets and crossing gutter widths. The opening and
  // closing intersections are adjacent in the list.
  const wtf_size_t opening_index = intersection.IsOverlapWindowOpen()
                                       ? intersection_index
                                       : intersection_index - 1;
  const GapIntersection& open_intersection = intersections[opening_index];
  const GapIntersection& close_intersection = intersections[opening_index + 1];
  CHECK(open_intersection.IsOverlapWindowOpen());
  CHECK(close_intersection.IsOverlapWindowClose());

  // TODO(javiercon): Use one formula for flex and grid-lanes. The flex formula
  // halves each width, and `LayoutUnit` division truncates, so it can truncate
  // twice. Halving the sum of the widths truncates only once, but the sum must
  // not saturate.

  // Grid lanes' gutters have a uniform width.
  if (GetContainerType() == ContainerType::kGridLanes) {
    return close_intersection.GetOffset() - open_intersection.GetOffset() +
           GetCrossWidthForIntersection(track_direction, gap_index,
                                        intersection_index, is_main_gap,
                                        intersections);
  }

  const LayoutUnit open_gap_width =
      CrossingGapSizeAt(track_direction, gap_index, open_intersection);
  const LayoutUnit close_gap_width =
      CrossingGapSizeAt(track_direction, gap_index, close_intersection);

  return close_intersection.GetOffset() + (close_gap_width / 2) -
         (open_intersection.GetOffset() - (open_gap_width / 2));
}

LayoutUnit GapGeometry::GetCrossWidthForIntersection(
    GridTrackSizingDirection track_direction,
    wtf_size_t gap_index,
    wtf_size_t intersection_index,
    bool is_main_gap,
    const Vector<GapIntersection>& intersections) const {
  if (IsIntersectionAtContainerEdge(gap_index, intersection_index,
                                    intersections.size(), is_main_gap,
                                    intersections) ||
      IsSpannerBoundaryIntersection(intersection_index, is_main_gap) ||
      intersections[intersection_index].IsArtificial()) {
    return LayoutUnit();
  }

  return CrossingGapSizeAt(track_direction, gap_index,
                           intersections[intersection_index]);
}

LayoutUnit GapGeometry::CrossingGapSizeAt(
    GridTrackSizingDirection track_direction,
    wtf_size_t gap_index,
    const GapIntersection& intersection) const {
  if (IsMainDirection(track_direction)) {
    if (const std::optional<LayoutUnit> cross_gap_size =
            CrossGapSizeAtMainGapIntersection(gap_index, intersection)) {
      return *cross_gap_size;
    }
  }

  return track_direction == kForRows ? GetInlineGapSize() : GetBlockGapSize();
}

GapSegmentState GapGeometry::GetIntersectionGapSegmentState(
    GridTrackSizingDirection track_direction,
    wtf_size_t primary_index,
    wtf_size_t secondary_index) const {
  const GapSegmentStateRanges* gap_segment_state_ranges =
      GetGapSegmentStateRangesForGap(track_direction, primary_index);

  // If no ranges exist for this gap, assume `kNone` (both sides
  // occupied).
  if (!gap_segment_state_ranges) {
    return GapSegmentState(GapSegmentState::kNone);
  }

  // Binary search to find the range containing `secondary_index`.
  // TODO(crbug.com/440123087): We still need this call for when computing the
  // cross gap state ranges for certain scenarios (like `overlap-join`). We
  // potentially can get rid of the binary search here and instead simply call
  // `BlockedStatusFromGapStates` by using a cursor to compute the status of the
  // relevant cross gap / intersection pair of each `GapIntersection` object,
  // similar to what we are doing with the `GapSegmentStateCursor` when
  // generating the intersection lists.
  auto it = std::lower_bound(
      gap_segment_state_ranges->begin(), gap_segment_state_ranges->end(),
      secondary_index,
      [](const auto& range, wtf_size_t index) { return range.end <= index; });

  if (it != gap_segment_state_ranges->end() && secondary_index >= it->start &&
      secondary_index < it->end) {
    return it->state;
  }

  return GapSegmentState(GapSegmentState::kNone);
}

bool GapGeometry::IsTrackCovered(GridTrackSizingDirection track_direction,
                                 wtf_size_t primary_index,
                                 wtf_size_t secondary_index) const {
  GapSegmentState gap_state = GetIntersectionGapSegmentState(
      track_direction, primary_index, secondary_index);

  return gap_state.HasGapStatus(GapSegmentState::kBlocked);
}

BlockedStatus GapGeometry::GetIntersectionBlockedStatus(
    GridTrackSizingDirection track_direction,
    wtf_size_t primary_index,
    wtf_size_t secondary_index,
    const Vector<GapIntersection>& intersections) const {
  BlockedStatus status;

  if (secondary_index > 0 &&
      IsTrackCovered(track_direction, primary_index, secondary_index - 1)) {
    status.SetBlockedStatus(BlockedStatus::kBlockedBefore);
  }

  if (IsTrackCovered(track_direction, primary_index, secondary_index)) {
    status.SetBlockedStatus(BlockedStatus::kBlockedAfter);
  }

  return status;
}

// static
BlockedStatus GapGeometry::BlockedStatusFromGapStates(
    const Vector<GapIntersection>& intersections,
    wtf_size_t index) {
  CHECK_LT(index, intersections.size());
  BlockedStatus status;
  if (index > 0 && intersections[index - 1].SegmentState().HasGapStatus(
                       GapSegmentState::kBlocked)) {
    status.SetBlockedStatus(BlockedStatus::kBlockedBefore);
  }
  if (intersections[index].SegmentState().HasGapStatus(
          GapSegmentState::kBlocked)) {
    status.SetBlockedStatus(BlockedStatus::kBlockedAfter);
  }
  return status;
}

const GapSegmentStateRanges* GapGeometry::GetGapSegmentStateRangesForGap(
    GridTrackSizingDirection track_direction,
    wtf_size_t gap_index) const {
  if (IsMainDirection(track_direction)) {
    CHECK_LT(gap_index, main_gaps_.size());
    if (main_gaps_[gap_index].HasGapSegmentStateRanges()) {
      return &main_gaps_[gap_index].GetGapSegmentStateRanges();
    }
  } else {
    CHECK_LT(gap_index, cross_gaps_.size());
    if (cross_gaps_[gap_index].HasGapSegmentStateRanges()) {
      return &cross_gaps_[gap_index].GetGapSegmentStateRanges();
    }
  }
  return nullptr;
}

}  // namespace blink
