// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/grid_lanes/grid_lanes_gap_accumulator.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "third_party/blink/renderer/core/layout/box_fragment_builder.h"
#include "third_party/blink/renderer/core/layout/fragmentation_utils.h"
#include "third_party/blink/renderer/core/layout/gap/grid_lanes_gap_geometry.h"
#include "third_party/blink/renderer/core/layout/geometry/logical_rect.h"
#include "third_party/blink/renderer/core/layout/grid/grid_layout_utils.h"
#include "third_party/blink/renderer/core/layout/grid/grid_track_collection.h"
#include "third_party/blink/renderer/core/layout/logical_box_fragment.h"
#include "third_party/blink/renderer/core/style/computed_style.h"

namespace blink {

namespace {

wtf_size_t UncollapsedTrackCount(const GridLayoutTrackCollection& tracks) {
  CHECK_LE(tracks.CollapsedTrackIndexes().size(),
           tracks.EndLineOfImplicitGrid());
  return tracks.EndLineOfImplicitGrid() - tracks.CollapsedTrackIndexes().size();
}

// Visits each non-collapsed track in order with its raw and compact indexes.
template <typename Callback>
void ForEachUncollapsedTrack(const GridLayoutTrackCollection& tracks,
                             const Callback& callback) {
  base::span<const wtf_size_t> collapsed_tracks =
      tracks.CollapsedTrackIndexes();
  wtf_size_t compact_track_index = 0;
  const wtf_size_t raw_track_count = tracks.EndLineOfImplicitGrid();
  for (wtf_size_t raw_track_index = 0; raw_track_index < raw_track_count;
       ++raw_track_index) {
    if (!collapsed_tracks.empty() &&
        raw_track_index == collapsed_tracks.front()) {
      collapsed_tracks = collapsed_tracks.subspan(1u);
      continue;
    }
    callback(raw_track_index, compact_track_index++);
  }
  CHECK(collapsed_tracks.empty());
}

// Visits a dense-packing item tree in stacking order. Densely packed children
// come before their parent, unless fill-reverse flips the order.
template <typename Callback>
void ForEachLaneItemTree(const GridLanesItemData& item,
                         bool is_fill_reverse,
                         const Callback& callback) {
  if (is_fill_reverse) {
    callback(item);
  }
  for (const auto& packed_item : item.items_densely_packed_above) {
    ForEachLaneItemTree(*packed_item, is_fill_reverse, callback);
  }
  if (!is_fill_reverse) {
    callback(item);
  }
}

template <typename Callback>
void ForEachLaneItem(const GridLaneData& lane,
                     bool is_fill_reverse,
                     const Callback& callback) {
  for (const auto& item : lane.item_data) {
    ForEachLaneItemTree(*item, is_fill_reverse, callback);
  }
}

// Visits the `items.size() + 1` candidate openings of a lane in final stacking
// order, passing the bounding items in forward placement order (`earlier`,
// `later`). Either pointer is null when the opening reaches a content edge.
template <typename Item, typename Callback>
void ForEachLaneOpening(const Vector<Item>& items,
                        bool is_fill_reverse,
                        const Callback& callback) {
  for (wtf_size_t i = 0; i <= items.size(); ++i) {
    const Item* earlier = i > 0 ? &items[i - 1] : nullptr;
    const Item* later = i < items.size() ? &items[i] : nullptr;
    if (is_fill_reverse) {
      std::swap(earlier, later);
    }
    callback(earlier, later);
  }
}

const GridLanesItemData& FirstPlacedItemInLane(
    const GridLaneData& lane_data,
    const GridLanesGapGeometryState& state) {
  CHECK(!lane_data.item_data.empty());
  const auto* item = (state.is_fill_reverse ? lane_data.item_data.back()
                                            : lane_data.item_data.front())
                         .Get();
  while (!item->items_densely_packed_above.empty()) {
    const auto& packed_items = item->items_densely_packed_above;
    item = (state.is_fill_reverse ? packed_items.back() : packed_items.front())
               .Get();
  }
  return *item;
}

// https://github.com/w3c/csswg-drafts/issues/14684#issuecomment-6928803010,
//  a spanning item has a preceding gutter in every spanned track if any spanned
//  track has an earlier item.
bool HasPrecedingItemInSpannedLanes(const GridLanesItemData& item,
                                    const GridLanesDataVector& grid_lanes,
                                    GridTrackSizingDirection direction,
                                    const GridLanesGapGeometryState& state) {
  const wtf_size_t span_size = item.item->SpanSize(direction);
  if (span_size <= 1) {
    return false;
  }
  // Update the cached state on the shared placement data as lanes are
  // traversed.
  std::optional<bool>& cached =
      item.grid_lanes_placement_data->has_preceding_item_in_spanned_lanes;
  if (cached.has_value()) {
    return *cached;
  }
  cached = std::ranges::any_of(
      base::span(grid_lanes)
          .subspan(item.item->StartLine(direction), span_size),
      [&](const GridLaneData& lane_data) {
        return FirstPlacedItemInLane(lane_data, state)
                   .grid_lanes_placement_data != item.grid_lanes_placement_data;
      });
  return *cached;
}

// Maps a forward stacking-axis offset, measured from the start of placement, to
// its final offset after fill-reverse and content alignment.
LayoutUnit FinalStackingOffset(LayoutUnit forward_offset,
                               const GridLanesGapGeometryState& state) {
  return state.is_fill_reverse
             ? state.border_scrollbar_padding_start +
                   state.effective_stacking_size - forward_offset +
                   state.content_alignment_translation
             : state.border_scrollbar_padding_start + forward_offset +
                   state.content_alignment_translation;
}

// Returns the final bounds of an opening that is empty for gap decorations.
//
// Forward bounds are in placement coordinates (before subtracting
// `stacking_gap`). An unset bound reaches a content edge and stays open
// (`LayoutUnit::Min()` or `LayoutUnit::Max()`), so it does not depend on the
// container's final size.
TrackOpeningCoordinates EmptyOpeningCoordinates(
    std::optional<LayoutUnit> forward_start_offset,
    std::optional<LayoutUnit> forward_end_offset,
    const GridLanesGapGeometryState& state) {
  LayoutUnit start = LayoutUnit::Min();
  LayoutUnit end = LayoutUnit::Max();

  // Fill-reverse flips the stacking axis, so the forward start becomes the
  // final end.
  LayoutUnit& forward_start = state.is_fill_reverse ? end : start;
  LayoutUnit& forward_end = state.is_fill_reverse ? start : end;

  if (forward_start_offset) {
    forward_start =
        FinalStackingOffset(*forward_start_offset - state.stacking_gap, state);
  }
  if (forward_end_offset) {
    forward_end =
        FinalStackingOffset(*forward_end_offset - state.stacking_gap, state);
  }
  return {start, end};
}

// Empty openings in a lane arrive in increasing order and never overlap: the
// space between two of them is the stacking contribution of the item between
// them, which is never negative. Openings that touch are kept separate, since
// there is still an item between them.
void AppendEmptyOpening(const TrackOpeningCoordinates& opening,
                        Vector<TrackOpeningCoordinates>& lane_openings) {
  if (opening.end_position <= opening.start_position) {
    return;
  }
  CHECK(lane_openings.empty() ||
        opening.start_position >= lane_openings.back().end_position);
  lane_openings.push_back(opening);
}

// Returns the content-box block offset where this fragment breaks into a later
// fragmentainer, or `LayoutUnit::Max()` when no outgoing break bound applies.
LayoutUnit ComputeBlockEndBreakBound(const BoxFragmentBuilder& builder,
                                     const BoxStrut& border_scrollbar_padding) {
  const auto& space = builder.GetConstraintSpace();
  if (!space.HasKnownFragmentainerBlockSize() || !builder.ShouldBreak()) {
    return LayoutUnit::Max();
  }
  LayoutUnit bound =
      builder.FragmentBlockSize() - border_scrollbar_padding.block_end;
  if (builder.IsAtBlockEnd()) {
    // A break in overflowing content can be past the end of the box.
    bound = std::max(bound, FragmentainerSpaceLeft(builder,
                                                   /*is_for_children=*/true));
  }
  return bound;
}

LayoutUnit MarginBoxBlockStart(const GridLanesCommittedGapItem& item) {
  const LayoutUnit margin_start =
      item.has_box_start ? item.item->grid_lanes_placement_data
                               ->margin_block_start.ClampNegativeToZero()
                         : LayoutUnit();
  return item.border_box_block_start - margin_start;
}

LayoutUnit MarginBoxBlockEnd(const GridLanesCommittedGapItem& item) {
  const LayoutUnit margin_end =
      item.has_box_end ? item.item->grid_lanes_placement_data->margin_block_end
                             .ClampNegativeToZero()
                       : LayoutUnit();
  return item.border_box_block_end + margin_end;
}

auto CrossGapLess(GridTrackSizingDirection direction) {
  return [direction](const CrossGap& a, const CrossGap& b) {
    return std::pair{a.GetGapOffset(direction), a.GetType()} <
           std::pair{b.GetGapOffset(direction), b.GetType()};
  };
}

// The lane graph orders placement openings, including dense-packed children
// and fill-reverse. Check final offsets too: box edges need not retain that
// order. Entries with equal offsets and types are interchangeable within a
// lane.
void EnsureCrossGapsOrdered(Vector<CrossGap>& gaps,
                            GridTrackSizingDirection direction) {
  const auto less = CrossGapLess(direction);
  if (!std::ranges::is_sorted(gaps, less)) {
    std::ranges::sort(gaps, less);
  }
}

// Stably merges two ordered cross-gap streams.
Vector<CrossGap> MergeCrossGaps(Vector<CrossGap>&& first,
                                Vector<CrossGap>&& second,
                                GridTrackSizingDirection direction) {
  if (first.empty()) {
    return std::move(second);
  }
  if (second.empty()) {
    return std::move(first);
  }
  Vector<CrossGap> merged;
  merged.ReserveInitialCapacity(first.size() + second.size());
  std::ranges::merge(first, second, std::back_inserter(merged),
                     CrossGapLess(direction));
  return merged;
}

// Checks whether real gutters cover a cross-gap offset. Advances through
// ordered gutters as offsets increase to avoid rescanning the lane. A missing
// neighboring lane is treated as covered because no main gap exists on that
// side.
class LaneGutterCursor {
  STACK_ALLOCATED();

