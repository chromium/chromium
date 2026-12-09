// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_LANES_GRID_LANE_DATA_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_LANES_GRID_LANE_DATA_H_

#include "third_party/blink/renderer/core/layout/grid/grid_break_token_data.h"
#include "third_party/blink/renderer/core/layout/grid/grid_item.h"
#include "third_party/blink/renderer/core/layout/grid_lanes/track_opening.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"

namespace blink {

// Placement data shared by every lane entry for a single grid-lanes item.
struct GridLanesItemPlacementData
    : public GarbageCollected<GridLanesItemPlacementData> {
  explicit GridLanesItemPlacementData(
      const GridItemPlacementData& placement_data,
      LayoutUnit margin_block_start,
      LayoutUnit margin_block_end)
      : placement_data(placement_data),
        margin_block_start(margin_block_start),
        margin_block_end(margin_block_end) {}

  void Trace(Visitor* visitor) const { visitor->Trace(subgrid_layout_subtree); }

  GridItemPlacementData placement_data;
  LayoutUnit margin_block_start;
  LayoutUnit margin_block_end;

  // Total border-box block size before fragmentation. Compare this with the
  // child's consumed block size to detect expansion without mutating placement.
  LayoutUnit total_block_size;

  // Finalized inherited geometry, including any updates from item placement.
  Member<const GridLayoutSubtree> subgrid_layout_subtree;

  // Border-box extent in the stacking axis before fragmentation. In column
  // grid-lanes this will match total_block_size, but in row grid-lanes it may
  // differ.
  LayoutUnit stacking_axis_length;

  // Total border-box size for stacking-axis stretch during fragmentation.
  // This size may expand as a result of fragmentation break rules. An unset
  // value means no stretch, unlike a fixed size of zero.
  std::optional<LayoutUnit> stretch_size_in_stacking_axis;

  // Placement bounds in forward stacking order. `forward_stacking_end` is
  // `forward_stacking_start` plus the item's margin-box size and trailing
  // stacking-axis gap, clamped to be non-negative. Self-alignment and
  // fill-reverse may move the item without changing these positions.
  LayoutUnit forward_stacking_start;
  LayoutUnit forward_stacking_end;

  // Index of the item's fragment in the container builder during normal layout.
  // During fragmentation collection there are no builder children, so this is
  // the item's pre-fragmentation ordinal, used to index reading-flow data.
  wtf_size_t builder_child_index = kNotFound;

  // Cached by gap-decoration collection for spanners placed first in a lane.
  std::optional<bool> has_preceding_item_in_spanned_lanes;
};

// Item and placement data for a single grid lanes item. With dense packing,
// this also stores any items packed directly above it. Entries for the same
// spanner share `grid_lanes_placement_data`, while `is_item_start` and
// `items_densely_packed_above` remain lane-specific.
struct GridLanesItemData : public GarbageCollected<GridLanesItemData> {
  GridLanesItemData(GridItemData* item,
                    GridLanesItemPlacementData* grid_lanes_placement_data,
                    bool is_item_start = true)
      : item(item),
        grid_lanes_placement_data(grid_lanes_placement_data),
        is_item_start(is_item_start) {}

  const GridItemPlacementData& PlacementData() const {
    return grid_lanes_placement_data->placement_data;
  }

  std::optional<LayoutUnit> StretchSizeInStackingAxis() const {
    return grid_lanes_placement_data->stretch_size_in_stacking_axis;
  }

  LayoutUnit ForwardStackingStart() const {
    return grid_lanes_placement_data->forward_stacking_start;
  }

  LayoutUnit ForwardStackingEnd() const {
    return grid_lanes_placement_data->forward_stacking_end;
  }

  void AddDenselyPackedItem(GridLanesItemData* packed_item) {
    items_densely_packed_above.push_back(std::move(packed_item));
  }

  void Trace(Visitor* visitor) const {
    visitor->Trace(item);
    visitor->Trace(grid_lanes_placement_data);
    visitor->Trace(items_densely_packed_above);
  }

  Member<GridItemData> item;
  Member<GridLanesItemPlacementData> grid_lanes_placement_data;

  // Whether this entry represents the start of a grid item. This will always be
  // true for items that span one track, but for spanners, it will only be true
  // for the first track it occupies.
  bool is_item_start = true;

  // Items densely packed directly above this item in this lane.
  HeapVector<Member<GridLanesItemData>> items_densely_packed_above;
};

// Stores items placed in a single grid lane.
struct GridLaneData {
  DISALLOW_NEW();

  void AddItem(GridLanesItemData* item) {
    item_data.push_back(std::move(item));
  }

  void Trace(Visitor* visitor) const { visitor->Trace(item_data); }

  // Whether any unfinished item starts in this lane.
  // Non-start spanner entries are owned by their start lane and do not affect
  // this state.
  bool has_unfinished_items = false;
  // How far unstarted items (or row tracks) are pushed down by fragmentation.
  LayoutUnit item_offset_adjustment;
  // Cumulative row growth from fragmentation, persisted across fragments
  // without modifying shared track geometry.
  LayoutUnit row_block_size_adjustment;

  HeapVector<Member<GridLanesItemData>> item_data;
};

using GridLanesDataVector = HeapVector<GridLaneData, 1>;

// Returns the item at `index_path` in `lane_data`'s item tree. The first index
// selects an item from `GridLaneData::item_data`. Each subsequent index selects
// an item from the previously selected item's `items_densely_packed_above`.
// For example, {2, 1, 0} selects root item 2, then its packed child 1, then
// that child's packed child 0. An empty path represents no item.
GridLanesItemData* GridLanesItemDataFromPath(const GridLaneData& lane_data,
                                             const ItemIndexPath& index_path);

// Adds an item entry to every lane occupied by its span.
//
// For a densely packed item, `parent_item_index_path_per_lane` has one path per
// occupied lane. Each path identifies the item below the selected opening in
// that lane. An empty path means there is no item below in that lane, so the
// item is appended at the root. `parent_item_index_path_per_lane` will be
// completely empty for a non-densely-packed item.
void AddItemToGridLanesData(
    GridItemData& grid_lanes_item,
    GridLanesItemPlacementData* grid_lanes_placement_data,
    const Vector<ItemIndexPath>& parent_item_index_path_per_lane,
    GridTrackSizingDirection grid_axis_direction,
    GridLanesDataVector& out_grid_lanes);

// Returns the placement data at `item_index_path`. Returns null when
// `grid_lanes` is not provided.
GridLanesItemPlacementData* FindGridLanesItemPlacementData(
    const GridItemData& item,
    GridTrackSizingDirection grid_axis_direction,
    const ItemIndexPath& item_index_path,
    const GridLanesDataVector* grid_lanes);

// Applies an offset adjustment once to each shared item placement record.
void AdjustGridLanesItemPlacementOffsets(LayoutUnit offset_adjustment,
                                         bool is_block_direction,
                                         GridLanesDataVector& grid_lanes);

// Reverses the direct and packed item order within each lane.
void ReverseGridLanesItemOrder(GridLanesDataVector& grid_lanes);

}  // namespace blink

WTF_ALLOW_CLEAR_UNUSED_SLOTS_WITH_MEM_FUNCTIONS(blink::GridLaneData)

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_GRID_LANES_GRID_LANE_DATA_H_
