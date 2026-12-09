// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GAP_GAP_GEOMETRY_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GAP_GAP_GEOMETRY_H_

#include <optional>

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/layout/gap/gap_intersection.h"
#include "third_party/blink/renderer/core/layout/gap/main_gap.h"
#include "third_party/blink/renderer/core/layout/geometry/logical_offset.h"
#include "third_party/blink/renderer/core/layout/geometry/writing_mode_converter.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/style/grid_enums.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

class ComputedStyle;
template <typename T>
class GapDataList;
class PhysicalBoxFragment;

// This bitmask indicates whether an intersection is blocked due to the presence
// of a spanning item in one or both directions. When considering column gaps,
// `kBlockedBefore` means the intersection is blocked by a spanning item
// upwards and `kBlockedAfter` means it is blocked downwards. When
// considering row gaps, `kBlockedBefore` means the intersection is blocked by a
// spanning item to the left and `kBlockedAfter` means it is blocked to the
// right.
class CORE_EXPORT BlockedStatus {
 public:
  enum BlockStatusId : unsigned {
    kNone = 0,
    kBlockedBefore = 1 << 0,
    kBlockedAfter = 1 << 1,
  };

  inline bool HasBlockedStatus(BlockStatusId status) const {
    return (status_ & status) != 0;
  }
  inline void SetBlockedStatus(BlockStatusId status) { status_ |= status; }

  inline bool operator&(BlockStatusId status) const {
    return HasBlockedStatus(status);
  }
  inline BlockedStatus& operator|=(BlockStatusId status) {
    SetBlockedStatus(status);
    return *this;
  }

 private:
  wtf_size_t status_{kNone};
};

using MainGaps = Vector<MainGap>;
using CrossGaps = Vector<CrossGap>;

// Gap geometry is used to determine gap locations for the purpose of painting
// gap decorations.
//
// Grid-lanes also uses artificial cross gaps for item visibility and spanner
// clearance, not paintable gutters. See the GridLanesGapGeometry class comment
// in grid_lanes_gap_geometry.h for details.
//
// See third_party/blink/renderer/core/layout/gap/README.md for more.
class CORE_EXPORT GapGeometry : public GarbageCollected<GapGeometry> {
 public:
  enum ContainerType {
    kGrid,
    kGridLanes,
    kFlex,
    kMultiColumn,
  };

  // Describes how gap-decoration placement order differs from geometric
  // paint order. Used by both flex (`flex-wrap: wrap-reverse` /
  // reversed `flex-direction`) and grid-lanes (`track-reverse` /
  // `fill-reverse`).
  struct PlacementReversal {
    PlacementReversal(bool reverse_main_assignment_order,
                      bool reverse_within_owner)
        : reverse_main_assignment_order(reverse_main_assignment_order),
          reverse_within_owner(reverse_within_owner) {
      CHECK(reverse_main_assignment_order || reverse_within_owner);
    }

    bool operator==(const PlacementReversal&) const = default;

    // Reverses `MainGap` assignment. For flex, this also reverses the order
    // of the owner groups (flex lines) that make up the axis-wide stitched
    // `CrossGap` pattern. For grid-lanes, `CrossGap` patterns are always
    // independent per lane, so this reverses only the `MainGap` sequence.
    const bool reverse_main_assignment_order;
    // Reverses `CrossGap` assignment within each owner (flex line / grid
    // lane).
    const bool reverse_within_owner;
  };

  // Describes a range of gap indices starting at index `start` and continuing
  // for `count` indices.
  struct GapIndexRange {
    wtf_size_t start;
    wtf_size_t count;

    bool operator==(const GapIndexRange&) const = default;
  };

  void Trace(Visitor* visitor) const {}

  // Also compares the fields of the container-specific subclass.
  bool operator==(const GapGeometry& other) const;

  // Per-side outward extension (in logical space) caused by negative gap
  // decoration insets pushing decorations past the content box edges.
  struct GapDecorationInkOutsets {
    LayoutUnit inline_start;
    LayoutUnit inline_end;
    LayoutUnit block_start;
    LayoutUnit block_end;
  };

  // Computes the physical bounding rect for gap decorations ink overflow.
  // `inline_thickness` / `block_thickness` account for the rule width.
  // `outsets` accounts for negative insets that push decorations past the
  // content box edges.
  PhysicalRect ComputeInkOverflowForGaps(
      WritingDirectionMode writing_direction,
      const PhysicalSize& container_size,
      LayoutUnit inline_thickness,
      LayoutUnit block_thickness,
      const GapDecorationInkOutsets& outsets) const;

