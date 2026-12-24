// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Implements image sorting, image block placement, and vertical-band block
// reordering for untagged PDF accessibility trees.

#include "components/pdf/renderer/pdf_accessibility_reading_order.h"

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "components/pdf/renderer/pdf_accessibility_layout_heuristics.h"
#include "components/pdf/renderer/pdf_accessibility_run_geometry.h"
#include "pdf/accessibility_structs.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/gfx/geometry/rect_f.h"

namespace pdf {

namespace {

bool IsHeaderOrFooterRole(ax::mojom::Role role) {
  return role == ax::mojom::Role::kSectionHeader ||
         role == ax::mojom::Role::kSectionFooter;
}

bool IsHigherInSameColumn(const gfx::RectF& candidate,
                          const gfx::RectF& current) {
  return candidate.y() < current.y() &&
         OverlapsHorizontally(candidate, current);
}

// Returns whether `block` is a non-empty non-header/footer block that overlaps
// `image` horizontally. Checking `!IsEmpty()` matches the loop in
// `FindImageBlockInsertionIndex()` so empty blocks do not prevent falling back
// to all blocks.
bool IsOverlappingBodyBlock(const ui::AXNodeData& block,
                            const gfx::RectF& image) {
  const gfx::RectF& bounds = block.relative_bounds.bounds;
  return !bounds.IsEmpty() && !IsHeaderOrFooterRole(block.role) &&
         OverlapsHorizontally(bounds, image);
}

// Returns whether `block` sits on the same row as `image` without horizontal
// overlap and precedes it in reading order (to the left on LTR pages, or to the
// right on RTL pages).
bool IsBeforeOnSameLine(const gfx::RectF& block,
                        const gfx::RectF& image,
                        bool is_rtl) {
  if (OverlapsHorizontally(block, image) ||
      !DoBoundsOverlapOnLine(block.y(), block.height(), image.y(),
                             image.height())) {
    return false;
  }
  return is_rtl ? block.right() > image.right() : block.x() < image.x();
}

// Returns whether the candidate block at `candidate_index` was emitted before a
// band block above it in the same column (overlapping it horizontally). Only
// then must the band end above the candidate so sorting can move it. Otherwise
// the candidate joins the band despite a vertical gap, so columns keep stream
// order however the stream orders them (e.g. a table emitted after the column
// beside it).
bool IsEmittedBeforeBlockAboveInColumn(
    base::span<const ui::AXNodeData* const> block_nodes,
    base::span<const size_t> band_indices_above,
    size_t candidate_index) {
  const gfx::RectF& candidate_bounds =
      block_nodes[candidate_index]->relative_bounds.bounds;
  return std::ranges::any_of(band_indices_above, [&](size_t band_index) {
    return band_index > candidate_index &&
           OverlapsHorizontally(block_nodes[band_index]->relative_bounds.bounds,
                                candidate_bounds);
  });
}

// Returns the position in `order` where the band starting at `band_start`
// should end before `candidate_pos`. `band_start`, `candidate_pos`, and `gaps`
// are positions in `order`, while elements of `order` are stream indices into
// `block_nodes`.
//
// Usually this returns `candidate_pos`, but if an earlier vertical gap in
// `gaps` separates a block emitted after the candidate from narrower blocks
// above the candidate, cuts at that earlier gap so those blocks stay with the
// candidate's section.
//
// For example, with stream indices 0 (LeftCol), 1 (Heading), 2 (WideBody), and
// 3 (RightCol):
//   [0: LeftCol]   [3: RightCol]   <- `above`
//   --- gap ---
//   [1: Heading]                   <- `between`
//   --- candidate_pos ---
//   [2: WideBody               ]   <- `candidate_index`
size_t FindBandCutIndex(base::span<const ui::AXNodeData* const> block_nodes,
                        base::span<const size_t> order,
                        size_t band_start,
                        size_t candidate_pos,
                        base::span<const size_t> gaps) {
  const size_t candidate_index = order[candidate_pos];
  const gfx::RectF& candidate_bounds =
      block_nodes[candidate_index]->relative_bounds.bounds;
  for (size_t gap : gaps) {
    base::span<const size_t> above =
        order.subspan(band_start, gap - band_start);
    base::span<const size_t> between = order.subspan(gap, candidate_pos - gap);
    // `SortBlockNodesByVerticalBands()` only keeps gaps with
    // `band_start < gap < candidate_pos`, so neither span is empty (required
    // by `std::ranges::max()` and `std::ranges::min()` below).
    CHECK(!above.empty());
    CHECK(!between.empty());
    // Cut at `gap` only when `between` sits in the candidate's column, was
    // emitted before the candidate, and would otherwise be reordered ahead of a
    // block above `gap`.
    if (std::ranges::max(between) < candidate_index &&
        std::ranges::max(above) > std::ranges::min(between) &&
        std::ranges::all_of(between, [&](size_t block_index) {
          return OverlapsHorizontally(
              block_nodes[block_index]->relative_bounds.bounds,
              candidate_bounds);
        })) {
      return gap;
    }
  }
  return candidate_pos;
}

}  // namespace

void SortImagesInReadingOrder(
    base::span<chrome_pdf::AccessibilityImageInfo> images,
    bool is_rtl_page) {
  std::ranges::stable_sort(images, {}, [is_rtl_page](const auto& img) {
    // Negate `right()` on RTL pages so larger right edges sort first.
    const float horizontal_key =
        is_rtl_page ? -img.bounds.right() : img.bounds.x();
    return std::tuple(img.text_run_index, img.bounds.y(), horizontal_key);
  });
}

// Because `blocks` is still in stream order (indices shown in brackets below),
// `below` only advances to a higher block in the same column, while `above`
// ignores a higher block emitted later in the same column:
//   [     Wide image     ]    `below` stays on 0 (not 1, another column),
//               [1: Right]    so the image precedes both offset columns.
//   [0: Left]
//
//   [2: Title]                `above` stays on 0 (2 is higher and later in the
//   [0: Left1]                same column), `below` is 1, so the image lands
//   [   Img  ]                between 0 and 1.
//   [1: Left2]
size_t FindImageBlockInsertionIndex(
    const gfx::RectF& image,
    base::span<const ui::AXNodeData* const> blocks,
    const gfx::RectF& page_bounds,
    const HeuristicPageProperties& page_properties) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  // Image bounds are in document coordinates; margin checks are page-relative.
  const gfx::RectF image_in_page = image - page_bounds.OffsetFromOrigin();
  std::optional<ax::mojom::Role> margin_role;
  if (IsInHeaderOrFooterMargin(image_in_page, page_properties)) {
    margin_role = image_in_page.bottom() <= page_properties.top_margin
                      ? ax::mojom::Role::kSectionHeader
                      : ax::mojom::Role::kSectionFooter;
  }

