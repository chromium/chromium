// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/grid/grid_layout_utils.h"

#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/layout/block_node.h"
#include "third_party/blink/renderer/core/layout/box_fragment_builder.h"
#include "third_party/blink/renderer/core/layout/constraint_space.h"
#include "third_party/blink/renderer/core/layout/disable_layout_side_effects_scope.h"
#include "third_party/blink/renderer/core/layout/gap/gap_geometry.h"
#include "third_party/blink/renderer/core/layout/geometry/box_strut.h"
#include "third_party/blink/renderer/core/layout/geometry/logical_offset.h"
#include "third_party/blink/renderer/core/layout/geometry/logical_size.h"
#include "third_party/blink/renderer/core/layout/geometry/static_position.h"
#include "third_party/blink/renderer/core/layout/grid/grid_item.h"
#include "third_party/blink/renderer/core/layout/grid/grid_line_resolver.h"
#include "third_party/blink/renderer/core/layout/grid/grid_node.h"
#include "third_party/blink/renderer/core/layout/grid/grid_track_collection.h"
#include "third_party/blink/renderer/core/layout/grid/grid_track_sizing_algorithm.h"
#include "third_party/blink/renderer/core/layout/grid/layout_grid.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/grid_lanes_layout_algorithm.h"
#include "third_party/blink/renderer/core/layout/length_utils.h"
#include "third_party/blink/renderer/core/layout/logical_box_fragment.h"
#include "third_party/blink/renderer/core/style/grid_track_list.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"