  // Returns a conservative upper bound on `GetMaxInsetWidth` for rule insets
  // in `direction`, including distributed crossing gaps and flex or grid-lanes
  // overlap windows. Used for ink overflow computation.
  LayoutUnit MaxInsetWidthBound(GridTrackSizingDirection direction) const;

  // Returns true if a rule endpoint can be an interior cap. An interior cap is
  // a dangling endpoint whose crossing rule segment is removed by
  // `rule-visibility-items: between`. Only grid and multicol have them.
  bool CanHaveInteriorCaps() const {
    return container_type_ == ContainerType::kGrid ||
           container_type_ == ContainerType::kMultiColumn;
  }

  // Returns the only nonzero percentage basis that a cap inset in `direction`
  // can have: the width of the crossing gutter at an interior cap. All other
  // caps have a basis of 0. Returns 0 if the container cannot have interior
  // caps.
  LayoutUnit MaxCapInsetWidthBound(GridTrackSizingDirection direction) const {
    return CanHaveInteriorCaps() ? MaxInsetWidthBound(direction) : LayoutUnit();
  }

  ContainerType GetContainerType() const { return container_type_; }

  void SetInlineGapSize(LayoutUnit size) { inline_gap_size_ = size; }
  LayoutUnit GetInlineGapSize() const { return inline_gap_size_; }

  void SetBlockGapSize(LayoutUnit size) { block_gap_size_ = size; }
  LayoutUnit GetBlockGapSize() const { return block_gap_size_; }

  void SetContentInlineOffsets(LayoutUnit start_offset, LayoutUnit end_offset);
  LayoutUnit GetContentInlineStart() const { return content_inline_start_; }
  LayoutUnit GetContentInlineEnd() const { return content_inline_end_; }

  void SetContentBlockOffsets(LayoutUnit start_offset, LayoutUnit end_offset);
  LayoutUnit GetContentBlockStart() const { return content_block_start_; }
  LayoutUnit GetContentBlockEnd() const { return content_block_end_; }

  void ReserveMainGaps(wtf_size_t capacity) {
    main_gaps_.ReserveInitialCapacity(capacity);
  }

  void ReserveCrossGaps(wtf_size_t capacity) {
    cross_gaps_.ReserveInitialCapacity(capacity);
  }

  MainGap& AddMainGap(LayoutUnit offset,
                      SpannerMainGapType type = SpannerMainGapType::kNone) {
    if (type != SpannerMainGapType::kNone) {
      CHECK_EQ(container_type_, ContainerType::kMultiColumn);
      ++spanner_main_gap_count_;
    }
    UpdateGapBounds(offset, main_direction_);
    main_gaps_.emplace_back(offset, type);
    return main_gaps_.back();
  }

  CrossGap& AddCrossGap(LogicalOffset offset,
                        CrossGap::Type type = CrossGap::Type::kGutter) {
    cross_gaps_.emplace_back(offset, type);
    UpdateCrossGapBounds(cross_gaps_.back());
    return cross_gaps_.back();
  }

  CrossGap& AddCrossGap(LogicalOffset offset,
                        CrossGap::EdgeIntersectionState state) {
    CrossGap& gap = AddCrossGap(offset);
    gap.SetEdgeIntersectionState(state);
    return gap;
  }

  void RemoveLastMainGap() {
    CHECK(!main_gaps_.empty());
    if (main_gaps_.back().IsSpannerMainGap()) {
      CHECK_GT(spanner_main_gap_count_, 0u);
      --spanner_main_gap_count_;
    }
    main_gaps_.pop_back();
    RecomputeGapBounds();
  }

  MainGap& MainGapAt(wtf_size_t index) {
    CHECK_LT(index, main_gaps_.size());
    return main_gaps_[index];
  }

  const MainGap& MainGapAt(wtf_size_t index) const {
    CHECK_LT(index, main_gaps_.size());
    return main_gaps_[index];
  }

  CrossGap& CrossGapAt(wtf_size_t index) {
    CHECK_LT(index, cross_gaps_.size());
    return cross_gaps_[index];
  }

