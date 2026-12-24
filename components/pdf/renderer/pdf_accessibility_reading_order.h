// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Reading-order helpers for sorting images, placing unanchored images among
// page blocks, and reordering blocks into vertical bands for untagged PDFs.

#ifndef COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_READING_ORDER_H_
#define COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_READING_ORDER_H_

#include <cstddef>
#include <vector>

#include "base/containers/span.h"
#include "ui/accessibility/ax_node_id_forward.h"

namespace chrome_pdf {
struct AccessibilityImageInfo;
}  // namespace chrome_pdf

namespace gfx {
class RectF;
}  // namespace gfx

namespace ui {
struct AXNodeData;
}  // namespace ui

namespace pdf {

struct HeuristicPageProperties;

// Sorts `images` in reading order: anchor text run, top-to-bottom, and
// horizontally by page direction (right-to-left on RTL pages, left-to-right
// otherwise).
void SortImagesInReadingOrder(
    base::span<chrome_pdf::AccessibilityImageInfo> images,
    bool is_rtl_page);

// Returns the index in `blocks` before which `image` belongs (document coords).
// Margin images match only headers or footers on the same edge (falling back to
// the page start or end). Body images prefer horizontally overlapping
// non-header/footer blocks so column images stay in column; if none match, this
// falls back to all blocks and treats a same-row block to the left (or right
// when `page_properties.is_rtl` is true) as above.
size_t FindImageBlockInsertionIndex(
    const gfx::RectF& image,
    base::span<const ui::AXNodeData* const> blocks,
    const gfx::RectF& page_bounds,
    const HeuristicPageProperties& page_properties);

// Reorders `block_nodes` and the matching block entries in `page_child_ids`
// into top-to-bottom reading order. Every block must appear in
// `page_child_ids`, in the same relative order as in `block_nodes`. PDF content
// streams sometimes emit blocks in authoring/layer order (e.g. a footer emitted
// before body text, or a title emitted last). Sorting all blocks purely by `y`
// would scramble multi-column layouts where side-by-side column blocks have
// slightly different top `y` coordinates.
void SortBlockNodesByVerticalBands(std::vector<ui::AXNodeData*>& block_nodes,
                                   std::vector<ui::AXNodeID>& page_child_ids);

}  // namespace pdf

#endif  // COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_READING_ORDER_H_
