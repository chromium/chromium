// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/gap/multicol_gap_geometry.h"

#include "third_party/blink/renderer/core/layout/fragmentation_utils.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/multicol_break_token_data.h"
#include "third_party/blink/renderer/core/layout/physical_box_fragment.h"

namespace blink {

std::optional<wtf_size_t> MulticolGapGeometry::StitchedRowGapCount(
    const PhysicalBoxFragment& box_fragment) const {
  const auto fragments =
      To<LayoutBox>(box_fragment.GetLayoutObject())->PhysicalFragments();
  CHECK(!fragments.empty());
  const PhysicalBoxFragment& last_fragment = fragments.back();

  wtf_size_t total_row_gap_count = 0;
  if (const BlockBreakToken* previous_break_token =
          FindPreviousBreakToken(last_fragment)) {
    if (const auto* data = DynamicTo<MulticolBreakTokenData>(
            previous_break_token->TokenData())) {
      total_row_gap_count = data->GetFirstUnprocessedRowGapIndex();
    }
  }
  // The incoming break token counts only earlier row gaps, including
  // gaps suppressed at breaks. Add the last fragment's paintable row
  // gaps to complete the count.
  if (const GapGeometry* last_gap_geometry = last_fragment.GetGapGeometry()) {
    total_row_gap_count += last_gap_geometry->PaintableGapCount(kForRows);
  }
  return total_row_gap_count;
}

void MulticolGapGeometry::GenerateCrossIntersectionList(
    GridTrackSizingDirection direction,
    wtf_size_t gap_index,
    std::optional<wtf_size_t> cross_gap_owner_index,
    GapSegmentStateCursor& cursor,
    Vector<GapIntersection>& intersections) const {
  CHECK(!cross_gap_owner_index);
  CHECK_EQ(direction, kForColumns);

  // At most, any cross gap can intersect with all main gaps, plus the start and
  // end of the container.
  intersections.reserve(GetMainGaps().size() + 2);

  CHECK_LT(gap_index, GetCrossGaps().size());
  const CrossGap& cross_gap = GetCrossGaps()[gap_index];

  intersections.emplace_back(cross_gap.GetGapOffset().block_offset,
                             cursor.GetNextGapSegmentState());

  for (const auto& main_gap : GetMainGaps()) {
    intersections.emplace_back(main_gap.GetGapOffset(),
                               cursor.GetNextGapSegmentState());
  }

  intersections.emplace_back(GetContentBlockEnd(),
                             cursor.GetNextGapSegmentState());
}

}  // namespace blink