  wtf_size_t MainGapCount() const { return main_gaps_.size(); }
  wtf_size_t CrossGapCount() const { return cross_gaps_.size(); }
  wtf_size_t GapCount(GridTrackSizingDirection direction) const {
    return IsMainDirection(direction) ? MainGapCount() : CrossGapCount();
  }

  // Returns the number of gaps in `direction` in this fragment that can be
  // painted. Artificial boundaries do not consume decoration values.
  wtf_size_t PaintableGapCount(GridTrackSizingDirection direction) const;

  // Records how this container's placement order differs from geometric paint
  // order.
  void SetGapPlacementReversal(PlacementReversal reversal) {
    gap_placement_reversal_.emplace(reversal);
  }

  // Returns whether geometric (paint order) gap indices need to be mapped to
  // decoration value assignments. This is always true for grid-lanes
  // `CrossGap`s because each lane has an independent sequence. For flex, it is
  // true for `CrossGap`s when `flex-direction` is reversed or `flex-wrap` is
  // `wrap-reverse`, and for `MainGap`s only with `wrap-reverse`.
  bool NeedsDecorationValueAssignmentMapping(
      GridTrackSizingDirection track_direction) const;

  // Describes this gap's position in the sequence used to assign decoration
  // values. Main gaps and flex cross gaps use a container-wide sequence.
  // Grid-lanes cross gaps use a separate sequence for each lane.
  struct DecorationValueAssignment {
    // Index of this gap in the resolved decoration value sequence.
    wtf_size_t value_index;

    // Number of gaps in that sequence. Used to resolve repeaters.
    wtf_size_t gap_count;
  };

  // Tracks paint order and finds the decoration value assignment for each
  // paintable gap in one direction of a fragment. `box_fragment` must own
  // `gap_geometry`.
  class CORE_EXPORT DecorationValueCursor {
    STACK_ALLOCATED();

   public:
    DecorationValueCursor(const GapGeometry& gap_geometry,
                          const PhysicalBoxFragment& box_fragment,
                          GridTrackSizingDirection track_direction);

    // Use this count to create the value accessors. To look up values, use
    // the count from the assignment, which can be specific to one lane.
    wtf_size_t InitialGapSlotCount() const { return gap_slot_count_; }

    // Visits each paintable gap in this fragment in increasing geometric order,
    // invoking `callback(gap_index, assignment, cross_gap_owner_index)`.
    // `gap_index` is the index in this fragment's gap vector, not the paint
    // order index. `cross_gap_owner_index` is the index of the gap's flex line
    // or grid lane, or `std::nullopt` if the gap has no owner. Must be called
    // at most once per cursor.
    template <typename Callback>
    void ForEachPaintableGap(Callback&& callback) {
      CHECK_EQ(paint_order_gap_index_, 0u);
      const wtf_size_t gap_count = gap_geometry_.GapCount(track_direction_);
      for (wtf_size_t gap_index = 0; gap_index < gap_count; ++gap_index) {
        if (gap_geometry_.IsPaintableGap(track_direction_, gap_index)) {
          const DecorationValueAssignment assignment = AdvanceToGap(gap_index);
          callback(gap_index, assignment, cross_gap_owner_index_);
        }
      }
    }

   private:
    DecorationValueAssignment AdvanceToGap(wtf_size_t gap_index);

    const GapGeometry& gap_geometry_;
    GridTrackSizingDirection track_direction_;
    wtf_size_t gap_slot_count_ = 0;
    // Set only when row gaps need indices that span all fragments.
    const PhysicalBoxFragment* fragment_to_stitch_ = nullptr;
    std::optional<wtf_size_t> cross_gap_owner_index_;
    // Counts only paintable gaps in this fragment. Gaps that only mark
    // boundaries do not use slots in the value lists.
    wtf_size_t paint_order_gap_index_ = 0;
  };

  // Returns the decoration value index for a `CrossGap`.
  // `stitched_gap_index` is the gap's index in the full container's flattened
  // `CrossGap` list. `line_range` is its flex line's range in that list.
  wtf_size_t DecorationValueIndexForCrossGap(wtf_size_t stitched_gap_index,
                                             GapIndexRange line_range,
                                             wtf_size_t gap_slot_count) const;

  void SetMainDirection(GridTrackSizingDirection direction) {
    CHECK(direction == main_direction_ ||
          (main_gaps_.empty() && cross_gaps_.empty()));
    main_direction_ = direction;
  }

  GridTrackSizingDirection GetMainDirection() const { return main_direction_; }