namespace blink {

GridTrackGapData BuildGridTrackGapData(
    const GridLayoutTrackCollection& track_collection,
    GridTrackGapType gap_type,
    GapGeometry& gap_geometry) {
  const Vector<LayoutUnit> line_positions =
      LayoutGrid::ComputeExpandedPositions(track_collection);

  GridTrackGapData gap_data;
  gap_data.track_count = line_positions.size() - 1;
  if (!track_collection.HasNonCollapsedLine()) {
    return gap_data;
  }

  gap_data.content_start = line_positions.front();
  gap_data.content_end = line_positions.back();

  // Interior lines are an upper bound because collapsed ranges emit no gaps.
  const wtf_size_t reserve_hint =
      gap_data.track_count > 1 ? gap_data.track_count - 1 : 0;
  gap_data.gap_line_indices.ReserveInitialCapacity(reserve_hint);
  if (gap_type == GridTrackGapType::kMain) {
    gap_geometry.ReserveMainGaps(reserve_hint);
  } else {
    gap_geometry.ReserveCrossGaps(reserve_hint);
  }

  const wtf_size_t first_non_collapsed_line =
      track_collection.FirstNonCollapsedLineIndex();
  const LayoutUnit gutter_size = track_collection.GutterSize();
  const wtf_size_t range_count = track_collection.RangeCount();

  // CSS Gaps defines intersections at gap centers.
  // https://www.w3.org/TR/css-gaps-1/#gap-intersection-point
  for (wtf_size_t range_index = 0; range_index < range_count; ++range_index) {
    // Skip collapsed ranges, as they don't contribute to the gap geometry.
    if (track_collection.RangeProperties(range_index)
            .HasProperty(TrackSpanProperties::kIsCollapsed)) {
      continue;
    }

    const wtf_size_t start_line = track_collection.RangeStartLine(range_index);
    const wtf_size_t end_line =
        start_line + track_collection.RangeTrackCount(range_index);
    wtf_size_t line_index = start_line;

    // The first non-collapsed range's leading line is the outer edge of the
    // grid content, so it's not a gap and we skip it. The trailing outer edge
    // is excluded naturally by the `line_index < end_line` bound on the inner
    // loop below.
    if (start_line == first_non_collapsed_line) {
      ++line_index;
    }

    constexpr float kMidpointDivisor = 2.0f;
    for (; line_index < end_line; ++line_index) {
      const LayoutUnit center_offset = LayoutUnit(
          line_positions[line_index] - gutter_size / kMidpointDivisor);
      gap_data.gap_line_indices.push_back(line_index);
      if (gap_type == GridTrackGapType::kMain) {
        gap_geometry.AddMainGap(center_offset);
      } else {
        gap_geometry.AddCrossGap(LogicalOffset(center_offset, LayoutUnit()));
      }
    }
  }
  CHECK_EQ(gap_data.gap_line_indices.size(),
           gap_type == GridTrackGapType::kMain ? gap_geometry.MainGapCount()
                                               : gap_geometry.CrossGapCount());
  return gap_data;
}

LayoutUnit GetTrackBaseline(const GridItemData& grid_item,
                            const GridLayoutData& layout_data,
                            GridTrackSizingDirection track_direction) {
  // "If a box spans multiple shared alignment contexts, then it participates
  //  in first/last baseline alignment within its start-most/end-most shared
  //  alignment context along that axis"
  // https://www.w3.org/TR/css-align-3/#baseline-sharing-group
  const auto& [begin_set_index, end_set_index] =
      grid_item.SetIndices(track_direction);

  return (grid_item.BaselineGroup(track_direction) == BaselineGroup::kMajor)
             ? layout_data.MajorBaseline(track_direction, begin_set_index)
             : layout_data.MinorBaseline(track_direction, end_set_index - 1);
}

LayoutUnit GetLogicalBaseline(const LogicalBoxFragment& baseline_fragment,
                              FontBaseline font_baseline,
                              bool is_last_baseline) {
  return is_last_baseline
             ? baseline_fragment.BlockSize() -
                   baseline_fragment.LastBaselineOrSynthesize(font_baseline)
             : baseline_fragment.FirstBaselineOrSynthesize(font_baseline);
}

void SetTrackBaseline(const GridItemData& grid_item,
                      GridTrackSizingDirection track_direction,
                      LayoutUnit baseline,
                      GridLayoutData& layout_data) {
  // "If a box spans multiple shared alignment contexts, then it participates
  //  in first/last baseline alignment within its start-most/end-most shared
  //  alignment context along that axis"
  // https://www.w3.org/TR/css-align-3/#baseline-sharing-group
  const auto& [begin_set_index, end_set_index] =
      grid_item.SetIndices(track_direction);

  if (grid_item.BaselineGroup(track_direction) == BaselineGroup::kMajor) {
    layout_data.SetMajorBaseline(track_direction, begin_set_index, baseline);
  } else {
    layout_data.SetMinorBaseline(track_direction, end_set_index - 1, baseline);
  }
}

LayoutUnit GetExtraMarginForBaseline(const BoxStrut& margins,
                                     const SubgriddedItemData& subgridded_item,
                                     GridTrackSizingDirection track_direction,
                                     WritingMode writing_mode) {
  const auto& track_collection = (track_direction == kForColumns)
                                     ? subgridded_item.Columns(writing_mode)
                                     : subgridded_item.Rows(writing_mode);
  const auto& [begin_set_index, end_set_index] =
      subgridded_item->SetIndices(track_collection.Direction());

  const LayoutUnit subgrid_extra_margin =
      (subgridded_item->BaselineGroup(track_direction) == BaselineGroup::kMajor)
          ? track_collection.StartExtraMargin(begin_set_index)
          : track_collection.EndExtraMargin(end_set_index);

  return subgrid_extra_margin +
         (subgridded_item->IsLastBaselineSpecified(track_direction)
              ? margins.block_end
              : margins.block_start);
}

void StoreItemBaseline(const LogicalBoxFragment& baseline_fragment,
                       GridTrackSizingDirection track_direction,
                       FontBaseline font_baseline,
                       LayoutUnit extra_margin,
                       GridLayoutData& layout_data,
                       GridItemData& item) {
  const bool has_synthesized_baseline =
      !baseline_fragment.FirstBaseline().has_value();
  item.SetAlignmentFallback(track_direction, has_synthesized_baseline);

  const LayoutUnit item_baseline =
      GetLogicalBaseline(baseline_fragment, font_baseline,
                         item.IsLastBaselineSpecified(track_direction));
  const LayoutUnit total_baseline = extra_margin + item_baseline;

  SetTrackBaseline(item, track_direction, total_baseline, layout_data);
}

void MeasureAndStoreItemBaseline(const LayoutResult& result,
                                 GridItemData& item,
                                 const SubgriddedItemData& subgridded_item,
                                 const ConstraintSpace& space,
                                 GridTrackSizingDirection track_direction,
                                 FontBaseline font_baseline,
                                 WritingMode writing_mode,
                                 GridLayoutData& layout_data) {
  const LogicalBoxFragment baseline_fragment(
      item.BaselineWritingDirection(track_direction),
      To<PhysicalBoxFragment>(result.GetPhysicalFragment()));

  item.SetAlignmentFallback(track_direction,
                            !baseline_fragment.FirstBaseline().has_value());
  if (!item.IsBaselineAligned(track_direction)) {
    return;
  }

  const LayoutUnit extra_margin = GetExtraMarginForBaseline(
      ComputeMarginsFor(space, item.node.Style(),
                        item.BaselineWritingDirection(track_direction)),
      subgridded_item, track_direction, writing_mode);

  StoreItemBaseline(baseline_fragment, track_direction, font_baseline,
                    extra_margin, layout_data, item);
}

LayoutUnit ComputeBaselineOffset(const GridItemData& grid_item,
                                 const GridLayoutData& layout_data,
                                 const LogicalBoxFragment& baseline_fragment,
                                 const LogicalBoxFragment& fragment,
                                 FontBaseline font_baseline,
                                 GridTrackSizingDirection track_direction,
                                 LayoutUnit available_size) {
  if (!grid_item.IsBaselineAligned(track_direction)) {
    return LayoutUnit();
  }

  // The baseline offset is the difference between the grid item's baseline
  // and its track baseline.
  const LayoutUnit baseline_delta =
      GetTrackBaseline(grid_item, layout_data, track_direction) -
      GetLogicalBaseline(baseline_fragment, font_baseline,
                         grid_item.IsLastBaselineSpecified(track_direction));

  if (grid_item.BaselineGroup(track_direction) == BaselineGroup::kMajor) {
    return baseline_delta;
  }

  // BaselineGroup::kMinor
  const LayoutUnit item_size = (track_direction == kForColumns)
                                   ? fragment.InlineSize()
                                   : fragment.BlockSize();
  return available_size - baseline_delta - item_size;
}

const LayoutResult* LayoutGridItemForMeasure(
    const GridItemData& grid_item,
    const ConstraintSpace& constraint_space,
    SizingConstraint sizing_constraint,
    bool is_measure_after_layout) {
  const auto& node = grid_item.node;

  // Disable side effects during MinMax computation to avoid potential "MinMax
  // after layout" crashes. This is not necessary during the layout pass, and
  // would have a negative impact on performance if used there.
  //
  // For grid-lanes subgrid baseline alignment, which measures items *after*
  // their fragments have been stored, writing back would leave an ancestor's
  // cached fragment referencing a fragment the box no longer owns. Those
  // callers set `is_measure_after_layout` to keep side effects disabled.
  //
  // TODO(ikilpatrick): For subgrid, ideally we don't want to disable side
  // effects as it may impact performance significantly; this issue can be
  // avoided by introducing additional cache slots (see crbug.com/1272533).
  std::optional<DisableLayoutSideEffectsScope> disable_side_effects;
  if (!node.GetLayoutBox()->NeedsLayout() &&
      (is_measure_after_layout ||
       sizing_constraint != SizingConstraint::kLayout ||
       grid_item.is_parent_subgrid)) {
    disable_side_effects.emplace();
  }
  return node.Layout(constraint_space);
}

void ComputeAvailableSizes(const BoxStrut& border_scrollbar_padding,
                           const BlockNode& node,
                           const ConstraintSpace& constraint_space,
                           const BoxFragmentBuilder& container_builder,
                           LogicalSize& available_size,
                           LogicalSize& min_available_size,
                           LogicalSize& max_available_size) {
  // If our inline-size is indefinite, compute the min/max inline-sizes.
  if (available_size.inline_size == kIndefiniteSize) {
    const LayoutUnit border_scrollbar_padding_sum =
        border_scrollbar_padding.InlineSum();

    const MinMaxSizes sizes = ComputeMinMaxInlineSizes(
        constraint_space, node, container_builder.BorderPadding(),
        /*auto_min_length=*/nullptr, [](SizeType) -> MinMaxSizesResult {
          // If we've reached here we are inside the `ComputeMinMaxSizes` pass,
          // and also have something like "min-width: min-content". This is
          // cyclic. Just return indefinite.
          return {{kIndefiniteSize, kIndefiniteSize},
                  /* depends_on_block_constraints */ false};
        });

    min_available_size.inline_size =
        (sizes.min_size - border_scrollbar_padding_sum).ClampNegativeToZero();
    max_available_size.inline_size =
        (sizes.max_size == LayoutUnit::Max())
            ? sizes.max_size
            : (sizes.max_size - border_scrollbar_padding_sum)
                  .ClampNegativeToZero();
  }

  // And similar for the min/max block-sizes.
  if (available_size.block_size == kIndefiniteSize) {
    const LayoutUnit border_scrollbar_padding_sum =
        border_scrollbar_padding.BlockSum();
    const MinMaxSizes sizes = ComputeInitialMinMaxBlockSizes(
        constraint_space, node, container_builder.BorderPadding());

    min_available_size.block_size =
        (sizes.min_size - border_scrollbar_padding_sum).ClampNegativeToZero();
    max_available_size.block_size =
        (sizes.max_size == LayoutUnit::Max())
            ? sizes.max_size
            : (sizes.max_size - border_scrollbar_padding_sum)
                  .ClampNegativeToZero();
  }
}

wtf_size_t CalculateAutomaticRepetitions(
    const GridTrackList& track_list,
    const LayoutUnit gutter_size,
    LayoutUnit available_size,
    LayoutUnit min_available_size,
    LayoutUnit max_available_size,
    const HashMap<GridTrackSize, LayoutUnit>* intrinsic_repeat_track_sizes) {
  DCHECK(track_list.HasAutoRepeater());

  if (available_size == kIndefiniteSize) {
    available_size = min_available_size;
  } else {
    max_available_size = available_size;
  }

  LayoutUnit auto_repeater_size;
  LayoutUnit non_auto_specified_size;
  for (wtf_size_t repeater_index = 0;
       repeater_index < track_list.RepeaterCount(); ++repeater_index) {
    const GridTrackRepeater::RepeatType repeat_type =
        track_list.RepeatType(repeater_index);
    const bool is_auto_repeater = repeat_type == GridTrackRepeater::kAutoFill ||
                                  repeat_type == GridTrackRepeater::kAutoFit;

    LayoutUnit repeater_size;
    const wtf_size_t repeater_track_count =
        track_list.RepeatSize(repeater_index);

    for (wtf_size_t i = 0; i < repeater_track_count; ++i) {
      const GridTrackSize& track_size =
          track_list.RepeatTrackSize(repeater_index, i);

      const bool is_track_size_intrinsic =
          track_size.IsTrackDefinitionIntrinsic();
      if (is_track_size_intrinsic && !intrinsic_repeat_track_sizes) {
        return 0;
      }

      std::optional<LayoutUnit> fixed_min_track_breadth;
      if (track_size.HasFixedMinTrackBreadth()) {
        fixed_min_track_breadth.emplace(MinimumValueForLength(
            track_size.MinTrackBreadth(), available_size));
      }

      std::optional<LayoutUnit> fixed_max_track_breadth;
      if (track_size.HasFixedMaxTrackBreadth()) {
        fixed_max_track_breadth.emplace(MinimumValueForLength(
            track_size.MaxTrackBreadth(), available_size));
      }

      LayoutUnit track_contribution;
      if (is_track_size_intrinsic) {
        auto it = intrinsic_repeat_track_sizes->find(track_size);
        CHECK_NE(it, intrinsic_repeat_track_sizes->end());
        track_contribution = it->value;
      } else if (fixed_max_track_breadth && fixed_min_track_breadth) {
        track_contribution =
            std::max(*fixed_max_track_breadth, *fixed_min_track_breadth);
      } else if (fixed_max_track_breadth) {
        track_contribution = *fixed_max_track_breadth;
      } else if (fixed_min_track_breadth) {
        track_contribution = *fixed_min_track_breadth;
      }

      // For the purpose of finding the number of auto-repeated tracks in a
      // standalone axis, the UA must floor the track size to a UA-specified
      // value to avoid division by zero. It is suggested that this floor be
      // 1px.
      if (is_auto_repeater) {
        track_contribution = std::max(LayoutUnit(1), track_contribution);
      }

      repeater_size += track_contribution + gutter_size;
    }

    if (!is_auto_repeater) {
      non_auto_specified_size +=
          repeater_size * track_list.RepeatCount(repeater_index, 0);
    } else {
      DCHECK_EQ(0, auto_repeater_size);
      auto_repeater_size = repeater_size;
    }
  }

  DCHECK_GT(auto_repeater_size, 0);

  // We can compute the number of repetitions by satisfying the expression
  // below. Notice that we subtract an extra |gutter_size| since it was included
  // in the contribution for the last set in the collection.
  //   available_size =
  //       (repetitions * auto_repeater_size) +
  //       non_auto_specified_size - gutter_size
  //
  // Solving for repetitions we have:
  //   repetitions =
  //       available_size - (non_auto_specified_size - gutter_size) /
  //       auto_repeater_size
  non_auto_specified_size -= gutter_size;

  // First we want to allow as many repetitions as possible, up to the max
  // available-size. Only do this if we have a definite max-size.
  // If a definite available-size was provided, |max_available_size| will be
  // set to that value.
  if (max_available_size != LayoutUnit::Max()) {
    // Use floor to ensure that the auto repeater sizes goes under the max
    // available-size.
    const int count = FloorToInt(
        (max_available_size - non_auto_specified_size) / auto_repeater_size);
    return (count <= 0) ? 1u : count;
  }

  // Next, consider the min available-size, which was already used to floor
  // |available_size|. Use ceil to ensure that the auto repeater size goes
  // above this min available-size.
  const int count = CeilToInt((available_size - non_auto_specified_size) /
                              auto_repeater_size);
  return (count <= 0) ? 1u : count;
}

namespace {

// TODO(yanlingwang): Update this method to use direct individual track size
// queries once GridLayoutTrackCollection supports storing and querying
// individual track sizes, rather than computing them from set offsets.
Vector<std::div_t> ComputeTrackSizesInRange(
    const GridLayoutTrackCollection& track_collection,
    const wtf_size_t range_begin_set_index,
    const wtf_size_t range_set_count) {
  Vector<std::div_t> track_sizes;
  track_sizes.ReserveInitialCapacity(range_set_count);

  const wtf_size_t ending_set_index = range_begin_set_index + range_set_count;
  for (wtf_size_t i = range_begin_set_index; i < ending_set_index; ++i) {
    // Set information is stored as offsets. To determine the size of a single
    // track in a given set, first determine the total size the set takes up
    // by finding the difference between the offsets and subtracting the gutter
    // size for each track in the set.
    LayoutUnit set_size =
        track_collection.GetSetOffset(i + 1) - track_collection.GetSetOffset(i);
    const wtf_size_t set_track_count = track_collection.GetSetTrackCount(i);

    DCHECK_GE(set_size, 0);
    set_size = (set_size - track_collection.GutterSize() * set_track_count)
                   .ClampNegativeToZero();

    // Once we have determined the size of the set, we can find the size of a
    // given track by dividing the `set_size` by the `set_track_count`.
    DCHECK_GT(set_track_count, 0u);
    track_sizes.emplace_back(std::div(set_size.RawValue(), set_track_count));
  }
  return track_sizes;
}

// For out of flow items that are located in the middle of a range, computes
// the extra offset relative to the start of its containing range.
LayoutUnit ComputeTrackOffsetInRange(
    const GridLayoutTrackCollection& track_collection,
    const wtf_size_t range_begin_set_index,
    const wtf_size_t range_set_count,
    const wtf_size_t offset_in_range) {
  if (!range_set_count || !offset_in_range) {
    return LayoutUnit();
  }

  // To compute the index offset, we have to determine the size of the
  // tracks within the grid item's span.
  Vector<std::div_t> track_sizes = ComputeTrackSizesInRange(
      track_collection, range_begin_set_index, range_set_count);

  // Calculate how many sets there are from the start of the range to the
  // `offset_in_range`. This division can produce a remainder, which would
  // mean that not all of the sets are repeated the same amount of times from
  // the start to the `offset_in_range`.
  const wtf_size_t floor_set_track_count = offset_in_range / range_set_count;
  const wtf_size_t remaining_track_count = offset_in_range % range_set_count;

  // Iterate over the sets and add the sizes of the tracks to `index_offset`.
  LayoutUnit index_offset = track_collection.GutterSize() * offset_in_range;
  for (wtf_size_t i = 0; i < track_sizes.size(); ++i) {
    // If we have a remainder from the `floor_set_track_count`, we have to
    // consider it to get the correct offset.
    const wtf_size_t set_count =
        floor_set_track_count + ((remaining_track_count > i) ? 1 : 0);
    index_offset +=
        LayoutUnit::FromRawValue(std::min<int>(set_count, track_sizes[i].rem) +
                                 (set_count * track_sizes[i].quot));
  }
  return index_offset;
}

template <bool snap_to_end_of_track>
LayoutUnit TrackOffset(const GridLayoutTrackCollection& track_collection,
                       const wtf_size_t range_index,
                       const wtf_size_t offset_in_range) {
  const wtf_size_t range_begin_set_index =
      track_collection.RangeBeginSetIndex(range_index);
  const wtf_size_t range_track_count =
      track_collection.RangeTrackCount(range_index);
  const wtf_size_t range_set_count =
      track_collection.RangeSetCount(range_index);

  LayoutUnit track_offset;
  if (offset_in_range == range_track_count) {
    DCHECK(snap_to_end_of_track);
    track_offset =
        track_collection.GetSetOffset(range_begin_set_index + range_set_count);
  } else {
    DCHECK(offset_in_range || !snap_to_end_of_track);
    DCHECK_LT(offset_in_range, range_track_count);

    // If an out of flow item starts/ends in the middle of a range, compute and
    // add the extra offset to the start offset of the range.
    track_offset =
        track_collection.GetSetOffset(range_begin_set_index) +
        ComputeTrackOffsetInRange(track_collection, range_begin_set_index,
                                  range_set_count, offset_in_range);
  }

  // `track_offset` includes the gutter size at the end of the last track,
  // when we snap to the end of last track such gutter size should be removed.
  // However, only snap if this range is not collapsed or if it can snap to the
  // end of the last track in the previous range of the collection.
  if (snap_to_end_of_track && (range_set_count || range_index)) {
    track_offset -= track_collection.GutterSize();
  }
  return track_offset;
}

}  // namespace

LayoutUnit TrackStartOffset(const GridLayoutTrackCollection& track_collection,
                            const wtf_size_t range_index,
                            const wtf_size_t offset_in_range) {
  if (!track_collection.RangeCount()) {
    // If the start line of an out of flow item is not 'auto' in an empty and
    // undefined grid, start offset is the start border scrollbar padding.
    DCHECK_EQ(range_index, 0u);
    DCHECK_EQ(offset_in_range, 0u);
    return track_collection.GetSetOffset(0);
  }

  const wtf_size_t range_track_count =
      track_collection.RangeTrackCount(range_index);

  if (offset_in_range == range_track_count &&
      range_index == track_collection.RangeCount() - 1) {
    // The only case where we allow the offset to be equal to the number of
    // tracks in the range is for the last range in the collection, which should
    // match the end line of the implicit grid; snap to the track end instead.
    return TrackOffset</* snap_to_end_of_track */ true>(
        track_collection, range_index, offset_in_range);
  }

  DCHECK_LT(offset_in_range, range_track_count);
  return TrackOffset</* snap_to_end_of_track */ false>(
      track_collection, range_index, offset_in_range);
}

LayoutUnit TrackEndOffset(const GridLayoutTrackCollection& track_collection,
                          const wtf_size_t range_index,
                          const wtf_size_t offset_in_range) {
  if (!track_collection.RangeCount()) {
    // If the end line of an out of flow item is not 'auto' in an empty and
    // undefined grid, end offset is the start border scrollbar padding.
    DCHECK_EQ(range_index, 0u);
    DCHECK_EQ(offset_in_range, 0u);
    return track_collection.GetSetOffset(0);
  }

  if (!offset_in_range && !range_index) {
    // Only allow the offset to be 0 for the first range in the collection,
    // which is the start line of the implicit grid; don't snap to the end.
    return TrackOffset</* snap_to_end_of_track */ false>(
        track_collection, range_index, offset_in_range);
  }

  DCHECK_GT(offset_in_range, 0u);
  return TrackOffset</* snap_to_end_of_track */ true>(
      track_collection, range_index, offset_in_range);
}

void AlignmentOffsetForOutOfFlow(AxisEdge inline_axis_edge,
                                 AxisEdge block_axis_edge,
                                 LogicalSize container_size,
                                 LogicalStaticPosition* static_pos) {
  using InlineEdge = LogicalStaticPosition::InlineEdge;
  using BlockEdge = LogicalStaticPosition::BlockEdge;

  switch (inline_axis_edge) {
    case AxisEdge::kStart:
    case AxisEdge::kFirstBaseline:
      static_pos->inline_edge = InlineEdge::kInlineStart;
      break;
    case AxisEdge::kCenter:
      static_pos->inline_edge = InlineEdge::kInlineCenter;
      static_pos->offset.inline_offset += container_size.inline_size / 2;
      break;
    case AxisEdge::kEnd:
    case AxisEdge::kLastBaseline:
      static_pos->inline_edge = InlineEdge::kInlineEnd;
      static_pos->offset.inline_offset += container_size.inline_size;
      break;
  }

  switch (block_axis_edge) {
    case AxisEdge::kStart:
    case AxisEdge::kFirstBaseline:
      static_pos->block_edge = BlockEdge::kBlockStart;
      break;
    case AxisEdge::kCenter:
      static_pos->block_edge = BlockEdge::kBlockCenter;
      static_pos->offset.block_offset += container_size.block_size / 2;
      break;
    case AxisEdge::kEnd:
    case AxisEdge::kLastBaseline:
      static_pos->block_edge = BlockEdge::kBlockEnd;
      static_pos->offset.block_offset += container_size.block_size;
      break;
  }
}

LayoutUnit CalculateIntrinsicMinimumContribution(
    bool is_parallel_with_track_direction,
    bool special_spanning_criteria,
    base::FunctionRef<LayoutUnit()> min_content_contribution,
    base::FunctionRef<LayoutUnit()> max_content_contribution,
    base::FunctionRef<MinMaxSizesResult()> subgrid_minmax_sizes,
    const ConstraintSpace& space,
    const GridItemData* grid_item,
    bool& maybe_clamp) {
  CHECK(grid_item);
  const auto& node = grid_item->node;
  const ComputedStyle& item_style = node.Style();
  maybe_clamp = false;

  // TODO(ikilpatrick): All of the below is incorrect for replaced elements.
  const auto& main_length = is_parallel_with_track_direction
                                ? item_style.LogicalWidth()
                                : item_style.LogicalHeight();
  const auto& min_length = is_parallel_with_track_direction
                               ? item_style.LogicalMinWidth()
                               : item_style.LogicalMinHeight();

  // We could be clever and make this an if-stmt, but each type has
  // subtle consequences. This forces us in the future when we add a new
  // length type to consider what the best thing is for grid.
  switch (main_length.GetType()) {
    case Length::kAuto:
    case Length::kFitContent:
    case Length::kShrinkContent:
    case Length::kStretch:
    case Length::kPercent:
    case Length::kCalculated: {
      const auto border_padding =
          ComputeBorders(space, node) + ComputePadding(space, item_style);

      // All of the above lengths are considered 'auto' if we are querying a
      // minimum contribution. They all require definite track sizes to
      // determine their final size.
      //
      // From https://drafts.csswg.org/css-grid/#min-size-auto:
      //   To provide a more reasonable default minimum size for grid items,
      //   the used value of its automatic minimum size in a given axis is
      //   the content-based minimum size if all of the following are true:
      //     - it is not a scroll container in that axis
      //     - it spans at least one track in that axis whose min track
      //     sizing function is 'auto'
      //     - if it spans more than one track in that axis, none of those
      //     tracks are flexible
      //   Otherwise, the automatic minimum size is zero, as usual.
      //
      // Start by resolving the cases where |min_length| is non-auto or its
      // automatic minimum size should be zero.
      const bool is_track_scroll_container =
          is_parallel_with_track_direction
              ? item_style.IsOverflowValueScrollableInline()
              : item_style.IsOverflowValueScrollableBlock();
      if (!min_length.HasAuto() || is_track_scroll_container ||
          special_spanning_criteria) {
        // TODO(ikilpatrick): This block needs to respect the aspect-ratio,
        // and apply the transferred min/max sizes when appropriate. We do
        // this sometimes elsewhere so should unify and simplify this code.
        if (is_parallel_with_track_direction) {
          auto MinMaxSizesFunc = [&](SizeType type) -> MinMaxSizesResult {
            if (grid_item->IsSubgrid()) {
              return subgrid_minmax_sizes();
            }
            return node.ComputeMinMaxSizes(
                item_style.GetWritingMode(), type, space,
                MinMaxSizesInput::UnconstrainedUntriaged());
          };
          return ResolveMinInlineLength(space, item_style, border_padding,
                                        MinMaxSizesFunc, min_length);
        } else {
          return ResolveInitialMinBlockLength(space, item_style, border_padding,
                                              min_length);
        }
      }

      // Count if the child element on the track axis would have been allowed
      // to collapse to zero (auto) if single-axis scroll containers were
      // disabled.
      if (is_parallel_with_track_direction
              ? item_style.IsOverflowValueScrollableBlock()
              : item_style.IsOverflowValueScrollableInline()) {
        UseCounter::Count(node.GetDocument(),
                          WebFeature::kSingleAxisScrollerAutoMinSize);
      }

      maybe_clamp = true;
      return min_content_contribution();
    }
    case Length::kMinContent:
    case Length::kMaxContent:
    case Length::kFixed: {
      // All of the above lengths are "definite" (non-auto), and don't need
      // the special min-size treatment above. (They will all end up being
      // the specified size).
      return main_length.IsMaxContent() ? max_content_contribution()
                                        : min_content_contribution();
    }
    case Length::kMinIntrinsic:
    case Length::kFlex:
    case Length::kNone:
    case Length::kContent:
    case Length::kOverlapJoin:
      NOTREACHED();
  }
}

LayoutUnit ClampIntrinsicMinSize(LayoutUnit min_content_contribution,
                                 LayoutUnit min_clamp_size,
                                 LayoutUnit spanned_tracks_definite_max_size) {
  CHECK_NE(spanned_tracks_definite_max_size, kIndefiniteSize);
  DCHECK_GE(min_content_contribution, min_clamp_size);

  // Don't clamp beyond `min_clamp_size`, which usually represents
  // the sum of border/padding, margins, and the baseline shim for
  // the associated item.
  spanned_tracks_definite_max_size =
      std::max(spanned_tracks_definite_max_size, min_clamp_size);

  return std::min(min_content_contribution, spanned_tracks_definite_max_size);
}

LayoutUnit ContributionSizeForVirtualItem(
    const GridLayoutTrackCollection& track_collection,
    LayoutUnit track_baseline,
    GridItemContributionType contribution_type,
    GridItemData* virtual_item) {
  DCHECK(virtual_item);
  DCHECK(virtual_item->contribution_sizes);

  const GridTrackSizingDirection track_direction = track_collection.Direction();

  LayoutUnit baseline_shim;
  if (track_baseline != LayoutUnit::Min()) {
    baseline_shim = track_baseline -
                    virtual_item->contribution_sizes->group_shared_baseline;
  }

  switch (contribution_type) {
    case GridItemContributionType::kForContentBasedMinimums:
    case GridItemContributionType::kForIntrinsicMaximums:
      return virtual_item->contribution_sizes->min_max_contribution.min_size +
             baseline_shim;
    case GridItemContributionType::kForIntrinsicMinimums: {
      // See https://drafts.csswg.org/css-grid/#min-size-auto for more details
      // on the special logic applied for intrinsic minimums.
      if (!virtual_item->IsSpanningAutoMinimumTrack(track_direction) ||
          (virtual_item->IsSpanningFlexibleTrack(track_direction) &&
           virtual_item->SpanSize(track_direction) > 1)) {
        // Per the spec, we apply the automatic min when:
        // - it spans at least one track in that axis whose min track sizing
        // function is auto.
        // - if it spans more than one track in that axis, none of those tracks
        // are flexible.
        return virtual_item->contribution_sizes
                   ->intrinsic_min_assuming_track_placement +
               baseline_shim;
      } else {
        // When we aren't spanning tracks that force all items to their
        // automatic minimum, we end up with some items that use the automatic
        // min, and some that use the content minimum. Those that use a content
        // min need to be further clamped by the total track sizes it spans, if
        // those tracks are definite. After clamping, use the max of these two
        // values as the final contribution size.
        const LayoutUnit contribution_unclamped =
            virtual_item->contribution_sizes
                ->intrinsic_min_ignoring_track_placement_unclamped;

        LayoutUnit contribution_to_clamp =
            virtual_item->contribution_sizes
                ->intrinsic_min_ignoring_track_placement;

        const auto& [begin_set_index, end_set_index] =
            virtual_item->SetIndices(track_direction);
        auto spanned_tracks_definite_max_size =
            track_collection.CalculateSetSpanSize(begin_set_index,
                                                  end_set_index);
        if (spanned_tracks_definite_max_size != kIndefiniteSize) {
          contribution_to_clamp = ClampIntrinsicMinSize(
              contribution_to_clamp,
              virtual_item->contribution_sizes->min_clamp_size,
              spanned_tracks_definite_max_size);
        }

        return max(contribution_to_clamp, contribution_unclamped) +
               baseline_shim;
      }
    }
    case GridItemContributionType::kForMaxContentMaximums:
    case GridItemContributionType::kForMaxContentMinimums:
      return virtual_item->contribution_sizes->min_max_contribution.max_size +
             baseline_shim;
    case GridItemContributionType::kForFreeSpace:
      NOTREACHED() << "`kForFreeSpace` should only be used to distribute extra "
                      "space in maximize tracks and stretch auto tracks steps.";
  }
}

namespace {

using SubgridCandidateBoundsMap =
    HeapHashMap<Member<const GridItemData>, GridArea>;

GridArea SubgriddedAreaInParent(const SubgriddedItemData& opt_subgrid_data) {
  if (!opt_subgrid_data.IsSubgrid()) {
    return GridArea();
  }

  auto subgridded_area_in_parent = opt_subgrid_data->resolved_position;

  if (!opt_subgrid_data->has_subgridded_columns) {
    subgridded_area_in_parent.columns = GridSpan::IndefiniteGridSpan();
  }
  if (!opt_subgrid_data->has_subgridded_rows) {
    subgridded_area_in_parent.rows = GridSpan::IndefiniteGridSpan();
  }

  if (!opt_subgrid_data->is_parallel_with_root_grid) {
    std::swap(subgridded_area_in_parent.columns,
              subgridded_area_in_parent.rows);
  }
  return subgridded_area_in_parent;
}

void CollectAndPrepareGridLanesSubgridItems(
    const GridLineResolver& parent_line_resolver,
    const GridItemData& parent_subgrid_item,
    GridItems* subgridded_items,
    SubgridCandidateBoundsMap& candidate_bounds,
    GridLanesSubgriddedItemGroupMap& column_group_map,
    GridLanesSubgriddedItemGroupMap& row_group_map) {
  CHECK(subgridded_items);
  const bool is_grid_lanes_parent = parent_subgrid_item.node.IsGridLanes();
  GridArea parent_bounds;
  if (const auto it = candidate_bounds.find(&parent_subgrid_item);
      it != candidate_bounds.end()) {
    // Copy before inserting descendants, which may invalidate the map iterator.
    parent_bounds = it->value;
  } else if (!is_grid_lanes_parent) {
    return;
  }

  for (const auto direction : {kForColumns, kForRows}) {
    const auto& parent_span = parent_subgrid_item.Span(direction);
    // Skip this axis when:
    // - the root grid doesn't size its own tracks in this axis,
    // - the subgrid doesn't inherit this axis, so its items don't contribute
    //   to the root's tracks, or
    // - the subgrid's span isn't resolved to lines in the root's tracks
    //   (e.g. it is auto-placed in a parent subgrid that skipped this axis).
    if (!parent_line_resolver.HasStandaloneAxis(direction) ||
        !parent_subgrid_item.MustConsiderGridItemsForSizing(direction) ||
        !parent_span.IsTranslatedDefinite()) {
      continue;
    }

    const auto& inherited_bounds = parent_bounds.Span(direction);
    if (!is_grid_lanes_parent && !inherited_bounds.IsTranslatedDefinite()) {
      // Nested regular grid subgrid with no candidate range in this axis: its
      // items already have their final positions and are sized normally.
      continue;
    }

    const auto& bounds = inherited_bounds.IsTranslatedDefinite()
                             ? inherited_bounds
                             : parent_span;
    // Candidate bounds start at the parent's first candidate placement.
    CHECK_EQ(bounds.StartLine(), parent_span.StartLine());
    CHECK_GE(bounds.SpanSize(), parent_span.SpanSize());
    const auto placement_range = bounds.SpanSize() - parent_span.SpanSize();

    auto& group_map =
        direction == kForColumns ? column_group_map : row_group_map;
    for (auto& subgridded_item : *subgridded_items) {
      auto item_span = subgridded_item.Span(direction);
      auto item_bounds = bounds;
      if (item_span.IsIndefinite()) {
        const auto span_size =
            std::min(item_span.IndefiniteSpanSize(), parent_span.SpanSize());
        CHECK_GT(span_size, 0u);
        item_span = GridSpan::IndefiniteGridSpan(span_size);
        // Set `resolved_position` to the first candidate placement so it stays
        // definite and nested subgrids can translate their children's spans.
        subgridded_item.resolved_position.SetSpan(
            GridSpan::TranslatedDefiniteGridSpan(
                bounds.StartLine(), bounds.StartLine() + span_size),
            direction);
      } else {
        // Translation used the parent's first candidate. If the parent is an
        // auto-placed nested subgrid that can occupy other candidates, the
        // child can too: widen its bounds to cover all of them and treat it as
        // auto-placed.
        CHECK(item_span.IsTranslatedDefinite());
        item_bounds = GridSpan::TranslatedDefiniteGridSpan(
            item_span.StartLine(), item_span.EndLine() + placement_range);
        if (placement_range) {
          item_span = GridSpan::IndefiniteGridSpan(item_span.SpanSize());
        }
      }
      // Record `candidate_bounds` for nested subgrids that can occupy multiple
      // positions so their descendants contribute across all candidate tracks.
      if (subgridded_item.MustConsiderGridItemsForSizing(direction) &&
          item_bounds.SpanSize() > item_span.SpanSize()) {
        candidate_bounds.insert(&subgridded_item, GridArea())
            .stored_value->value.SetSpan(item_bounds, direction);
      }

      if (subgridded_item.IsConsideredForSizing(direction)) {
        const GridLanesSubgriddedItemGroupProperties properties(
            item_span, item_bounds, direction, subgridded_item);
        auto result =
            group_map.insert(properties, GridItems::GridItemDataVector());
        result.stored_value->value.push_back(&subgridded_item);
        // Let virtual items contribute in this axis instead of real members.
        // Keep members in their groups for measurement on each sizing pass.
        if (direction == kForColumns) {
          subgridded_item.is_considered_for_column_sizing = false;
        } else {
          subgridded_item.is_considered_for_row_sizing = false;
        }
      }
    }
  }
}

VirtualItems* BuildGridLanesSubgridVirtualItems(
    GridLanesSubgriddedItemGroupMap&& column_group_map,
    GridLanesSubgriddedItemGroupMap&& row_group_map) {
  const auto group_count = column_group_map.size() + row_group_map.size();
  if (!group_count) {
    return nullptr;
  }

  auto* virtual_items = MakeGarbageCollected<VirtualItems>();
  virtual_items->subgridded_item_groups =
      MakeGarbageCollected<GridLanesSubgriddedItemGroups>();
  virtual_items->subgridded_item_groups->ReserveInitialCapacity(group_count);
  virtual_items->items->ReserveInitialCapacity(group_count);
  for (const auto direction : {kForColumns, kForRows}) {
    auto& group_map =
        direction == kForColumns ? column_group_map : row_group_map;
    for (auto& [properties, members] : group_map) {
      auto* group = MakeGarbageCollected<GridLanesSubgriddedItemGroup>(
          std::move(members), direction);
      virtual_items->subgridded_item_groups->push_back(group);
      const auto& item_span = properties.Span();
      const auto& bounds =
          item_span.IsIndefinite() ? properties.CandidateBounds() : item_span;
      const auto span_size = item_span.SpanSize();
      const auto& representative = *group->items.front();

      auto* base_virtual_item = MakeGarbageCollected<GridItemData>();
      // Virtual sizing only needs effective alignment and the baseline group.
      if (direction == kForColumns) {
        base_virtual_item->column_alignment =
            representative.Alignment(direction);
        base_virtual_item->column_baseline_group =
            representative.BaselineGroup(direction);
      } else {
        base_virtual_item->row_alignment = representative.Alignment(direction);
        base_virtual_item->row_baseline_group =
            representative.BaselineGroup(direction);
      }
      base_virtual_item->is_considered_for_column_sizing =
          direction == kForColumns;
      base_virtual_item->is_considered_for_row_sizing = direction == kForRows;
      base_virtual_item->contribution_sizes = group->contribution_sizes;

      // For items with an automatic grid position, place hypothetical copies of
      // the virtual grid item in every position within the tracks spanned by
      // the grid-lanes subgrid. Items with a definite grid position contribute
      // only to their actual parent grid tracks. All copies share the item
      // group's intrinsic size contributions.
      for (auto start = bounds.StartLine(), end = start + span_size;
           end <= bounds.EndLine(); ++start, ++end) {
        auto* entry =
            start == bounds.StartLine()
                ? base_virtual_item
                : MakeGarbageCollected<GridItemData>(*base_virtual_item);
        entry->resolved_position.SetSpan(
            GridSpan::TranslatedDefiniteGridSpan(start, end), direction);
        virtual_items->items->Append(entry);
      }
    }
  }
  return virtual_items;
}

}  // namespace

template <typename LayoutAlgorithmType>
void BuildGridSizingSubtree(const LayoutAlgorithmType& algorithm,
                            const GridLineResolver& line_resolver,
                            GridSizingTree* sizing_tree,
                            HeapVector<Member<LayoutBox>>* opt_oof_children,
                            const SubgriddedItemData& opt_subgrid_data,
                            const GridLineResolver* opt_parent_line_resolver,
                            SizingConstraint sizing_constraint,
                            bool must_invalidate_placement_cache,
                            bool must_ignore_children,
                            bool needs_intrinsic_track_size) {
  DCHECK(sizing_tree);

  const auto& node = algorithm.Node();
  const auto& style = node.Style();

  sizing_tree->AddToPreorderTraversal(node);

  const auto constraint_space = algorithm.GetConstraintSpace();
  const auto writing_mode = constraint_space.GetWritingMode();

  GridItems* grid_items = MakeGarbageCollected<GridItems>();
  GridLayoutData* layout_data = MakeGarbageCollected<GridLayoutData>();
  bool has_nested_subgrid = false;

  if (!must_ignore_children) {
    // Construct grid items that are not subgridded.
    grid_items =
        node.ConstructGridItems(line_resolver, &must_invalidate_placement_cache,
                                /*parent_is_auto_placed=*/opt_subgrid_data &&
                                    opt_subgrid_data->is_auto_placed,
                                opt_oof_children, &has_nested_subgrid);
  }

  const auto subgrid_area = SubgriddedAreaInParent(opt_subgrid_data);
  const bool has_standalone_columns = subgrid_area.columns.IsIndefinite();
  const bool has_standalone_rows = subgrid_area.rows.IsIndefinite();

  VirtualItems* virtual_items = nullptr;
  if (has_standalone_columns) {
    algorithm.BuildSizingCollection(kForColumns, line_resolver, *grid_items,
                                    *layout_data, sizing_constraint,
                                    needs_intrinsic_track_size, &virtual_items);
  }
  if (has_standalone_rows) {
    algorithm.BuildSizingCollection(kForRows, line_resolver, *grid_items,
                                    *layout_data, sizing_constraint,
                                    needs_intrinsic_track_size, &virtual_items);
  }

  if (!has_nested_subgrid) {
    sizing_tree->SetSizingNodeData(node, grid_items, layout_data,
                                   virtual_items);
    return;
  }

  const bool has_grid_columns = style.HasGridTrackAxis(kForColumns);
  const bool has_grid_rows = style.HasGridTrackAxis(kForRows);

  // For grid-lanes, only the grid axis has tracks; the stacking axis does not.
  if (has_grid_columns) {
    InitializeTrackCollection(opt_subgrid_data, style, constraint_space,
                              algorithm.BorderScrollbarPadding(),
                              algorithm.GetGridAvailableSize(), kForColumns,
                              layout_data);
  }
  if (has_grid_rows) {
    InitializeTrackCollection(opt_subgrid_data, style, constraint_space,
                              algorithm.BorderScrollbarPadding(),
                              algorithm.GetGridAvailableSize(), kForRows,
                              layout_data);
  }

  if (has_standalone_columns && has_grid_columns) {
    layout_data->SizingCollection(kForColumns).CacheDefiniteSetsGeometry();
  }
  if (has_standalone_rows && has_grid_rows) {
    layout_data->SizingCollection(kForRows).CacheDefiniteSetsGeometry();
  }

  // `AppendSubgriddedItems` rely on the cached placement data of a subgrid to
  // construct its grid items, so we need to build their subtrees beforehand.
  for (auto& grid_item : *grid_items) {
    if (!grid_item.IsSubgrid()) {
      continue;
    }

    node.ComputeSetIndicesForSubgrid(grid_item, *layout_data);

    const SubgriddedItemData subgridded_item(grid_item, layout_data,
                                             writing_mode);
    const auto space =
        algorithm.CreateConstraintSpaceForLayout(subgridded_item);
    const auto fragment_geometry =
        CalculateInitialFragmentGeometryForSubgrid(grid_item, space);

    // An auto-placed subgrid of a grid-lanes container does not inherit line
    // names from that container. Line-name inheritance maps the parent's named
    // lines onto the subgrid using the subgrid's resolved area in the parent,
    // but an auto-placed item's placement within a grid-lanes container is only
    // resolved after track sizing, so that area (and thus the mapping) is
    // unknown when this resolver is built.
    const bool can_inherit_line_names_from_parent =
        !(style.IsDisplayGridLanes() && grid_item.is_auto_placed);

    auto build_subgrid_sizing_tree = [&](const auto& subgrid_algorithm) {
      const auto subgrid_line_resolver =
          subgrid_algorithm.BuildGridLineResolver(
              SubgriddedAreaInParent(subgridded_item), &line_resolver,
              can_inherit_line_names_from_parent);

      BuildGridSizingSubtree(
          subgrid_algorithm, subgrid_line_resolver, sizing_tree,
          /*opt_oof_children=*/nullptr,
          SubgriddedItemData(grid_item, layout_data, writing_mode),
          &line_resolver, SizingConstraint::kLayout,
          must_invalidate_placement_cache);
    };

    if (grid_item.node.IsGridLanes()) {
      build_subgrid_sizing_tree(
          GridLanesLayoutAlgorithm({grid_item.node, fragment_geometry, space}));
    } else {
      CHECK(grid_item.node.IsGrid());
      build_subgrid_sizing_tree(
          GridLayoutAlgorithm({grid_item.node, fragment_geometry, space}));
    }

    // After we accommodate subgridded items in their respective sizing track
    // collections, their placement indices might be incorrect, so we want to
    // recompute them when we call `InitializeTrackSizes`.
    grid_item.ResetPlacementIndices();
  }

  // A regular grid sizes its grid-lanes subgrids' children using virtual item
  // groups. Grid-lanes containers already build virtual items through their own
  // sizing path.
  if (node.IsGrid()) {
    GridLanesSubgriddedItemGroupMap column_group_map;
    GridLanesSubgriddedItemGroupMap row_group_map;
    SubgridCandidateBoundsMap candidate_bounds;
    // Process children of grid-lanes subgrids while their parent's resolved
    // placement is available.
    AppendSubgriddedItems(node, grid_items,
                          [&](const GridItemData& parent_subgrid_item,
                              GridItems* subgridded_items) {
                            if (!parent_subgrid_item.node.IsGridLanes() &&
                                candidate_bounds.empty()) {
                              return;
                            }
                            CollectAndPrepareGridLanesSubgridItems(
                                line_resolver, parent_subgrid_item,
                                subgridded_items, candidate_bounds,
                                column_group_map, row_group_map);
                          });
    virtual_items = BuildGridLanesSubgridVirtualItems(
        std::move(column_group_map), std::move(row_group_map));
  } else {
    AppendSubgriddedItems(node, grid_items,
                          [](const GridItemData&, GridItems*) {});
  }

  // We need to recreate the track builder collections to ensure track coverage
  // for subgridded items; it would be ideal to have them accounted for already,
  // but we might need the track collections to compute a subgrid's automatic
  // repetitions, so we do this process twice to avoid a cyclic dependency.
  if (has_standalone_columns) {
    algorithm.BuildSizingCollection(kForColumns, line_resolver, *grid_items,
                                    *layout_data, sizing_constraint,
                                    needs_intrinsic_track_size, &virtual_items);
  }
  if (has_standalone_rows) {
    algorithm.BuildSizingCollection(kForRows, line_resolver, *grid_items,
                                    *layout_data, sizing_constraint,
                                    needs_intrinsic_track_size, &virtual_items);
  }

  sizing_tree->SetSizingNodeData(node, grid_items, layout_data, virtual_items);
}

template void BuildGridSizingSubtree(const GridLayoutAlgorithm&,
                                     const GridLineResolver&,
                                     GridSizingTree*,
                                     HeapVector<Member<LayoutBox>>*,
                                     const SubgriddedItemData&,
                                     const GridLineResolver*,
                                     SizingConstraint,
                                     bool,
                                     bool,
                                     bool);
template void BuildGridSizingSubtree(const GridLanesLayoutAlgorithm&,
                                     const GridLineResolver&,
                                     GridSizingTree*,
                                     HeapVector<Member<LayoutBox>>*,
                                     const SubgriddedItemData&,
                                     const GridLineResolver*,
                                     SizingConstraint,
                                     bool,
                                     bool,
                                     bool);

template <typename LayoutAlgorithmType>
GridSizingTree BuildGridSizingTree(
    const LayoutAlgorithmType& algorithm,
    const GridLineResolver& line_resolver,
    HeapVector<Member<LayoutBox>>* opt_oof_children,
    SizingConstraint sizing_constraint,
    bool needs_intrinsic_track_size) {
  DCHECK(!algorithm.GetConstraintSpace().GetGridLayoutSubtree());

  GridSizingTree sizing_tree;
  BuildGridSizingSubtree<LayoutAlgorithmType>(
      algorithm, line_resolver, &sizing_tree, opt_oof_children,
      /*opt_subgrid_data=*/kNoSubgriddedItemData,
      /*opt_parent_line_resolver=*/nullptr, sizing_constraint,
      /*must_invalidate_placement_cache=*/false, /*must_ignore_children=*/false,
      needs_intrinsic_track_size);
  return sizing_tree;
}

template CORE_EXPORT GridSizingTree
BuildGridSizingTree(const GridLayoutAlgorithm&,
                    const GridLineResolver&,
                    HeapVector<Member<LayoutBox>>*,
                    SizingConstraint,
                    bool);
template CORE_EXPORT GridSizingTree
BuildGridSizingTree(const GridLanesLayoutAlgorithm&,
                    const GridLineResolver&,
                    HeapVector<Member<LayoutBox>>*,
                    SizingConstraint,
                    bool);

template <typename LayoutAlgorithmType>
GridSizingTree BuildGridSizingTreeIgnoringChildren(
    const LayoutAlgorithmType& algorithm,
    const GridLineResolver& line_resolver,
    SizingConstraint sizing_constraint,
    bool needs_intrinsic_track_size) {
  DCHECK(!algorithm.GetConstraintSpace().GetGridLayoutSubtree());

  GridSizingTree sizing_tree;
  BuildGridSizingSubtree<LayoutAlgorithmType>(
      algorithm, line_resolver, &sizing_tree,
      /*opt_oof_children=*/nullptr,
      /*opt_subgrid_data=*/kNoSubgriddedItemData,
      /*opt_parent_line_resolver=*/nullptr, sizing_constraint,
      /*must_invalidate_placement_cache=*/false,
      /*must_ignore_children=*/true, needs_intrinsic_track_size);
  return sizing_tree;
}

template GridSizingTree BuildGridSizingTreeIgnoringChildren(
    const GridLayoutAlgorithm&,
    const GridLineResolver&,
    SizingConstraint,
    bool);
template GridSizingTree BuildGridSizingTreeIgnoringChildren(
    const GridLanesLayoutAlgorithm&,
    const GridLineResolver&,
    SizingConstraint,
    bool);

FragmentGeometry CalculateInitialFragmentGeometryForSubgrid(
    const GridItemData& subgrid_data,
    const ConstraintSpace& space,
    const GridSizingSubtree& sizing_subtree) {
  DCHECK(subgrid_data.IsSubgrid());

  const auto& node = subgrid_data.node;
  {
    const bool subgrid_has_standalone_columns =
        subgrid_data.is_parallel_with_root_grid
            ? !subgrid_data.has_subgridded_columns
            : !subgrid_data.has_subgridded_rows;

    // We won't be able to resolve the intrinsic sizes of a subgrid if its
    // tracks are subgridded, i.e., their sizes can't be resolved by the subgrid
    // itself, or if `sizing_subtree` is not provided, i.e., the grid sizing
    // tree it's not completed at this step of the sizing algorithm.
    // For grid-lanes subgrids of grid-lanes parents, inherited track geometry
    // may not be final until placement.
    const bool can_compute_intrinsic_columns =
        node.IsGrid() || node.GetLayoutBox()->Parent()->IsLayoutGrid();
    if (can_compute_intrinsic_columns && subgrid_has_standalone_columns &&
        sizing_subtree) {
      return CalculateInitialFragmentGeometry(
          space, node, /* break_token */ nullptr,
          [&](SizeType) -> MinMaxSizesResult {
            return ComputeMinMaxSizesForSubgrid(node, sizing_subtree, space);
          });
    }
  }

  bool needs_to_compute_min_max_sizes = false;

  const auto fragment_geometry = CalculateInitialFragmentGeometry(
      space, node, /* break_token */ nullptr,
      [&needs_to_compute_min_max_sizes](SizeType) -> MinMaxSizesResult {
        // We can't call `ComputeMinMaxSizes` for a subgrid with an incomplete
        // grid sizing tree, as its intrinsic size relies on its subtree. If we
        // end up in this function, we need to use an intrinsic fragment
        // geometry instead to avoid a cyclic dependency.
        needs_to_compute_min_max_sizes = true;
        return MinMaxSizesResult();
      });

  if (needs_to_compute_min_max_sizes) {
    return CalculateInitialFragmentGeometry(space, node,
                                            /* break_token */ nullptr,
                                            /* is_intrinsic */ true);
  }
  return fragment_geometry;
}

GridLayoutTrackCollection* CreateSubgridTrackCollection(
    const SubgriddedItemData& subgrid_data,
    const ComputedStyle& style,
    const ConstraintSpace& space,
    const BoxStrut& border_scrollbar_padding,
    const LogicalSize grid_available_size,
    GridTrackSizingDirection track_direction) {
  DCHECK(subgrid_data.IsSubgrid());

  const bool is_for_columns_in_parent =
      subgrid_data->RelativeDirectionInSubgrid(track_direction) == kForColumns;

  const auto& parent_track_collection =
      is_for_columns_in_parent ? subgrid_data.Columns() : subgrid_data.Rows();
  const auto& range_indices = is_for_columns_in_parent
                                  ? subgrid_data->column_range_indices
                                  : subgrid_data->row_range_indices;

  return parent_track_collection.CreateSubgridTrackCollection(
      range_indices.begin, range_indices.end,
      GridTrackSizingAlgorithm::CalculateGutterSize(
          style, grid_available_size, track_direction,
          parent_track_collection.GutterSize()),
      ComputeMarginsForSelf(space, style), border_scrollbar_padding,
      track_direction,
      is_for_columns_in_parent
          ? subgrid_data->is_opposite_direction_in_root_grid_columns
          : subgrid_data->is_opposite_direction_in_root_grid_rows,
      subgrid_data->is_auto_placed);
}

GridTrackBaselines* CreateSubgridBaselines(
    const SubgriddedItemData& subgrid_data,
    const ComputedStyle& style,
    const ConstraintSpace& space,
    const BoxStrut& border_scrollbar_padding,
    const LogicalSize grid_available_size,
    GridTrackSizingDirection track_direction,
    const GridTrackBaselines& parent_baselines) {
  DCHECK(subgrid_data.IsSubgrid());

  const bool is_for_columns_in_parent =
      subgrid_data->RelativeDirectionInSubgrid(track_direction) == kForColumns;

  const auto& parent_track_collection =
      is_for_columns_in_parent ? subgrid_data.Columns() : subgrid_data.Rows();
  const auto& range_indices = is_for_columns_in_parent
                                  ? subgrid_data->column_range_indices
                                  : subgrid_data->row_range_indices;

  return parent_track_collection.CreateSubgridBaselines(
      range_indices.begin, range_indices.end,
      GridTrackSizingAlgorithm::CalculateGutterSize(
          style, grid_available_size, track_direction,
          parent_track_collection.GutterSize()),
      ComputeMarginsForSelf(space, style), border_scrollbar_padding,
      track_direction,
      is_for_columns_in_parent
          ? subgrid_data->is_opposite_direction_in_root_grid_columns
          : subgrid_data->is_opposite_direction_in_root_grid_rows,
      parent_baselines);
}

void InitializeTrackCollection(const SubgriddedItemData& opt_subgrid_data,
                               const ComputedStyle& style,
                               const ConstraintSpace& space,
                               const BoxStrut& border_scrollbar_padding,
                               const LogicalSize grid_available_size,
                               GridTrackSizingDirection track_direction,
                               GridLayoutData* layout_data) {
  if (layout_data->HasSubgriddedAxis(track_direction)) {
    // If we don't have a sizing collection for this axis, then we're in a
    // subgrid that must inherit the track collection of its parent grid.
    DCHECK(opt_subgrid_data.IsSubgrid());

    layout_data->SetTrackCollection(CreateSubgridTrackCollection(
        opt_subgrid_data, style, space, border_scrollbar_padding,
        grid_available_size, track_direction));
    return;
  }

  auto& track_collection = layout_data->SizingCollection(track_direction);
  track_collection.BuildSets(style, grid_available_size);
}

bool HasBlockSizeDependentGridItem(const GridItems& grid_items) {
  for (const auto& grid_item : grid_items.IncludeSubgriddedItems()) {
    if (grid_item.is_sizing_dependent_on_block_size) {
      return true;
    }
  }
  return false;
}

LayoutUnit ComputeBlockSizeForSubgrid(const GridSizingSubtree& sizing_subtree,
                                      const GridItemData& subgrid_data,
                                      const ConstraintSpace& space,
                                      SizingConstraint sizing_constraint) {
  CHECK(sizing_subtree);
  CHECK(subgrid_data.IsSubgrid());
  const auto& node = subgrid_data.node;
  LayoutUnit intrinsic_block_size;
  if (node.IsGrid()) {
    intrinsic_block_size = To<GridNode>(node).ComputeSubgridIntrinsicBlockSize(
        sizing_subtree, space, sizing_constraint);
  } else {
    CHECK(node.IsGridLanes());
    const auto geometry = CalculateInitialFragmentGeometry(
        space, node, /*break_token=*/nullptr, /*is_intrinsic=*/true);
    intrinsic_block_size = GridLanesLayoutAlgorithm({node, geometry, space})
                               .ComputeSubgridIntrinsicBlockSize(
                                   sizing_subtree, sizing_constraint);
  }
  return ComputeBlockSizeForFragment(
      space, node,
      ComputeBorders(space, node) + ComputePadding(space, node.Style()),
      intrinsic_block_size, space.AvailableSize().inline_size);
}

MinMaxSizesResult ComputeMinMaxSizesForSubgrid(
    const BlockNode& node,
    const GridSizingSubtree& sizing_subtree,
    const ConstraintSpace& space) {
  if (node.IsGrid()) {
    return To<GridNode>(node).ComputeSubgridMinMaxSizes(sizing_subtree, space);
  }
  CHECK(node.IsGridLanes());
  const auto geometry = CalculateInitialFragmentGeometry(
      space, node, /*break_token=*/nullptr, /*is_intrinsic=*/true);
  return GridLanesLayoutAlgorithm({node, geometry, space})
      .ComputeSubgridMinMaxSizes(sizing_subtree);
}

bool ValidateMinMaxSizesCache(const BlockNode& node,
                              const GridSizingSubtree& sizing_subtree,
                              GridTrackSizingDirection track_direction) {
  DCHECK(sizing_subtree.HasValidRootFor(node));

  bool should_invalidate_min_max_sizes_cache = false;

  // Only iterate over items if this grid has nested subgrids.
  if (auto next_subgrid_subtree = sizing_subtree.FirstChild()) {
    for (const auto& grid_item : sizing_subtree.GetGridItems()) {
      if (!grid_item.IsSubgrid()) {
        continue;
      }

      DCHECK(next_subgrid_subtree);
      should_invalidate_min_max_sizes_cache |= ValidateMinMaxSizesCache(
          grid_item.node, next_subgrid_subtree,
          grid_item.RelativeDirectionInSubgrid(track_direction));
      next_subgrid_subtree = next_subgrid_subtree.NextSibling();
    }
  }

  const auto& layout_data = sizing_subtree.LayoutData();
  if (layout_data.IsSubgridWithStandaloneAxis(track_direction)) {
    // A grid-lanes subgrid has only one track axis, which is subgridded, so
    // this state only applies to regular grid subgrids.
    CHECK(node.IsGrid());
    const auto& grid_node = To<GridNode>(node);
    // If no nested subgrid marked this subtree to be invalidated already, check
    // that the cached intrinsic sizes are reusable by the current sizing tree.
    if (!should_invalidate_min_max_sizes_cache) {
      should_invalidate_min_max_sizes_cache =
          grid_node.ShouldInvalidateSubgridMinMaxSizesCacheFor(layout_data);
    }

    if (should_invalidate_min_max_sizes_cache) {
      grid_node.InvalidateSubgridMinMaxSizesCache();
    }
  }
  return should_invalidate_min_max_sizes_cache;
}

bool NeedsAdditionalLayoutPass(
    const ComputedStyle& style,
    const ConstraintSpace& constraint_space,
    const BlockNode& node,
    const BoxStrut& border_padding,
    const GridSizingTrackCollection& track_collection,
    LayoutUnit grid_inline_size) {
  bool needs_additional_pass = false;

  // If we have any rows, gaps which will resolve differently if we have a
  // definite available size, re-compute the grid using the resolved block size.
  needs_additional_pass |= (style.RowGap() && style.RowGap()->HasPercent()) ||
                           track_collection.IsDependentOnAvailableSize();

  // If we are a flex-item, we may have our initial block-size forced to be
  // indefinite, however grid layout always re-computes the grid using the
  // final "used" block-size. We can detect this case by checking if computing
  // our block-size (with an indefinite intrinsic size) is definite.
  //
  // TODO(layout-dev): A small optimization here would be to do this only if
  // we have 'auto' tracks which fill the remaining available space.
  if (constraint_space.IsInitialBlockSizeIndefinite()) {
    needs_additional_pass |=
        ComputeBlockSizeForFragment(constraint_space, node, border_padding,
                                    /*intrinsic_size=*/kIndefiniteSize,
                                    grid_inline_size) != kIndefiniteSize;
  }

  return needs_additional_pass;
}

LayoutUnit GetSynthesizedLogicalBaseline(
    const GridItemData& grid_item,
    LayoutUnit block_size,
    GridTrackSizingDirection track_direction) {
  const auto synthesized_baseline = LogicalBoxFragment::SynthesizedBaseline(
      grid_item.parent_grid_font_baseline,
      grid_item.BaselineWritingDirection(track_direction).IsFlippedLines(),
      block_size);

  return grid_item.IsLastBaselineSpecified(track_direction)
             ? block_size - synthesized_baseline
             : synthesized_baseline;
}

LayoutUnit LargestAutoPlacedSubgridContribution(LayoutUnit start_extra_margin,
                                                LayoutUnit end_extra_margin,
                                                LayoutUnit gutter_delta,
                                                wtf_size_t subgrid_span_size,
                                                wtf_size_t item_span_size) {
  // For span 1 subgrids, both edge margins land in the same track, with no
  // internal gap possible, which is the default `item_span_size = 1` case for
  // Grid subgrids. For grid-lanes subgrids, this applies to full-span children.
  if (item_span_size == subgrid_span_size) {
    return start_extra_margin + end_extra_margin;
  }

  // For span 2 subgrids, a single internal gap is split between the two tracks,
  // and each track is also an edge track.
  // For grid-lanes subgrids, if a child spans exactly one track fewer than its
  // subgrid, every possible placement of its grid area touches exactly one
  // outer edge of the subgrid.
  const LayoutUnit half_gutter_delta = gutter_delta / 2;
  CHECK_LE(item_span_size, subgrid_span_size);
  if (subgrid_span_size - item_span_size == 1) {
    return std::max(start_extra_margin + half_gutter_delta,
                    end_extra_margin + half_gutter_delta);
  }

  // For all other subgrids, the internal tracks accumulate a full gutter-size
  // delta, while edge tracks see one edge margin plus half a gutter-size delta.
  return std::max({start_extra_margin + half_gutter_delta, gutter_delta,
                   end_extra_margin + half_gutter_delta});
}

void AccommodateSubgridExtraMargins(const GridSizingSubtree& sizing_subtree,
                                    GridSizingTrackCollection& track_collection,
                                    GridTrackSizingDirection track_direction) {
  auto AccommodateExtraMargin = [&](LayoutUnit extra_margin,
                                    wtf_size_t set_index) {
    auto& set = track_collection.GetSetAt(set_index);
    if (set.track_size.HasIntrinsicMinTrackBreadth() &&
        set.BaseSize() < extra_margin) {
      set.IncreaseBaseSize(extra_margin);
    }
  };

  for (auto& grid_item :
       sizing_subtree.GetGridItems().IncludeSubgriddedItems()) {
    if (!grid_item.MustConsiderGridItemsForSizing(track_direction)) {
      continue;
    }

    // For auto-placed subgrids within a grid lanes container, we place them
    // at the beginning of the container for sizing, but their extra margin
    // should contribute to every track they could be placed in. As such, skip
    // checking whether they span intrinsic tracks since that will not be known
    // at this point.
    if (!grid_item.is_auto_placed &&
        !grid_item.IsSpanningIntrinsicTrack(track_direction)) {
      continue;
    }

    // A subgrid should accommodate its extra margins in the subgridded axis
    // since it might not have children on its edges to account for them.
    DCHECK(grid_item.IsSubgrid());

    const bool is_for_columns_in_subgrid =
        grid_item.RelativeDirectionInSubgrid(track_direction) == kForColumns;

    const auto& subgrid_layout_data =
        sizing_subtree.SubgridSizingSubtree(grid_item).LayoutData();
    const auto& subgrid_track_collection = is_for_columns_in_subgrid
                                               ? subgrid_layout_data.Columns()
                                               : subgrid_layout_data.Rows();

    auto start_extra_margin = subgrid_track_collection.StartExtraMargin();
    auto end_extra_margin = subgrid_track_collection.EndExtraMargin();

    if (grid_item.IsOppositeDirectionInRootGrid(track_direction)) {
      std::swap(start_extra_margin, end_extra_margin);
    }

    // Auto-placed subgrids (e.g., children of a grid-lanes container) have
    // an unresolved position at sizing time, so any track is a candidate
    // placement. Apply the largest possible per-track contribution to every
    // track. Note that this will oversize some tracks, but follows the
    // resolution taken in https://github.com/w3c/csswg-drafts/issues/10926.
    if (grid_item.is_auto_placed) {
      const auto& subgrid_span = grid_item.Span(track_direction);
      const wtf_size_t subgrid_span_size =
          subgrid_span.IsTranslatedDefinite()
              ? subgrid_span.IntegerSpan()
              : subgrid_span.IndefiniteSpanSize();

      const LayoutUnit largest_contribution =
          LargestAutoPlacedSubgridContribution(
              start_extra_margin, end_extra_margin,
              subgrid_track_collection.AccumulatedGutterSizeDelta(),
              subgrid_span_size);
      if (largest_contribution == LayoutUnit()) {
        continue;
      }

      for (wtf_size_t set_index = 0; set_index < track_collection.GetSetCount();
           ++set_index) {
        // Multiply the largest contribution by the number of tracks in the set
        // so that we increase every track as opposed to just the set itself.
        AccommodateExtraMargin(
            largest_contribution * track_collection.GetSetTrackCount(set_index),
            set_index);
      }
      continue;
    }

    // The subgrid has a definite position; accommodate its specific edge
    // sets.
    //
    // TODO(almaher): We likely want to include gaps in every track when
    // we know the position of the subgrid. Update based on the resolution
    // taken in https://github.com/w3c/csswg-drafts/issues/13983.
    const auto& set_indices = grid_item.SetIndices(track_direction);
    const wtf_size_t set_span_size = set_indices.end - set_indices.begin;
    const wtf_size_t end_position = set_indices.begin + set_span_size - 1;
    if (set_indices.begin < end_position) {
      AccommodateExtraMargin(start_extra_margin, set_indices.begin);
      AccommodateExtraMargin(end_extra_margin, end_position);
    } else {
      AccommodateExtraMargin(start_extra_margin + end_extra_margin,
                             set_indices.begin);
    }
  }
}

LayoutUnit CalculateRowExpansionForFragmentation(
    LayoutUnit fragmentainer_space,
    LayoutUnit grid_area_block_end,
    LayoutUnit item_block_end,
    bool needs_growth_past_fragmentainer) {
  if (needs_growth_past_fragmentainer) {
    // We don't know how large subsequent fragments will be. Expand the row
    // past the fragmentainer boundary so its children continue in the next
    // fragmentainer instead of dropping those subsequent fragments.
    return (fragmentainer_space - grid_area_block_end).AddEpsilon();
  }
  return item_block_end - grid_area_block_end;
}

// The following roughly comes from:
// https://drafts.csswg.org/css-grid-1/#fragmentation-alg
bool MinBlockSizeShouldEncompassIntrinsicSize(
    const GridItemData& grid_item,
    const ComputedStyle& container_style,
    bool has_descendant_that_depends_on_percentage_block_size,
    const GridLayoutTrackCollection* opt_row_track_collection) {
  // If this item has (any) descendant that is percentage based, we can end
  // up in a situation where we'll constantly try and expand the row. E.g.
  // <div style="display: grid;">
  //   <div style="min-height: 100px;">
  //     <div style="height: 200%;"></div>
  //   </div>
  // </div>
  if (has_descendant_that_depends_on_percentage_block_size) {
    return false;
  }

  if (grid_item.node.IsMonolithic()) {
    return false;
  }

  const auto& item_style = grid_item.node.Style();

  // NOTE: We currently assume that writing-mode roots are monolithic, but
  // this may change in the future.
  DCHECK_EQ(container_style.GetWritingMode(), item_style.GetWritingMode());

  // Only allow growth on "auto" block-size items, unless box decorations are
  // to be cloned. Even a fixed block-size item can grow if box decorations
  // are cloned (as long as box-sizing is content-box).
  if (!item_style.LogicalHeight().HasAutoOrContentOrIntrinsic() &&
      item_style.BoxDecorationBreak() != EBoxDecorationBreak::kClone) {
    return false;
  }

  if (!opt_row_track_collection) {
    return true;
  }
  DCHECK_EQ(opt_row_track_collection->Direction(), kForRows);

  // Only allow growth on items which only span a single row.
  if (grid_item.SpanSize(kForRows) > 1) {
    return false;
  }

  const auto row_span_properties = opt_row_track_collection->RangeProperties(
      grid_item.row_range_indices.begin);

  // If we have a fixed maximum track, we assume that we've hit this maximum,
  // and as such shouldn't grow.
  if (row_span_properties.HasProperty(
          TrackSpanProperties::kHasFixedMaximumTrack) &&
      !row_span_properties.HasProperty(
          TrackSpanProperties::kHasIntrinsicTrack)) {
    return false;
  }

  return !row_span_properties.HasProperty(
             TrackSpanProperties::kHasFixedMinimumTrack) ||
         container_style.LogicalHeight().HasAutoOrContentOrIntrinsic();
}

}  // namespace blink