  // Restrict body images to their own column when at least one non-empty body
  // block overlaps horizontally; otherwise compare against all blocks.
  const bool column_only =
      !margin_role.has_value() &&
      std::ranges::any_of(blocks, [&image](const ui::AXNodeData* block) {
        return IsOverlappingBodyBlock(*block, image);
      });

  std::optional<size_t> below;
  std::optional<size_t> above;
  for (size_t i = 0; i < blocks.size(); ++i) {
    const ui::AXNodeData& block_node = *blocks[i];
    const gfx::RectF& block = block_node.relative_bounds.bounds;
    if (block.IsEmpty()) {
      continue;
    }
    if (margin_role.has_value()) {
      if (block_node.role != margin_role.value() ||
          IsSideMarginFooter(block_node, page_properties)) {
        continue;
      }
    } else if (column_only && !IsOverlappingBodyBlock(block_node, image)) {
      continue;
    }
    if (block.CenterPoint().y() >= image.y() &&
        !IsBeforeOnSameLine(block, image, page_properties.is_rtl)) {
      // Track the highest block below the image without jumping to another
      // column (e.g., an offset second column).
      if (!below.has_value() ||
          IsHigherInSameColumn(block,
                               blocks[below.value()]->relative_bounds.bounds)) {
        below = i;
      }
    } else if (!above.has_value() ||
               !IsHigherInSameColumn(
                   block, blocks[above.value()]->relative_bounds.bounds)) {
      // Track the latest block above the image, skipping a higher block emitted
      // later in the same column (e.g., a late title).
      above = i;
    }
  }

  if (!below.has_value() && !above.has_value()) {
    return margin_role == ax::mojom::Role::kSectionHeader ? 0u : blocks.size();
  }
  if (!above.has_value()) {
    return below.value();
  }
  if (!below.has_value()) {
    return above.value() + 1;
  }
  // `blocks` is still in stream order, so an out-of-order block (e.g., an
  // early footer) can leave `below` ahead of `above`.
  return std::max(below.value(), above.value() + 1);
}