  bool IsMainDirection(GridTrackSizingDirection direction) const {
    return main_direction_ == direction;
  }

  const Vector<MainGap>& GetMainGaps() const { return main_gaps_; }

  const Vector<CrossGap>& GetCrossGaps() const { return cross_gaps_; }

  // Returns the center offset of the gap at the specified `gap_index` in the
  // given `direction` (main or cross axis). For the main axis, it returns the
  // offset directly. For the cross axis, it returns either the inline or block
  // offset depending on the direction (columns or rows).
  LayoutUnit GetGapCenterOffset(GridTrackSizingDirection direction,
                                wtf_size_t gap_index) const;

  // Gap Decorations are painted relative to intersection points within a gap.
  // This method fills `intersections` with the ordered intersection offsets for
  // the gap at `gap_index`. The general pattern is: container content-start ->
  // MainxCross intersections -> container content-end. The middle intersections
  // depend on the container type and direction.
  //
  // We reset `intersections` (Shrink(0)) before populating, so the buffer's
  // capacity is preserved through loop iterations. This makes reuse across a
  // gap loop allocation-free after the first call. `intersections` stays empty
  // for a main gap that cannot be painted, so callers that paint must visit
  // only paintable gaps (for example via
  // `DecorationValueCursor::ForEachPaintableGap`).
  //
  // `cross_gap_owner_index` is the forward-only cursor identifying the owner of
  // the cross gap being processed: the flex line (main gap) for flex, or the
  // lane for grid-lanes.
  // `rule_visibility` selects item boundaries and empty-space data for
  // grid-lanes main gaps.
  void GenerateIntersectionListForGap(
      GridTrackSizingDirection direction,
      wtf_size_t gap_index,
      std::optional<wtf_size_t> cross_gap_owner_index,
      RuleVisibilityItems rule_visibility,
      Vector<GapIntersection>& intersections) const;

  // Determines whether the intersection at `intersection_index` within
  // `gap_index` lies on the container boundary. Typically, the first and last
  // intersections are at the container edge, but for flex cross gaps, we must
  // first check if the gap itself is an edge gap before deciding whether the
  // first or last intersection is at the container edge.
  bool IsIntersectionAtContainerEdge(
      wtf_size_t gap_index,
      wtf_size_t intersection_index,
      wtf_size_t intersection_count,
      bool is_main_gap,
      const Vector<GapIntersection>& intersections) const;

  // Returns true if the intersection should be treated as a "cap" for
  // decoration purposes (i.e. an endpoint with no visible crossing decoration
  // to join with). An intersection is a cap if it is either:
  // - At the container boundary (per IsIntersectionAtContainerEdge), or
  // - A dangling interior endpoint with no visible crossing decoration
  //   (https://github.com/w3c/csswg-drafts/issues/13697).
  // Otherwise the intersection is a "junction" (it has a crossing decoration
  // that the main decoration joins with). `gap_index` is the index of the gap
  // itself and `intersection_index` is the index of the intersection point
  // within that gap.
  bool IsCapIntersection(GridTrackSizingDirection cross_direction,
                         wtf_size_t gap_index,
                         wtf_size_t intersection_index,
                         bool is_main_gap,
                         RuleVisibilityItems rule_visibility,
                         RuleVisibilityItems cross_rule_visibility,
                         const Vector<GapIntersection>& intersections) const;

  // Returns whether `overlap-join` endpoints depend on the crossing rule width.
  // Flex and multicol main-direction gaps do not overlap crossing rules, so
  // their `overlap-join` inset uses only the crossing gutter width.
  bool OverlapJoinUsesCrossDecorationWidth(bool is_main) const {
    return !is_main || (container_type_ != ContainerType::kFlex &&
                        container_type_ != ContainerType::kMultiColumn);
  }

  // Resolves the cross-direction rule widths by geometric gap index.
  // Non-paintable entries (such as spanner main gaps and artificial cross gaps)
  // have width 0. `box_fragment` must own this geometry.
  Vector<int> ResolveCrossDecorationWidths(
      const PhysicalBoxFragment& box_fragment,
      GridTrackSizingDirection cross_direction,
      const GapDataList<int>& cross_rule_widths) const;

