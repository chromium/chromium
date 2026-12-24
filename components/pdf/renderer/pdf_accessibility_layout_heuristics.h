// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Page-level layout metrics, text run context, and block classification helpers
// (headings, headers, footers, side margins, super/subscripts, and paragraph
// breaks) used when building heuristic accessibility trees for untagged PDFs.

#ifndef COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_LAYOUT_HEURISTICS_H_
#define COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_LAYOUT_HEURISTICS_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/raw_span.h"
#include "ui/accessibility/ax_enums.mojom-forward.h"

namespace chrome_pdf {
struct AccessibilityCharInfo;
struct AccessibilityFormGraphicInfo;
struct AccessibilityTextRunInfo;
struct AccessibilityTextStyleInfo;
}  // namespace chrome_pdf

namespace gfx {
class RectF;
}  // namespace gfx

namespace ui {
struct AXNodeData;
}  // namespace ui

namespace pdf {

enum class HeadingClassifier;

// The largest heading level used when the run is determined to be a heading due
// to a combination of its font size and other styling, instead of just size.
inline constexpr int kLargestStyledHeadingLevel = 3;

// Bundles raw page layout data (text runs, characters, start indices) used by
// the heuristic tree builder.
struct PageLayoutData {
  // All the accessibility text runs on the page.
  const base::raw_span<const chrome_pdf::AccessibilityTextRunInfo> text_runs;

  // All of the character info for the page.
  const base::raw_span<const chrome_pdf::AccessibilityCharInfo> chars;

  // The starting character index for each text run on the page.
  const base::raw_span<const uint32_t> text_run_start_indices;

  // Indices of the text runs in detected tables. See
  // `PageTables::table_text_run_indices`.
  const raw_ref<const base::flat_set<size_t>> table_text_run_indices;

  // See `PageTables::above_table_text_run_indices`.
  const raw_ref<const base::flat_set<size_t>> above_table_text_run_indices;

  // Indices of the text runs in the table cell currently being built, in
  // ascending order, or empty outside a table cell.
  base::raw_span<const size_t> active_cell_text_run_indices;
};

// Bundles a text run with its characters and the runs just before and after
// it. For a run in a table cell, those are the runs before and after it in the
// same cell.
struct TextRunContext {
  // The text run being evaluated.
  const raw_ref<const chrome_pdf::AccessibilityTextRunInfo> run;

  // The text run just before `run`, or nullptr if `run` is the first run on
  // the page or in its cell, or the run before it is on the other side of a
  // table boundary.
  raw_ptr<const chrome_pdf::AccessibilityTextRunInfo> previous_run = nullptr;

  // The text run just after `run`, or nullptr if `run` is the last run on the
  // page or in its cell, or the run after it is on the other side of a table
  // boundary.
  raw_ptr<const chrome_pdf::AccessibilityTextRunInfo> next_run = nullptr;

  // The characters belonging to `run`.
  base::raw_span<const chrome_pdf::AccessibilityCharInfo> chars;

  // The characters belonging to `next_run`, or empty if there is none.
  base::raw_span<const chrome_pdf::AccessibilityCharInfo> next_chars;

  // Whether `run` is just before a table and sits above it, such as the last
  // line of a table title. `next_run` is nullptr in this case.
  bool is_above_table = false;
};

// Computed page-specific metrics, styling properties, and classification
// thresholds used as decision factors by the heuristic tree builder.
//
// Every length, coordinate, and font size below uses the same units as
// `chrome_pdf::AccessibilityTextRunInfo::bounds`: page-relative pixels, with
// the origin at the top-left corner of the page and y increasing downward.
struct HeuristicPageProperties {
  // The line spacing threshold above which a paragraph break is identified.
  float paragraph_spacing_threshold = 0.0f;

  // The median font size on the page.
  float median_font_size = 0.0f;

  // The minimum font size threshold required for a run to be considered a
  // heading.
  float heading_font_size_threshold = 0.0f;

  // The height of the page.
  float page_height = 0.0f;

  // The vertical offset of the page in document coordinates.
  float page_offset_y = 0.0f;

  // The maximum width threshold for page numbers. Runs exceeding this width are
  // disqualified from being considered page numbers.
  float max_page_number_width = 0.0f;

  // The Y-coordinate threshold for the header margin (top margin). Runs ending
  // at or above this Y-coordinate are within the top margin.
  float top_margin = 0.0f;