// To avoid disrupting columns, blocks are grouped into horizontal bands:
//   1. Blocks whose vertical intervals [y, bottom] overlap share a band.
//   2. A block below a vertical gap also joins the band unless it was emitted
//      before a band block above it in the same column (see
//      `IsEmittedBeforeBlockAboveInColumn()` and `FindBandCutIndex()`). Gaps
//      between side-by-side columns can line up, and splitting there would
//      interleave the columns by `y`.
//   3. Bands are ordered top-to-bottom across the page.
//   4. Blocks within the same band (such as side-by-side columns) keep their
//      original stream order.
void SortBlockNodesByVerticalBands(std::vector<ui::AXNodeData*>& block_nodes,
                                   std::vector<ui::AXNodeID>& page_child_ids) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  const size_t num_blocks = block_nodes.size();
  if (num_blocks <= 1) {
    return;
  }

  // Sort a separate `order` vector of `block_nodes` indices (0 .. num_blocks -
  // 1) first: the indices record each block's original stream position (needed
  // to restore stream order within each band after sorting by `y`), while
  // keeping `block_nodes` in its original order to match block slots in
  // `page_child_ids` below.
  //
  // First, sort `order` by each block's top `y` coordinate so vertically
  // overlapping blocks become contiguous (stable, so blocks with equal `y` keep
  // stream order).
  std::vector<size_t> order(num_blocks);
  std::iota(order.begin(), order.end(), 0u);
  std::ranges::stable_sort(order, [&](size_t a, size_t b) {
    return block_nodes[a]->relative_bounds.bounds.y() <
           block_nodes[b]->relative_bounds.bounds.y();
  });

  // Sweep the `y`-sorted blocks top-to-bottom to partition `order` into
  // vertical bands [band_start, i). `band_bottom` tracks the maximum `bottom()`
  // of all blocks in the current band, and `gaps` records non-overlapping gap
  // positions inside it.
  size_t band_start = 0;
  float band_bottom = block_nodes[order[0]]->relative_bounds.bounds.bottom();
  std::vector<size_t> gaps;
  gaps.reserve(num_blocks);
  for (size_t i = 1; i < num_blocks; ++i) {
    const gfx::RectF& bounds = block_nodes[order[i]]->relative_bounds.bounds;
    // Whether this block's top edge is above the band's bottom edge, so its
    // vertical interval overlaps the current band.
    if (bounds.y() + kComparisonEpsilon < band_bottom) {
      band_bottom = std::max(band_bottom, bounds.bottom());
      continue;
    }

    if (!IsEmittedBeforeBlockAboveInColumn(
            block_nodes, base::span(order).subspan(band_start, i - band_start),
            order[i])) {
      gaps.push_back(i);
      band_bottom = std::max(band_bottom, bounds.bottom());
      continue;
    }

    // End the band [band_start, cut) and restore its stream order.
    const size_t cut =
        FindBandCutIndex(block_nodes, order, band_start, i, gaps);
    std::sort(order.begin() + band_start, order.begin() + cut);
    band_start = cut;
    // Block `i` sits below a vertical gap after `[cut, i)`, so its bottom is
    // the new band's bottom.
    band_bottom = bounds.bottom();
    std::erase_if(gaps, [&](size_t gap) { return gap <= band_start; });
    if (band_start < i) {
      gaps.push_back(i);
    }
  }
  // Restore original stream order for the final band.
  std::sort(order.begin() + band_start, order.end());

  // `page_child_ids` defines the child order of the page node in the AXTree and
  // may contain non-block nodes (e.g. OCR wrappers) interleaved with blocks.
  // Replace each block slot in `page_child_ids` with the corresponding block ID
  // from the new band-sorted `order`, leaving non-block IDs in place.
  size_t block_index = 0;
  for (ui::AXNodeID& child_id : page_child_ids) {
    if (block_index < num_blocks && child_id == block_nodes[block_index]->id) {
      child_id = block_nodes[order[block_index]]->id;
      ++block_index;
    }
  }
  CHECK_EQ(block_index, num_blocks);

  std::vector<ui::AXNodeData*> sorted_blocks(num_blocks);
  for (size_t i = 0; i < num_blocks; ++i) {
    sorted_blocks[i] = block_nodes[order[i]];
  }
  block_nodes = std::move(sorted_blocks);
}

}  // namespace pdf