  // Returns the cross-direction decoration width at the given intersection,
  // used by `overlap-join` to determine how far the decoration should extend.
  // Must not be called for cap intersections, which have no crossing
  // decoration (https://github.com/w3c/csswg-drafts/issues/13697).
  LayoutUnit GetCrossDecorationWidthForIntersection(
      wtf_size_t gap_index,
      wtf_size_t intersection_index,
      bool is_main_gap,
      const Vector<GapIntersection>& intersections,
      const Vector<int>& cross_decoration_widths) const;

  // Returns the base width used to resolve percentage inset values at the
  // intersection located at `intersection_index`. Container edges return 0.
  // For most junction intersections, this is the cross width at that point
  // (via `GetCrossWidthForIntersection()`). For flex and grid lanes
  // main-direction overlap intersections, this instead returns the overlap
  // window size. Takes `intersections` list because logic here depends on
  // neighboring entries to detect overlaps.
  LayoutUnit GetMaxInsetWidth(
      GridTrackSizingDirection track_direction,
      wtf_size_t gap_index,
      wtf_size_t intersection_index,
      bool is_main_gap,
      const Vector<GapIntersection>& intersections) const;

  // Returns the cross gap width at the intersection located at
  // `intersection_index`. Returns 0 for cap intersections. For junction
  // intersections in grid and multicol, returns the cross gutter width. For
  // flex main-direction intersections, returns the per-line cross gap size.
  // Takes `intersections` list because logic here depends on neighboring
  // entries to identify cap and spanner-adjacent intersections.
  LayoutUnit GetCrossWidthForIntersection(
      GridTrackSizingDirection track_direction,
      wtf_size_t gap_index,
      wtf_size_t intersection_index,
      bool is_main_gap,
      const Vector<GapIntersection>& intersections) const;

  // Returns the `GapSegmentState` for the intersection at `secondary_index`
  // within the gap at `primary_index` in the `track_direction`.
  GapSegmentState GetIntersectionGapSegmentState(
      GridTrackSizingDirection track_direction,
      wtf_size_t primary_index,
      wtf_size_t secondary_index) const;

  const GapSegmentStateRanges* GetGapSegmentStateRangesForGap(
      GridTrackSizingDirection track_direction,
      wtf_size_t gap_index) const;

  // Determines if a given track at `secondary_index` is covered for gap at
  // `primary_index`. For the given `track_direction`, this function looks up
  // any spanners associated with the gap at `primary_index`. If no spanners
  // exist, the track is uncovered. Otherwise, it determines if
  // `secondary_index` falls within any of the gap spanner ranges, indicating
  // that the track is covered by a spanning item.
  bool IsTrackCovered(GridTrackSizingDirection track_direction,
                      wtf_size_t primary_index,
                      wtf_size_t secondary_index) const;

  // Determines the blocked status of a specific intersection within a grid.
  // `primary_index` represents the gap index along the track direction and
  // `secondary_index` identifies the specific intersection within that gap.
  BlockedStatus GetIntersectionBlockedStatus(
      GridTrackSizingDirection track_direction,
      wtf_size_t primary_index,
      wtf_size_t secondary_index,
      const Vector<GapIntersection>& intersections) const;

  // Derives the blocked status for an intersection from precomputed
  // gap segment states, without querying the ranges.
  static BlockedStatus BlockedStatusFromGapStates(
      const Vector<GapIntersection>& intersections,
      wtf_size_t index);

  blink::String ToString(bool verbose = false) const;

  // `is_cap_intersection` indicates whether the intersection is a cap (at a
  // container edge or a dangling interior endpoint with no visible crossing
  // decoration; https://github.com/w3c/csswg-drafts/issues/13697).
  LayoutUnit ComputeInsetEnd(const ComputedStyle& style,
                             bool is_cap_intersection,
                             bool is_column_gap,
                             bool is_main,
                             bool has_joining_decoration,
                             LayoutUnit cross_gap_width,
                             LayoutUnit cross_decoration_width) const;

  // `is_cap_intersection` indicates whether the intersection is a cap (at a
  // container edge or a dangling interior endpoint with no visible crossing
  // decoration; https://github.com/w3c/csswg-drafts/issues/13697).
  LayoutUnit ComputeInsetStart(const ComputedStyle& style,
                               bool is_cap_intersection,
                               bool is_column_gap,
                               bool is_main,
                               bool has_joining_decoration,
                               LayoutUnit cross_gap_width,
                               LayoutUnit cross_decoration_width) const;