 public:
  LaneGutterCursor(const Vector<CrossGap>* gutters,
                   GridTrackSizingDirection direction,
                   LayoutUnit half_width,
                   LayoutUnit content_start,
                   LayoutUnit content_end)
      : gutters_(gutters),
        direction_(direction),
        half_width_(half_width),
        content_start_(content_start),
        content_end_(content_end) {}

  bool Covers(LayoutUnit offset) {
    if (!gutters_) {
      return true;
    }
    while (index_ < gutters_->size()) {
      const LayoutUnit center = (*gutters_)[index_].GetGapOffset(direction_);
      if (center <= content_start_ || center + half_width_ < offset) {
        ++index_;
      } else {
        return center < content_end_ && center - half_width_ <= offset;
      }
    }
    return false;
  }

 private:
  const Vector<CrossGap>* gutters_;
  GridTrackSizingDirection direction_;
  LayoutUnit half_width_;
  LayoutUnit content_start_;
  LayoutUnit content_end_;
  wtf_size_t index_ = 0;
};

// Rejects boundaries outside the content or covered by gutters in this lane
// or its neighbors.
class LaneBoundaryFilter {
  STACK_ALLOCATED();

 public:
  LaneBoundaryFilter(const Vector<CrossGap>& own_gutters,
                     const Vector<CrossGap>* before_gutters,
                     const Vector<CrossGap>* after_gutters,
                     GridTrackSizingDirection direction,
                     LayoutUnit half_width,
                     LayoutUnit content_start,
                     LayoutUnit content_end)
      : own_(&own_gutters, direction, half_width, content_start, content_end),
        before_(before_gutters,
                direction,
                half_width,
                content_start,
                content_end),
        after_(after_gutters,
               direction,
               half_width,
               content_start,
               content_end),
        content_start_(content_start),
        content_end_(content_end) {}