  // The Y-coordinate threshold for page-number footers (bottom margin). Runs
  // starting at or below this Y-coordinate are within the page number bottom
  // margin.
  float bottom_page_number_margin = 0.0f;

  // The Y-coordinate threshold for non-page-number footers (bottom margin).
  // Runs starting at or below this Y-coordinate are within the non-page-number
  // bottom margin.
  float bottom_non_page_number_margin = 0.0f;

  // X-coordinate thresholds for the left and right side margins.
  float left_margin = 0.0f;
  float right_margin = 0.0f;

  // The dominant body text color on the page (in ARGB format), if multiple
  // colors exist.
  std::optional<uint32_t> body_text_color;

  // A mapping from a text run's font size to its heading level (ranges from 1
  // to 6).
  std::map<float, int> heading_font_size_mapping;

  // Whether the page's directional horizontal text is predominantly
  // right-to-left.
  bool is_rtl = false;
};

enum class HeaderFooterRole {
  kNone,
  kHeader,
  kFooter,
};

// How closely a text run resembles a page number.
enum class PageNumberKind {
  // Does not look like a page number.
  kNone,
  // Narrow text containing a digit, or starting or ending with a Roman
  // numeral, e.g. "Page 3 of 10" or "Page iv".
  kNarrowWithNumber,
  // Digits only or a Roman numeral, e.g. "42" or "iv".
  kPureNumber,
};

// Indices of the runs just before and after a text run, if any. For a run in a
// table cell, these can be non-sequential page indices rather than `index +- 1`
// because PDFs often emit table rows across columns.
struct NeighborRunIndices {
  std::optional<size_t> previous;
  std::optional<size_t> next;
};

// Returns whether `heading_level` is in bounds, i.e. whether it corresponds to
// one of <h1> through <h6>.
bool IsValidHeadingLevel(int heading_level);

template <typename T>
bool IsObjectWithRangeInTextRun(const std::vector<T>& objects,
                                uint32_t object_index,
                                size_t text_run_index) {
  return (object_index < objects.size() &&
          objects[object_index].text_range.index <= text_run_index);
}

size_t NormalizeTextRunIndex(uint32_t object_end_text_run_index,
                             size_t current_text_run_index);

bool ContainsAlphanumeric(std::string_view text);

HeuristicPageProperties ComputeHeuristicPageProperties(
    const std::vector<chrome_pdf::AccessibilityTextRunInfo>& text_runs,
    const std::vector<chrome_pdf::AccessibilityFormGraphicInfo>& graphics,
    const gfx::RectF& page_bounds);

// Returns the hierarchical heading level (1 to 6) for a given font size,
// based on the mapping of unique heading font sizes. Returns 0 if not a
// heading.
int GetHeadingLevelFromSize(
    const std::map<float, int>& heading_font_size_mapping,
    float font_size);

// Heading metrics for a block created as a heading.
struct HeadingMetricsData {
  raw_ref<const ui::AXNodeData> node;
  HeadingClassifier classifier;
  // The heading's font size divided by the page's median font size, if known.
  std::optional<float> size_ratio;
};

// Records heading metrics for the blocks in `headings` that are still headings
// once the page is built, since a heading can later become something else.
void RecordHeadingMetrics(base::span<const HeadingMetricsData> headings);

// Returns whether `bounds` is fully inside the top or bottom margin of the
// page. Like headers and footers, a page too short to have margins has none.
bool IsInHeaderOrFooterMargin(const gfx::RectF& bounds,
                              const HeuristicPageProperties& page_properties);

// Returns whether `block` is a side-margin footer sitting above the bottom
// margin. `block` bounds are in document coordinates.
bool IsSideMarginFooter(const ui::AXNodeData& block,
                        const HeuristicPageProperties& page_properties);

// Records the body-facing edge of each header (bottom) and footer (top) block
// as a percentage of the page height, matching the edges the margin checks
// use. Called once block roles are final, since later runs can promote or
// demote a block.
void RecordHeaderFooterLocationHistograms(
    base::span<const ui::AXNodeData* const> block_nodes,
    const HeuristicPageProperties& page_properties);

// Returns the text of `chars` as a UTF-8 string, with leading and trailing
// whitespace removed.
std::string GetTrimmedText(
    base::span<const chrome_pdf::AccessibilityCharInfo> chars);

// Returns the indices of the runs just before and after `text_run_index`.
NeighborRunIndices GetNeighborRunIndices(const PageLayoutData& layout,
                                         size_t text_run_index);

TextRunContext GetTextRunContext(const PageLayoutData& layout,
                                 size_t text_run_index);

// Returns whether `run_context.run` reads as a superscript or a subscript
// relative to the run beside it on the same visual line, or `kNone`. `chars`
// are the run's characters, which may exclude a list marker prefix that
// `run_context.chars` includes.
ax::mojom::TextPosition GetTextPosition(
    const TextRunContext& run_context,
    base::span<const chrome_pdf::AccessibilityCharInfo> chars);

// Returns the header or footer role that `run_context.run` qualifies for, or
// `kNone` otherwise. A run must sit inside the top or bottom margin band,
// contain at least one alphanumeric character, and be rendered smaller than the
// page's median font size, since running headers and copyright notices are
// often set smaller than body text. Page numbers are exempt from the font size
// rule and are allowed a taller bottom margin band, because they are commonly
// set at body text size and placed higher up the page. `run_context.next_run`,
// the run following `run_context.run` or null at the end of the page, tells
// whether other text shares the same visual line, which separates a page number
// from a footnote marker or a section number.
//
// `out_page_number_kind` receives how the run reads as a page number, so that
// callers can order this against heading classification without classifying the
// run's text a second time.
HeaderFooterRole GetHeaderFooterRole(
    const TextRunContext& run_context,
    const HeuristicPageProperties& page_properties,
    PageNumberKind* out_page_number_kind);

// Returns the AX role that corresponds to `role`, or `std::nullopt` for
// `kNone` so that callers can continue with heading classification.
std::optional<ax::mojom::Role> GetAXRoleForHeaderFooterRole(
    HeaderFooterRole role);

// Returns whether `run` is narrow and lies in the left or right side margin.
// Geometry only; callers exclude runs already classified as headers or footers.
bool IsInSideMargin(const chrome_pdf::AccessibilityTextRunInfo& run,
                    const HeuristicPageProperties& page_properties);

bool AreStylesAndFontsEquivalent(
    const chrome_pdf::AccessibilityTextStyleInfo& style1,
    const chrome_pdf::AccessibilityTextStyleInfo& style2);

HeadingClassifier GetHeadingClassifier(
    const TextRunContext& run_context,
    const HeuristicPageProperties& page_properties);

// Returns how `run_context` classifies as a heading: `kFontSize` if its font
// size exceeds the heading threshold, otherwise its styled classifier.
HeadingClassifier ClassifyHeading(
    const TextRunContext& run_context,
    const HeuristicPageProperties& page_properties);

// Re-evaluates the header or footer role of `block_node` for a later run on
// the same visual line, since the first run alone may not identify the line.
void UpdateHeaderFooterRoleForSameLineRun(
    const TextRunContext& run_context,
    const HeuristicPageProperties& page_properties,
    ui::AXNodeData* block_node);

// Returns whether to break the current block at the header, footer, or
// side-margin boundary between `current_run_context` and `next_run_context`, or
// `std::nullopt` when the transition says nothing about breaking. Demotes
// `block_node` back to a paragraph when a block already classified as a header
// or bottom footer turns out to be body content.
std::optional<bool> BreakAtHeaderFooterBoundary(
    const TextRunContext& current_run_context,
    const TextRunContext& next_run_context,
    const HeuristicPageProperties& page_properties,
    bool is_large_line_spacing_break,
    ui::AXNodeData* block_node);

// Returns `run_context.previous_run` if `run_context.run` is a small raised run
// on its line, e.g. a marker or accent emitted at the end of the line.
// Otherwise, returns `run_context.run`.
const chrome_pdf::AccessibilityTextRunInfo& GetRunSkippingSmallRaisedRun(
    const TextRunContext& run_context);

// Returns whether the gap between `run_context.run` and the run after it is
// large enough to break the paragraph.
//
// If `run_context.run` is a small raised run, the gap is measured from the run
// before it instead.
bool BreakParagraphByLineSpacing(const TextRunContext& run_context,
                                 float paragraph_spacing_threshold);

}  // namespace pdf

#endif  // COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_LAYOUT_HEURISTICS_H_