 protected:
  // Only the subclass for each container type can create or copy a
  // `GapGeometry`, so the container type always matches the concrete type.
  explicit GapGeometry(ContainerType container_type)
      : container_type_(container_type) {}
  GapGeometry(const GapGeometry&) = default;

  // This copy-esque constructor allows creating a new GapGeometry
  // instance based on an existing one, while replacing the main gaps and
  // content block offsets. This is useful for fragmentation where most states
  // remain the same, but the content block offsets and main gaps may differ.
  GapGeometry(const GapGeometry& other,
              MainGaps&& new_main_gaps,
              LayoutUnit new_content_block_start,
              LayoutUnit new_content_block_end)
      : inline_gap_size_(other.inline_gap_size_),
        block_gap_size_(other.block_gap_size_),
        container_type_(other.container_type_),
        main_gaps_(std::move(new_main_gaps)),
        cross_gaps_(other.cross_gaps_),
        spanner_main_gap_count_(CountSpannerMainGaps(main_gaps_)),
        gap_placement_reversal_(other.gap_placement_reversal_),
        content_inline_start_(other.content_inline_start_),
        content_inline_end_(other.content_inline_end_),
        content_block_start_(new_content_block_start),
        content_block_end_(new_content_block_end),
        main_direction_(other.main_direction_) {
    RecomputeGapBounds();
  }

  // Fills `intersections` for a grid or multicol main gap.
  // Kept in the base class because both containers have identical behavior.
  void GenerateMainIntersectionListForGridAndMulticol(
      GridTrackSizingDirection direction,
      GapSegmentStateCursor& cursor,
      Vector<GapIntersection>& intersections) const;

  // Returns one flex line's or grid lane's range in this geometry's flattened
  // `CrossGap` list. `owner_index` identifies the main gap after the owner, or
  // `main_gaps_.size()` for the trailing owner.
  GapIndexRange CrossGapRangeForOwner(wtf_size_t owner_index) const;

  // Each `column-rule-*` and `row-rule-*` property can hold a list of values.
  // Layout assigns these values to the cross gaps of the whole container, one
  // value per cross gap, in placement order. We call this order the assignment
  // sequence, and each position in it a gap slot. This struct holds the
  // assignment that layout stored for the cross gaps of one fragment.
  struct StoredCrossGapDecorationValues {
    bool operator==(const StoredCrossGapDecorationValues&) const = default;

    // The gap slot of each cross gap in this fragment, in paint order. This is
    // the index of the cross gap's value in each value list.
    Vector<wtf_size_t> value_indices;

    // The number of gap slots in the assignment sequence. This is the number of
    // cross gaps in all fragments of the container, not only in this fragment.
    // It is used to resolve repeaters in the value lists.
    wtf_size_t gap_slot_count = 0;
  };

 private:
  // Compares the fields of the container-specific subclass. `other` has the
  // same container type as this geometry.
  virtual bool HasEqualSubclassFields(const GapGeometry& other) const = 0;

  // Fills `intersections` for a main gap at `gap_index`, between the
  // container content start and content end. The intersections with cross
  // gaps are container-specific. `rule_visibility` selects grid-lanes item
  // endpoints and actual occupancy.
  virtual void GenerateMainIntersectionList(
      GridTrackSizingDirection direction,
      wtf_size_t gap_index,
      RuleVisibilityItems rule_visibility,
      GapSegmentStateCursor& cursor,
      Vector<GapIntersection>& intersections) const = 0;

  // Fills `intersections` for a cross gap at `gap_index`.
  // `cross_gap_owner_index` is the owner of the cross gap (flex line or grid
  // lane), when there is one.
  virtual void GenerateCrossIntersectionList(
      GridTrackSizingDirection direction,
      wtf_size_t gap_index,
      std::optional<wtf_size_t> cross_gap_owner_index,
      GapSegmentStateCursor& cursor,
      Vector<GapIntersection>& intersections) const = 0;

  // Returns the decoration value assignment that layout stored for the cross
  // gaps of this fragment, or `nullptr` if layout did not store one.
  virtual const StoredCrossGapDecorationValues*
  GetStoredCrossGapDecorationValues() const {
    return nullptr;
  }

  // Returns the number of row gap slots across all fragments. A gap suppressed
  // at a break still takes a slot, so later gaps keep their assigned values.
  // Returns `std::nullopt` if this container does not fragment row gaps.
  // `box_fragment` must be part of a fragmented box. Subclasses that return a
  // count must also override `StitchedRowGapIndex()`.
  virtual std::optional<wtf_size_t> StitchedRowGapCount(
      const PhysicalBoxFragment& box_fragment) const {
    return std::nullopt;
  }