  bool IsNeeded(LayoutUnit offset) {
    // Own gutters cover both sides. A neighboring gutter covers only its side.
    return offset > content_start_ && offset < content_end_ &&
           !own_.Covers(offset) &&
           !(before_.Covers(offset) && after_.Covers(offset));
  }

 private:
  LaneGutterCursor own_;
  LaneGutterCursor before_;
  LaneGutterCursor after_;
  LayoutUnit content_start_;
  LayoutUnit content_end_;
};

}  // namespace

LayoutUnit GridLanesCommittedGapItem::StitchedToLocalStartOffset() const {
  return border_box_block_start - item->PlacementData().offset.block_offset;
}

LayoutUnit GridLanesCommittedGapItem::StitchedToLocalEndOffset() const {
  return border_box_block_end - item->PlacementData().offset.block_offset -
         item->grid_lanes_placement_data->total_block_size;
}

GridLanesGapAccumulator::GridLanesGapAccumulator(const ComputedStyle& style)
    : gap_geometry_(MakeGarbageCollected<GridLanesGapGeometry>()) {
  const bool is_reverse_track_direction =
      style.IsReverseGridLanesTrackDirection();
  const bool is_reverse_fill_direction =
      style.IsReverseGridLanesFillDirection();
  if (is_reverse_track_direction || is_reverse_fill_direction) {
    gap_geometry_->SetGapPlacementReversal(
        {is_reverse_track_direction, is_reverse_fill_direction});
  }
}

void GridLanesGapAccumulator::BuildMainGaps(
    const GridLayoutTrackCollection& grid_axis_tracks) {
  tracks_ = &grid_axis_tracks;
  const GridTrackSizingDirection grid_axis_direction =
      grid_axis_tracks.Direction();
  gap_geometry_->SetMainDirection(grid_axis_direction);
  const GridTrackGapData gap_data = BuildGridTrackGapData(
      grid_axis_tracks, GridTrackGapType::kMain, *gap_geometry_);
  const wtf_size_t track_count = UncollapsedTrackCount(grid_axis_tracks);
  if (track_count > 0) {
    CHECK_EQ(gap_geometry_->MainGapCount(), track_count - 1);
  }

  const LayoutUnit gutter_size = grid_axis_tracks.GutterSize();

  if (grid_axis_direction == kForColumns) {
    gap_geometry_->SetInlineGapSize(gutter_size);
    gap_geometry_->SetContentInlineOffsets(gap_data.content_start,
                                           gap_data.content_end);
  } else {
    gap_geometry_->SetBlockGapSize(gutter_size);
    gap_geometry_->SetContentBlockOffsets(gap_data.content_start,
                                          gap_data.content_end);
  }
}

LayoutUnit GridLanesGapAccumulator::FinalGutterCenter(
    const GridLanesItemData& item,
    const GridLanesGapGeometryState& state) const {
  const LayoutUnit half_stacking_gap = state.stacking_gap / 2;
  return FinalStackingOffset(item.ForwardStackingStart() - half_stacking_gap,
                             state);
}

bool GridLanesGapAccumulator::HasMainGaps() const {
  return gap_geometry_->MainGapCount() > 0;
}

bool GridLanesGapAccumulator::HasCrossGaps() const {
  return gap_geometry_->CrossGapCount() > 0;
}

GridLanesGapAccumulator::ItemAlignmentSpaces
GridLanesGapAccumulator::ComputeItemAlignmentSpaces(
    const Vector<Lane>& lanes,
    const GridLanesGapGeometryState& state,
    wtf_size_t item_count) const {
  // Keep alignment-space rules in sync with `GridLanesRunningPositions`.
  ItemAlignmentSpaces item_alignment_spaces(item_count);
  for (const Lane& lane : lanes) {
    ForEachLaneOpening(
        lane.items, state.is_fill_reverse,
        [&](const LaneItem* earlier, const LaneItem* later) {
          if (!earlier) {
            return;
          }
          LayoutUnit opening_size;
          if (later) {
            opening_size =
                later->forward_stacking_start - earlier->forward_stacking_end;
            CHECK_GE(opening_size, LayoutUnit());
          } else {
            // `forward_stacking_end` includes the trailing gap. Openings
            // between items exclude it (`later` starts after that gap), while
            // nothing follows the last item so remove the trailing gap here.
            opening_size =
                TrailingTrackOpeningCoordinates(earlier->forward_stacking_end,
                                                state.effective_stacking_size,
                                                state.stacking_gap)
                    .Size();
          }
          item_alignment_spaces[earlier->child_index].Accommodate(opening_size);
        });
  }
  return item_alignment_spaces;
}

void GridLanesGapAccumulator::BuildEmptyOpenings(
    const Vector<Lane>& lanes,
    const ItemAlignmentSpaces& item_alignment_spaces,
    const GridLanesGapGeometryState& state) {
  GridLanesEmptyOpenings empty_openings;
  empty_openings.ReserveInitialCapacity(lanes.size());

  for (const Lane& lane : lanes) {
    Vector<TrackOpeningCoordinates>& lane_empty_openings =
        empty_openings.emplace_back();
    ForEachLaneOpening(
        lane.items, state.is_fill_reverse,
        [&](const LaneItem* earlier, const LaneItem* later) {
          if (earlier &&
              item_alignment_spaces[earlier->child_index].HasSpace()) {
            return;
          }
          // Zero-size openings are not empty openings (including a leading
          // opening when the first item starts at 0).
          const LayoutUnit forward_start =
              earlier ? earlier->forward_stacking_end : LayoutUnit();
          if (later && later->forward_stacking_start <= forward_start) {
            return;
          }
          AppendEmptyOpening(
              EmptyOpeningCoordinates(
                  earlier ? std::make_optional(forward_start) : std::nullopt,
                  later ? std::make_optional(later->forward_stacking_start)
                        : std::nullopt,
                  state),
              lane_empty_openings);
        });
  }
  gap_geometry_->SetEmptyOpenings(std::move(empty_openings));
}

void GridLanesGapAccumulator::SetStackingAxisGeometry(LayoutUnit start,
                                                      LayoutUnit end,
                                                      LayoutUnit stacking_gap) {
  if (gap_geometry_->GetMainDirection() == kForColumns) {
    gap_geometry_->SetContentBlockOffsets(start, end);
    gap_geometry_->SetBlockGapSize(stacking_gap);
  } else {
    gap_geometry_->SetContentInlineOffsets(start, end);
    gap_geometry_->SetInlineGapSize(stacking_gap);
  }
}

const GapGeometry* GridLanesGapAccumulator::FinalizeGapGeometry(
    const GridLanesDataVector& grid_lanes,
    const GridLanesGapGeometryState& state,
    LayoutUnit stacking_content_start,
    LayoutUnit stacking_content_end,
    const BoxFragmentBuilder& builder) {
  CHECK(tracks_);
  SetStackingAxisGeometry(stacking_content_start, stacking_content_end,
                          state.stacking_gap);

  Vector<Lane> lanes;
  ItemAlignmentSpaces item_alignment_spaces;
  if (!grid_lanes.empty()) {
    CollectLaneEntries(grid_lanes, state, lanes);
  }
  if (HasMainGaps()) {
    if (grid_lanes.empty()) {
      // Placement is skipped when the container has no in-flow items, so every
      // lane is empty.
      gap_geometry_->SetEmptyOpenings(GridLanesEmptyOpenings(
          UncollapsedTrackCount(*tracks_),
          {EmptyOpeningCoordinates(std::nullopt, std::nullopt, state)}));
    } else {
      item_alignment_spaces =
          ComputeItemAlignmentSpaces(lanes, state, builder.Children().size());
      BuildEmptyOpenings(lanes, item_alignment_spaces, state);
    }
  }
  return BuildCrossGaps(lanes, item_alignment_spaces, state, builder,
                        StackingAxisClipping::kNone);
}

std::optional<GridLanesGapGeometryState::StackingContentBounds>
GridLanesGapAccumulator::ComputeFragmentContentBounds(
    const HeapVector<GridLanesCommittedGapItem>& items,
    const BoxFragmentBuilder& builder,
    const BoxStrut& border_scrollbar_padding,
    const FragmentBreakBounds& break_bounds) {
  const LayoutUnit content_start = border_scrollbar_padding.block_start;
  LayoutUnit content_end =
      builder.FragmentBlockSize() - border_scrollbar_padding.block_end;
  for (const auto& item : items) {
    if (!item.is_overflow_only) {
      content_end = std::max(content_end, MarginBoxBlockEnd(item));
    }
  }
  content_end = std::min(content_end, break_bounds.block_end);
  // Skip gap geometry when the fragment has no content area, for example when
  // it is empty or only holds borders, scrollbars, and padding.
  if (content_end <= content_start) {
    return std::nullopt;
  }
  // TODO(crbug.com/343257585): Apply explicit content alignment bounds.
  return GridLanesGapGeometryState::StackingContentBounds{content_start,
                                                          content_end};
}

// Use the accepted fragment's bounds, not its nominal fragmentainer size.
// In-flow overflow and shifts from initial placement can extend the rules.
const GapGeometry* GridLanesGapAccumulator::FinalizeFragmentGapGeometry(
    const GridLanesGapGeometryState& state,
    const HeapVector<GridLanesCommittedGapItem>& items,
    const BoxFragmentBuilder& builder) {
  CHECK(tracks_);
  CHECK_EQ(gap_geometry_->GetMainDirection(), kForColumns);
  // TODO(crbug.com/343257585): Add
  // BoxFragmentBuilder::ApplicableBorderScrollbarPadding() and use it across
  // gap accumulators.
  const BoxStrut border_scrollbar_padding = builder.ApplicableBorders() +
                                            builder.ApplicableScrollbar() +
                                            builder.ApplicablePadding();
  const FragmentBreakBounds break_bounds{
      .block_start = IsBreakInside(builder.PreviousBreakToken())
                         ? border_scrollbar_padding.block_start
                         : LayoutUnit::Min(),
      .block_end =
          ComputeBlockEndBreakBound(builder, border_scrollbar_padding)};
  const auto content_bounds = ComputeFragmentContentBounds(
      items, builder, border_scrollbar_padding, break_bounds);
  if (!content_bounds) {
    return nullptr;
  }
  SetStackingAxisGeometry(content_bounds->start, content_bounds->end,
                          state.stacking_gap);

  Vector<Lane> lanes(UncollapsedTrackCount(*tracks_));
  CollectFragmentLaneItems(items, lanes);
  BuildFragmentLaneGaps(state, items, break_bounds, lanes);
  return BuildCrossGaps(lanes, ItemAlignmentSpaces(), state, builder,
                        StackingAxisClipping::kFragment);
}

LogicalRect GridLanesGapAccumulator::FinalItemBounds(
    wtf_size_t child_index,
    const BoxFragmentBuilder& builder) const {
  CHECK_LT(child_index, builder.Children().size());
  const auto& child = builder.Children()[child_index];
  const LogicalBoxFragment fragment(builder.GetWritingDirection(),
                                    To<PhysicalBoxFragment>(*child.fragment));
  return {child.offset, fragment.Size()};
}

Vector<CrossGap> GridLanesGapAccumulator::BuildArtificialCrossGaps(
    wtf_size_t compact_track_index,
    const Vector<Lane>& lanes,
    const ItemAlignmentSpaces& item_alignment_spaces,
    const GridLanesGapGeometryState& state,
    const BoxFragmentBuilder& builder,
    StackingAxisClipping clipping,
    Vector<GridLanesOccupancyEvent>& occupancy,
    Vector<TrackOpeningCoordinates>& blocked_intervals) const {
  const auto direction = gap_geometry_->GetMainDirection();
  const auto cross_direction = OppositeDirection(direction);
  const bool is_for_columns = direction == kForColumns;
  const bool clip_stacking_axis = clipping == StackingAxisClipping::kFragment;
  const LayoutUnit grid_axis_offset =
      gap_geometry_->GridAxisOffsetForLaneBoundary(compact_track_index);
  const LayoutUnit lane_end =
      gap_geometry_->GridAxisOffsetForLaneBoundary(compact_track_index + 1);
  const LayoutUnit content_start = is_for_columns
                                       ? gap_geometry_->GetContentBlockStart()
                                       : gap_geometry_->GetContentInlineStart();
  const LayoutUnit content_end = is_for_columns
                                     ? gap_geometry_->GetContentBlockEnd()
                                     : gap_geometry_->GetContentInlineEnd();
  using Kind = GridLanesOccupancyEvent::Kind;
  const auto& lane_items = lanes[compact_track_index].items;
  occupancy.ReserveInitialCapacity(2 * lane_items.size());
  Vector<LayoutUnit> spanner_starts;
  Vector<LayoutUnit> spanner_ends;
  for (const auto& item : lane_items) {
    // Grid-axis alignment can leave a spanned lane outside the item's actual
    // border box. Its lane-graph entry does not make that space occupied.
    const auto item_bounds = FinalItemBounds(item.child_index, builder);
    const LayoutUnit grid_start = is_for_columns
                                      ? item_bounds.InlineStartOffset()
                                      : item_bounds.BlockStartOffset();
    const LayoutUnit grid_end = is_for_columns ? item_bounds.InlineEndOffset()
                                               : item_bounds.BlockEndOffset();
    const bool occupies_lane =
        grid_end > grid_axis_offset && grid_start < lane_end;
    if (!occupies_lane && !item.is_spanner) {
      continue;
    }
    LayoutUnit start = is_for_columns ? item_bounds.BlockStartOffset()
                                      : item_bounds.InlineStartOffset();
    LayoutUnit end = is_for_columns ? item_bounds.BlockEndOffset()
                                    : item_bounds.InlineEndOffset();
    if (item.is_spanner) {
      TrackOpeningCoordinates interval{start - state.stacking_gap,
                                       end + state.stacking_gap};
      if (clip_stacking_axis) {
        // Add clearance at real spanner edges, but not where a spanner
        // continues through a fragment boundary.
        interval.start_position =
            std::max(item.has_box_start ? interval.start_position : start,
                     content_start);
        interval.end_position = std::min(
            item.has_box_end ? interval.end_position : end, content_end);
      }
      if (!clip_stacking_axis ||
          interval.end_position > interval.start_position) {
        spanner_starts.push_back(interval.start_position);
        spanner_ends.push_back(interval.end_position);
        // Only non-start entries span the main gap before this lane.
        if (compact_track_index > 0 && !item.is_item_start) {
          blocked_intervals.push_back(interval);
        }
      }
    }

    if (!occupies_lane) {
      continue;
    }
    if (clip_stacking_axis) {
      // Skip items that fall completely outside this fragment's content area,
      // such as items shifted by relative positioning or overflowing past a
      // fragment break.
      if (end < content_start || start > content_end) {
        continue;
      }
      const bool had_extent = start < end;
      start = std::max(start, content_start);
      end = std::min(end, content_end);
      if (had_extent && start >= end) {
        continue;
      }
    }
    const bool has_alignment_space =
        !clip_stacking_axis &&
        item_alignment_spaces[item.child_index].HasSpace();
    // When a fragment break drops the gutter next to a real box edge, keep that
    // edge even without alignment space so `between` stops at the item
    // boundary.
    const bool may_need_start =
        has_alignment_space || (clip_stacking_axis && !item.has_gutter_before);
    const bool may_need_end =
        has_alignment_space || (clip_stacking_axis && !item.has_gutter_after);
    occupancy.push_back(GridLanesOccupancyEvent{
        start, may_need_start && item.has_box_start ? Kind::kItemStart
                                                    : Kind::kOccupiedStart});
    occupancy.push_back(GridLanesOccupancyEvent{
        end, may_need_end && item.has_box_end ? Kind::kItemEnd
                                              : Kind::kOccupiedEnd});
  }
  const auto occupancy_less = [](const GridLanesOccupancyEvent& a,
                                 const GridLanesOccupancyEvent& b) {
    return std::pair{a.offset, a.kind} < std::pair{b.offset, b.kind};
  };
  if (!std::ranges::is_sorted(occupancy, occupancy_less)) {
    std::ranges::sort(occupancy, occupancy_less);
  }
  const auto& own_gutters = lanes[compact_track_index].gutters;
  const auto* before_gutters = compact_track_index > 0
                                   ? &lanes[compact_track_index - 1].gutters
                                   : nullptr;
  const auto* after_gutters = compact_track_index + 1 < lanes.size()
                                  ? &lanes[compact_track_index + 1].gutters
                                  : nullptr;
  LaneBoundaryFilter item_filter(own_gutters, before_gutters, after_gutters,
                                 cross_direction, state.stacking_gap / 2,
                                 content_start, content_end);
  Vector<CrossGap> item_boundaries;
  for (const auto& event : occupancy) {
    const bool is_start = event.kind == Kind::kItemStart;
    if (!is_start && event.kind != Kind::kItemEnd) {
      continue;
    }
    if (item_filter.IsNeeded(event.offset)) {
      item_boundaries.emplace_back(
          is_for_columns ? LogicalOffset(grid_axis_offset, event.offset)
                         : LogicalOffset(event.offset, grid_axis_offset),
          is_start ? CrossGap::Type::kItemStart : CrossGap::Type::kItemEnd);
    }
  }
  DCHECK(std::ranges::is_sorted(occupancy, occupancy_less));

  const auto build_spanner_boundaries = [&](Vector<LayoutUnit>& offsets) {
    // Overlapping boxes can have ordered starts but disordered ends.
    if (!std::ranges::is_sorted(offsets)) {
      std::ranges::sort(offsets);
    }
    LaneBoundaryFilter filter(own_gutters, before_gutters, after_gutters,
                              cross_direction, state.stacking_gap / 2,
                              content_start, content_end);
    Vector<CrossGap> boundaries;
    for (const LayoutUnit offset : offsets) {
      if (filter.IsNeeded(offset)) {
        boundaries.emplace_back(is_for_columns
                                    ? LogicalOffset(grid_axis_offset, offset)
                                    : LogicalOffset(offset, grid_axis_offset),
                                CrossGap::Type::kSpannerBoundary);
      }
    }
    return boundaries;
  };
  auto start_boundaries = build_spanner_boundaries(spanner_starts);
  auto end_boundaries = build_spanner_boundaries(spanner_ends);
  return MergeCrossGaps(
      std::move(item_boundaries),
      MergeCrossGaps(std::move(start_boundaries), std::move(end_boundaries),
                     cross_direction),
      cross_direction);
}

void GridLanesGapAccumulator::AppendLaneCrossGaps(
    const Vector<CrossGap>& gutters,
    const Vector<CrossGap>& boundaries,
    wtf_size_t compact_track_index) {
  wtf_size_t paintable_gap_count = 0;
  const auto append_gap = [&](const CrossGap& gap) {
    const wtf_size_t cross_gap_index = gap_geometry_->CrossGapCount();
    gap_geometry_->AddCrossGap(gap.GetGapOffset(), gap.GetType());
    if (!gap.IsArtificial()) {
      ++paintable_gap_count;
    }
    if (compact_track_index < gap_geometry_->MainGapCount()) {
      gap_geometry_->MainGapAt(compact_track_index)
          .IncrementRangeOfCrossGapsBefore(cross_gap_index);
    }
    if (compact_track_index > 0) {
      gap_geometry_->MainGapAt(compact_track_index - 1)
          .IncrementRangeOfCrossGapsAfter(cross_gap_index);
    }
  };
  const auto less =
      CrossGapLess(OppositeDirection(gap_geometry_->GetMainDirection()));
  wtf_size_t gutter_index = 0;
  wtf_size_t boundary_index = 0;
  while (gutter_index < gutters.size() && boundary_index < boundaries.size()) {
    if (less(boundaries[boundary_index], gutters[gutter_index])) {
      append_gap(boundaries[boundary_index++]);
    } else {
      append_gap(gutters[gutter_index++]);
    }
  }
  while (gutter_index < gutters.size()) {
    append_gap(gutters[gutter_index++]);
  }
  while (boundary_index < boundaries.size()) {
    append_gap(boundaries[boundary_index++]);
  }
  gap_geometry_->AddCrossGapDecorationSlots(paintable_gap_count);
}

void GridLanesGapAccumulator::AppendGutter(
    LayoutUnit center,
    wtf_size_t compact_track_index,
    Vector<CrossGap>& lane_cross_gaps) const {
  const LayoutUnit grid_axis_offset =
      gap_geometry_->GridAxisOffsetForLaneBoundary(compact_track_index);
  const bool is_for_columns = gap_geometry_->GetMainDirection() == kForColumns;
  const LogicalOffset offset = is_for_columns
                                   ? LogicalOffset(grid_axis_offset, center)
                                   : LogicalOffset(center, grid_axis_offset);
  lane_cross_gaps.emplace_back(offset);
}

void GridLanesGapAccumulator::RecordMainGapSegmentStates(
    wtf_size_t main_gap_index,
    LayoutUnit stacking_gap,
    Vector<TrackOpeningCoordinates>& blocked_intervals) {
  // Final border-box starts can differ from placement order when negative
  // margins or relative positioning shift a spanner before an earlier one.
  const auto start_position = &TrackOpeningCoordinates::start_position;
  if (!std::ranges::is_sorted(blocked_intervals, {}, start_position)) {
    std::ranges::sort(blocked_intervals, {}, start_position);
  }
  const bool is_for_columns = gap_geometry_->GetMainDirection() == kForColumns;
  MainGap& main_gap = gap_geometry_->MainGapAt(main_gap_index);
  GridLanesMainGapSegmentWalker walker(*gap_geometry_, main_gap_index);
  wtf_size_t segment_index = 0;
  wtf_size_t blocked_interval_index = 0;
  std::optional<wtf_size_t> blocked_run_start;
  const LayoutUnit content_start = is_for_columns
                                       ? gap_geometry_->GetContentBlockStart()
                                       : gap_geometry_->GetContentInlineStart();
  const LayoutUnit content_end = is_for_columns
                                     ? gap_geometry_->GetContentBlockEnd()
                                     : gap_geometry_->GetContentInlineEnd();
  LayoutUnit previous_offset = content_start;
  LayoutUnit previous_half_width;

  // Walk through the gap decoration segments for this `MainGap` to mark the
  // segments that are blocked by a spanner.
  while (const auto segment = walker.Next()) {
    // Only genuine interior gutters shorten the segment at their edges.
    LayoutUnit maybe_half_width;
    if (segment->end_type == CrossGap::Type::kGutter &&
        segment->end_offset != content_end) {
      maybe_half_width = stacking_gap / 2;
    }
    LayoutUnit start = previous_offset + previous_half_width;
    LayoutUnit end = segment->end_offset - maybe_half_width;
    // Gutters can overlap, touch, or reach a content edge. When trimming leaves
    // no positive-length segment, retain blocked state using untrimmed offsets.
    if (start >= end) {
      DCHECK_LE(previous_offset, segment->end_offset);
      DCHECK(start == end || segment->continues_overlap_window ||
             previous_offset == content_start ||
             segment->end_offset == content_end);
      start = previous_offset;
      end = segment->end_offset;
    }
    while (blocked_interval_index < blocked_intervals.size() &&
           blocked_intervals[blocked_interval_index].end_position <= start) {
      ++blocked_interval_index;
    }
    const bool is_blocked =
        blocked_interval_index < blocked_intervals.size() &&
        blocked_intervals[blocked_interval_index].start_position < end;

    if (is_blocked) {
      if (!blocked_run_start) {
        blocked_run_start = segment_index;
      }
    } else if (blocked_run_start) {
      main_gap.AddGapSegmentStateRange(
          {*blocked_run_start, segment_index,
           GapSegmentState(GapSegmentState::kBlocked)});
      blocked_run_start.reset();
    }

    ++segment_index;
    previous_offset = segment->end_offset;
    previous_half_width = maybe_half_width;
  }

  if (blocked_run_start) {
    // Close a blocked run that extends through the final segment.
    main_gap.AddGapSegmentStateRange(
        {*blocked_run_start, segment_index,
         GapSegmentState(GapSegmentState::kBlocked)});
  }
}

GridLanesGapAccumulator::Lane GridLanesGapAccumulator::CollectLane(
    const GridLanesDataVector& grid_lanes,
    wtf_size_t raw_track_index,
    wtf_size_t compact_track_index,
    const GridLanesGapGeometryState& state) const {
  const auto direction = gap_geometry_->GetMainDirection();
  const GridLaneData& lane_data = grid_lanes[raw_track_index];
  const GridLanesItemData* first_placed =
      lane_data.item_data.empty() ? nullptr
                                  : &FirstPlacedItemInLane(lane_data, state);

  Lane lane;
  const bool has_main_gaps = HasMainGaps();
  wtf_size_t item_count = 0;
  const auto record_item = [&](const GridLanesItemData& item) {
    ++item_count;
    if (has_main_gaps) {
      lane.items.push_back(LaneItem{
          .child_index = item.grid_lanes_placement_data->builder_child_index,
          .forward_stacking_start = item.ForwardStackingStart(),
          .forward_stacking_end = item.ForwardStackingEnd(),
          .is_item_start = item.is_item_start,
          .is_spanner = item.item->SpanSize(direction) > 1});
    }
    const bool has_preceding_item = &item != first_placed;
    if (has_preceding_item ||
        HasPrecedingItemInSpannedLanes(item, grid_lanes, direction, state)) {
      AppendGutter(FinalGutterCenter(item, state), compact_track_index,
                   lane.gutters);
    }
  };
  ForEachLaneItem(lane_data, state.is_fill_reverse, record_item);
  CHECK_LE(lane.gutters.size(), item_count);
  CHECK_GE(lane.gutters.size() + 1, item_count);
  EnsureCrossGapsOrdered(lane.gutters, OppositeDirection(direction));
  return lane;
}

void GridLanesGapAccumulator::CollectLaneEntries(
    const GridLanesDataVector& grid_lanes,
    const GridLanesGapGeometryState& state,
    Vector<Lane>& lanes) {
  CHECK_EQ(grid_lanes.size(), tracks_->EndLineOfImplicitGrid());
  lanes.ReserveInitialCapacity(UncollapsedTrackCount(*tracks_));
  ForEachUncollapsedTrack(*tracks_, [&](wtf_size_t raw_track_index,
                                        wtf_size_t compact_track_index) {
    lanes.push_back(
        CollectLane(grid_lanes, raw_track_index, compact_track_index, state));
  });
}

void GridLanesGapAccumulator::CollectFragmentLaneItems(
    const HeapVector<GridLanesCommittedGapItem>& fragment_items,
    Vector<Lane>& lanes) const {
  Vector<wtf_size_t> compact_indexes;
  if (!tracks_->CollapsedTrackIndexes().empty()) {
    compact_indexes.Fill(kNotFound, tracks_->EndLineOfImplicitGrid());
    ForEachUncollapsedTrack(*tracks_, [&](wtf_size_t raw, wtf_size_t compact) {
      compact_indexes[raw] = compact;
    });
  }
  for (wtf_size_t child_index = 0; child_index < fragment_items.size();
       ++child_index) {
    const auto& item = fragment_items[child_index];
    if (item.is_overflow_only) {
      continue;
    }
    const auto* item_data = item.item->item.Get();
    const auto& span = item_data->Span(kForColumns);
    for (wtf_size_t raw = span.StartLine(); raw < span.EndLine(); ++raw) {
      const wtf_size_t compact =
          compact_indexes.empty() ? raw : compact_indexes[raw];
      if (compact != kNotFound) {
        // TODO(crbug.com/343257585): Track items with alignment space across
        // fragments.
        lanes[compact].items.push_back(
            LaneItem{.child_index = child_index,
                     .is_item_start = raw == span.StartLine(),
                     .is_spanner = span.SpanSize() > 1,
                     .has_box_start = item.has_box_start,
                     .has_box_end = item.has_box_end});
      }
    }
  }
}

void GridLanesGapAccumulator::BuildFragmentLaneGaps(
    const GridLanesGapGeometryState& state,
    const HeapVector<GridLanesCommittedGapItem>& fragment_items,
    const FragmentBreakBounds& break_bounds,
    Vector<Lane>& lanes) {
  const LayoutUnit half_gap = state.stacking_gap / 2;
  const LayoutUnit other_half = state.stacking_gap - half_gap;
  const LayoutUnit gap_before_center =
      state.is_fill_reverse ? half_gap : other_half;
  const LayoutUnit gap_after_center =
      state.is_fill_reverse ? other_half : half_gap;

  Vector<std::optional<LayoutUnit>> gutter_centers(fragment_items.size());
  const auto record_gutter = [&](wtf_size_t child_index) {
    auto& gutter_center = gutter_centers[child_index];
    if (gutter_center) {
      return;
    }
    const auto& item = fragment_items[child_index];
    // In fill-reverse the gutter follows the box. A resumed piece's start
    // cannot position it.
    const LayoutUnit delta = state.is_fill_reverse
                                 ? item.StitchedToLocalEndOffset()
                                 : item.StitchedToLocalStartOffset();
    const LayoutUnit center = FinalGutterCenter(*item.item, state) + delta;
    // Drop a gutter only if its span crosses past a fragment break bound. A
    // gutter whose edge merely touches `break_bounds.block_start` or
    // `break_bounds.block_end` (for example next to a zero-height item) belongs
    // to this fragment.
    if (!break_bounds.Contains(center - gap_before_center,
                               center + gap_after_center)) {
      return;
    }
    gutter_center = center;
  };

  for (const auto& lane : lanes) {
    for (wtf_size_t i = 1; i < lane.items.size(); ++i) {
      const LaneItem& before = lane.items[i - 1];
      const LaneItem& after = lane.items[i];
      if (before.has_box_end && after.has_box_start) {
        record_gutter((state.is_fill_reverse ? before : after).child_index);
      }
    }
  }

  // A spanner gets the same gutter in every lane if any lane had an eligible
  // neighbor. Append in lane order to preserve each lane's paint slots.
  for (wtf_size_t track = 0; track < lanes.size(); ++track) {
    auto& [items, gutters] = lanes[track];
    for (wtf_size_t i = 0; i < items.size(); ++i) {
      const auto& center = gutter_centers[items[i].child_index];
      if (!center) {
        continue;
      }
      AppendGutter(*center, track, gutters);
      if (state.is_fill_reverse) {
        items[i].has_gutter_after = true;
        if (i + 1 < items.size() &&
            MarginBoxBlockStart(fragment_items[items[i + 1].child_index]) <=
                *center + gap_after_center) {
          items[i + 1].has_gutter_before = true;
        }
      } else {
        items[i].has_gutter_before = true;
        if (i > 0 &&
            MarginBoxBlockEnd(fragment_items[items[i - 1].child_index]) >=
                *center - gap_before_center) {
          items[i - 1].has_gutter_after = true;
        }
      }
    }
    EnsureCrossGapsOrdered(gutters, kForRows);
  }
  if (HasMainGaps()) {
    // TODO(crbug.com/343257585): Project per-fragment empty openings for
    // `rule-visibility-items: around`.
    gap_geometry_->SetEmptyOpenings(GridLanesEmptyOpenings(lanes.size()));
  }
}

const GapGeometry* GridLanesGapAccumulator::BuildCrossGaps(
    const Vector<Lane>& lanes,
    const ItemAlignmentSpaces& item_alignment_spaces,
    const GridLanesGapGeometryState& state,
    const BoxFragmentBuilder& builder,
    StackingAxisClipping clipping) {
  GridLanesItemOccupancy item_occupancy(
      HasMainGaps() ? UncollapsedTrackCount(*tracks_) : 0);

  for (wtf_size_t compact_track_index = 0; compact_track_index < lanes.size();
       ++compact_track_index) {
    Vector<TrackOpeningCoordinates> blocked_intervals;
    Vector<CrossGap> boundaries;
    if (HasMainGaps()) {
      boundaries = BuildArtificialCrossGaps(
          compact_track_index, lanes, item_alignment_spaces, state, builder,
          clipping, item_occupancy[compact_track_index], blocked_intervals);
    }
    AppendLaneCrossGaps(lanes[compact_track_index].gutters, boundaries,
                        compact_track_index);
    if (compact_track_index > 0 && !blocked_intervals.empty()) {
      RecordMainGapSegmentStates(compact_track_index - 1, state.stacking_gap,
                                 blocked_intervals);
    }
  }
  if (HasMainGaps()) {
    gap_geometry_->SetItemOccupancy(std::move(item_occupancy));
  }
  if (!HasMainGaps() && !HasCrossGaps()) {
    return nullptr;
  }
  return gap_geometry_;
}

}  // namespace blink