  // Converts a fragment-relative paint-order row-gap index (excluding
  // non-paintable gaps) to its index across the whole container. Called only
  // when `StitchedRowGapCount()` returns a count. `box_fragment` must be part
  // of a fragmented box. `cross_gap_owner_index` identifies the owning flex
  // line for column flex.
  virtual wtf_size_t StitchedRowGapIndex(
      const PhysicalBoxFragment& box_fragment,
      wtf_size_t paint_order_gap_index,
      std::optional<wtf_size_t> cross_gap_owner_index) const;

  // Returns whether each cross gap belongs to an owner (such as a flex line or
  // grid lane). Grid and multicol cross gaps cross the whole container, so they
  // have no owner.
  virtual bool CrossGapsHaveOwners() const { return false; }

  // Returns an owner's range among paintable cross gaps, excluding artificial
  // boundaries. Without artificial gaps this matches the geometry range.
  virtual GapIndexRange PaintableCrossGapRangeForOwner(
      wtf_size_t owner_index) const {
    return CrossGapRangeForOwner(owner_index);
  }

  // Marks which segments of the main gap at `gap_index` are next to empty
  // space.
  virtual void MarkEmptySegments(GridTrackSizingDirection direction,
                                 wtf_size_t gap_index,
                                 RuleVisibilityItems rule_visibility,
                                 Vector<GapIntersection>& intersections) const {
  }

  // Returns the largest cross gap size, or `std::nullopt` if all cross gaps
  // use the uniform gap size.
  virtual std::optional<LayoutUnit> MaxCrossGapSize() const {
    return std::nullopt;
  }

  // Returns the size of the cross gaps on the side of `intersection` along the
  // main gap at `main_gap_index`, or `std::nullopt` if all cross gaps use the
  // uniform gap size.
  virtual std::optional<LayoutUnit> CrossGapSizeAtMainGapIntersection(
      wtf_size_t main_gap_index,
      const GapIntersection& intersection) const {
    return std::nullopt;
  }

  // Returns the widest cross decoration at the main gap intersection at
  // `intersection_index`, or `std::nullopt` if the intersection's cross
  // decoration width comes from `cross_decoration_widths` by index. For an
  // overlap window, the result covers the whole window.
  virtual std::optional<LayoutUnit> CrossDecorationWidthAtMainGapIntersection(
      wtf_size_t main_gap_index,
      wtf_size_t intersection_index,
      const Vector<GapIntersection>& intersections,
      const Vector<int>& cross_decoration_widths) const {
    return std::nullopt;
  }

  static wtf_size_t CountSpannerMainGaps(const MainGaps& main_gaps);

  void UpdateGapBounds(LayoutUnit offset, GridTrackSizingDirection direction);
  void UpdateCrossGapBounds(const CrossGap& gap);

  // Rebuilds cached bounds after removing a gap or replacing main gaps with
  // fragment-relative gaps. These changes can invalidate the stored extrema.
  void RecomputeGapBounds();

  // Returns whether a cross-gap intersection is adjacent to a synthetic main
  // gap that represents a spanner boundary.
  bool IsSpannerBoundaryIntersection(wtf_size_t intersection_index,
                                     bool is_main_gap) const;

  // Returns the size of the crossing gutter at `intersection`, on the gap at
  // `gap_index` in `track_direction`. For flex main gaps, this is the
  // effective gap size of the flex line on the side of `intersection`.
  // Otherwise, it is the uniform gutter size.
  LayoutUnit CrossingGapSizeAt(GridTrackSizingDirection track_direction,
                               wtf_size_t gap_index,
                               const GapIntersection& intersection) const;

  // Returns whether the gap at `gap_index` in `direction` can be painted.
  // `gap_index` is an index into this fragment's gaps. Spanner main gaps and
  // artificial cross gaps only generate intersections, and cannot be painted.
  bool IsPaintableGap(GridTrackSizingDirection direction,
                      wtf_size_t gap_index) const;

  // `fragment_relative_gap_index` is the index in this fragment's gap vector.
  // `stitched_gap_index` is the paint order index in this fragment, or in the
  // full container for row gaps that need stitching.
  // `gap_slot_count` is the slot count before any adjustment for the lane.
  DecorationValueAssignment DecorationValueAssignmentForGap(
      GridTrackSizingDirection track_direction,
      wtf_size_t fragment_relative_gap_index,
      wtf_size_t stitched_gap_index,
      wtf_size_t gap_slot_count,
      std::optional<wtf_size_t> cross_gap_owner_index) const;

  // Advances `owner_index` to the flex line or grid lane that owns
  // `cross_gap_index`. Call with cross gap indices in increasing order.
  // Use `MainGapCount()` for the last flex line or grid lane, which has no
  // main gap after it.
  void AdvanceCrossGapOwnerCursor(wtf_size_t cross_gap_index,
                                  wtf_size_t& owner_index) const;

  // Maps a `MainGap`'s index in geometric paint order to its decoration value
  // index when placement reverses the main assignment sequence.
  wtf_size_t DecorationValueIndexForReversedMainGap(
      wtf_size_t stitched_gap_index,
      wtf_size_t gap_slot_count) const;

  // Fills `intersections` for a main gap at `gap_index`. The list includes:
  // - container content start
  // - Intersections with cross gaps (container-specific)
  // - container content end.
  // All offsets are in increasing order along `direction`. Leaves
  // `intersections` empty when the gap cannot be painted (see
  // `IsPaintableGap`).
  void BuildMainIntersectionList(GridTrackSizingDirection direction,
                                 wtf_size_t gap_index,
                                 RuleVisibilityItems rule_visibility,
                                 Vector<GapIntersection>& intersections) const;

  // Fills `intersections` for a cross gap at `gap_index`. For grid containers,
  // this includes the container content edges and every main gap offset. For
  // flex containers, it includes the cross-gap start offset and its computed
  // end offset. `cross_gap_owner_index` is the owner of the cross gap being
  // processed (flex line or grid lane), when there is one.
  void BuildCrossIntersectionList(
      GridTrackSizingDirection direction,
      wtf_size_t gap_index,
      std::optional<wtf_size_t> cross_gap_owner_index,
      Vector<GapIntersection>& intersections) const;

  // For `overlap-join`, computes the inset so the main-direction decoration
  // extends to meet the far edge of the cross-direction decoration at each
  // junction intersection. When `has_joining_decoration` is false (e.g. at cap
  // intersections or when the adjacent segment is not visible), the inset is 0.
  // At junction intersections the inset is negative, pulling the endpoint
  // outward to the far edge of the cross decoration width.
  LayoutUnit ComputeOverlapJoinInset(bool has_joining_decoration,
                                     bool is_main,
                                     LayoutUnit cross_gap_width,
                                     LayoutUnit cross_decoration_width) const;

  // In flex it refers to the gap between flex items, and in grid it
  // refers to the column gutter size.
  LayoutUnit inline_gap_size_;
  // In flex it refers to the gap between flex lines, and in grid it
  // refers to the row gutter size.
  LayoutUnit block_gap_size_;

  ContainerType container_type_;

  MainGaps main_gaps_;
  CrossGaps cross_gaps_;

  // Bounds of gap offsets used by paint, including spanner endpoints, separate
  // from the content endpoints. Empty axes must not expand the content bounds.
  LogicalOffset min_gap_offset_{LayoutUnit::Max(), LayoutUnit::Max()};
  LogicalOffset max_gap_offset_{LayoutUnit::Min(), LayoutUnit::Min()};

  // Number of main gaps created for spanner boundaries. Only multicol creates
  // these gaps. They are not painted and do not consume decoration values.
  wtf_size_t spanner_main_gap_count_ = 0;

  // Describes how gap placement order differs from geometric paint order.
  // See `SetGapPlacementReversal`.
  std::optional<PlacementReversal> gap_placement_reversal_;

  // These represent the offsets of the content where the gaps begin and end.
  // We use separate LayoutUnits instead of LogicalOffsets, since these are more
  // like "ranges" rather than points since we care about how "long" the content
  // is in each direction, not the exact coordinate of where it starts.
  LayoutUnit content_inline_start_;
  LayoutUnit content_inline_end_;
  LayoutUnit content_block_start_;
  LayoutUnit content_block_end_;

  // TODO(javiercon): Consider making this type a display agnostic type that
  // uses inline/block rather than rows/columns.
  GridTrackSizingDirection main_direction_ = kForRows;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GAP_GAP_GEOMETRY_H_
