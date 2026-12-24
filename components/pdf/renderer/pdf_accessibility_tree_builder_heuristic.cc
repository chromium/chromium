// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/pdf/renderer/pdf_accessibility_tree_builder_heuristic.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/extend.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/raw_span.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/timer/elapsed_timer.h"
#include "base/types/expected.h"
#include "base/types/optional_ref.h"
#include "components/pdf/renderer/pdf_accessibility_layout_heuristics.h"
#include "components/pdf/renderer/pdf_accessibility_list_detector.h"
#include "components/pdf/renderer/pdf_accessibility_metrics.h"
#include "components/pdf/renderer/pdf_accessibility_reading_order.h"
#include "components/pdf/renderer/pdf_accessibility_run_geometry.h"
#include "components/pdf/renderer/pdf_accessibility_table_detector.h"
#include "components/pdf/renderer/pdf_accessibility_text_utils.h"
#include "components/pdf/renderer/pdf_accessibility_tree_builder.h"
#include "pdf/accessibility_structs.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"

namespace pdf {

namespace {

// The default heading level used when the run is determined to be a heading.
constexpr int kDefaultHeadingLevel = 2;

// Maximum page area and height ratios for a form graphic or image to be treated
// as an embedded figure rather than a full-page background or sidebar template.
constexpr float kMaxGraphicPageAreaRatio = 0.8f;
constexpr float kMaxGraphicPageHeightRatio = 0.85f;

// Minimum width and height for an unlabeled image to be included in the
// accessibility tree. Smaller images are typically 1-pixel scanline slices or
// decorative spacer artifacts.
constexpr float kMinImageDimension = 5.0f;

// Images with an aspect ratio at least this large are thin strips, such as
// rules or dividers.
constexpr float kThinStripAspectRatio = 10.0f;

// Images whose longest side is under this many pixels are tiny icons, such as
// bullets or checkboxes.
constexpr float kTinyIconMaxDimension = 32.0f;

// Blocks that hold other blocks instead of text. Only covers the kinds this
// builder makes.
//
// Leftover annotations aren't added to these.
constexpr auto kContainerBlockRoles = std::to_array<ax::mojom::Role>({
    ax::mojom::Role::kFigure,
    ax::mojom::Role::kList,
    ax::mojom::Role::kTable,
});

// Roles of blocks that can become a table's caption.
constexpr auto kTableCaptionCandidateRoles = std::to_array<ax::mojom::Role>({
    ax::mojom::Role::kHeading,
    ax::mojom::Role::kParagraph,
});

template <typename T>
bool IsObjectInTextRun(base::span<const T> objects,
                       uint32_t object_index,
                       size_t text_run_index) {
  return (object_index < objects.size() &&
          objects[object_index].text_run_index <= text_run_index);
}

// Returns whether `bounds` covers enough of the page to be a full-page
// background or sidebar template rather than an embedded figure.
bool CoversMostOfPage(const gfx::RectF& bounds, const gfx::RectF& page_bounds) {
  return bounds.height() >= page_bounds.height() * kMaxGraphicPageHeightRatio ||
         bounds.size().GetArea() >=
             page_bounds.size().GetArea() * kMaxGraphicPageAreaRatio;
}

std::vector<chrome_pdf::AccessibilityFormGraphicInfo> FilterGraphics(
    const std::vector<chrome_pdf::AccessibilityFormGraphicInfo>& graphics,
    const gfx::RectF& page_bounds) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  std::vector<chrome_pdf::AccessibilityFormGraphicInfo> filtered_graphics;
  for (const auto& graphic : graphics) {
    if (!CoversMostOfPage(graphic.bounds, page_bounds)) {
      filtered_graphics.push_back(graphic);
    }
  }
  return filtered_graphics;
}

// Returns whether `bounds` is too small to be a real image, such as a
// scanline slice or a decorative spacer.
bool IsSubMinDimensionImage(const gfx::RectF& bounds) {
  return bounds.width() < kMinImageDimension ||
         bounds.height() < kMinImageDimension;
}

std::vector<chrome_pdf::AccessibilityImageInfo> FilterImages(
    const std::vector<chrome_pdf::AccessibilityImageInfo>& images) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  std::vector<chrome_pdf::AccessibilityImageInfo> filtered_images;
  for (const auto& image : images) {
    // Keep images that have explicit alt text or meet the minimum dimensions,
    // skipping sub-5px scanline slices and decorative spacer artifacts.
    if (!image.alt_text.empty() || !IsSubMinDimensionImage(image.bounds)) {
      filtered_images.push_back(image);
    }
  }
  return filtered_images;
}

// Returns whether `image_bounds` contains the center of a text run in
// `text_runs`. Checking the center skips captions that only touch the image's
// edge. Runs with empty bounds, such as whitespace, are skipped.
bool ImageOverlapsText(
    const gfx::RectF& image_bounds,
    base::span<const chrome_pdf::AccessibilityTextRunInfo> text_runs) {
  return std::ranges::any_of(
      text_runs, [&](const chrome_pdf::AccessibilityTextRunInfo& run) {
        return !run.bounds.IsEmpty() &&
               image_bounds.Contains(run.bounds.CenterPoint());
      });
}

// Returns the first trait of `image` that suggests it's not a normal figure,
// checking the strongest signs first: whole-page images, then text drawn on
// top, then shape, then position.
ImageClassification ClassifyImage(
    const chrome_pdf::AccessibilityImageInfo& image,
    base::span<const chrome_pdf::AccessibilityTextRunInfo> text_runs,
    const gfx::RectF& page_bounds,
    const HeuristicPageProperties& page_properties) {
  // Image bounds include the page's offset in the document, unlike text runs
  // and `page_properties` margins.
  const gfx::RectF bounds = image.bounds - page_bounds.OffsetFromOrigin();
  if (IsSubMinDimensionImage(bounds)) {
    CHECK(!image.alt_text.empty());
    return ImageClassification::kSmallWithAltText;
  }
  if (CoversMostOfPage(bounds, page_bounds)) {
    return ImageClassification::kFullPageBackground;
  }
  if (ImageOverlapsText(bounds, text_runs)) {
    return ImageClassification::kOverlapsText;
  }
  const float min_side = std::min(bounds.width(), bounds.height());
  const float max_side = std::max(bounds.width(), bounds.height());
  if (max_side >= min_side * kThinStripAspectRatio) {
    return ImageClassification::kThinStrip;
  }
  if (max_side < kTinyIconMaxDimension) {
    return ImageClassification::kTinyIcon;
  }
  if (IsInHeaderOrFooterMargin(bounds, page_properties)) {
    return ImageClassification::kInHeaderOrFooterMargin;
  }
  return ImageClassification::kNormalImage;
}

// Records image count and classification histograms for the images added to a
// non-OCR page's tree.
void RecordHeuristicImageMetrics(
    base::span<const chrome_pdf::AccessibilityImageInfo> images,
    base::span<const chrome_pdf::AccessibilityTextRunInfo> text_runs,
    const gfx::RectF& page_bounds,
    const HeuristicPageProperties& page_properties) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  base::UmaHistogramCounts100("Accessibility.PdfHeuristics.ImageCountPerPage",
                              images.size());
  for (const auto& image : images) {
    base::UmaHistogramEnumeration(
        "Accessibility.PdfHeuristics.ImageClassification",
        ClassifyImage(image, text_runs, page_bounds, page_properties));
  }
}

bool BreakParagraph(uint32_t text_run_index,
                    ui::AXNodeData* block_node,
                    HeadingClassifier heading_classifier,
                    const PageLayoutData& layout,
                    const HeuristicPageProperties& page_properties,
                    base::span<const ListLevel> list_levels,
                    std::optional<size_t>& last_recorded_lookahead_run_index) {
  const TextRunContext current_run_context =
      GetTextRunContext(layout, text_run_index);
  const chrome_pdf::AccessibilityTextRunInfo& current_run =
      *current_run_context.run;
  const TextRunContext next_run_context =
      GetTextRunContext(layout, text_run_index + 1);
  const chrome_pdf::AccessibilityTextRunInfo& next_run = *next_run_context.run;

  bool is_large_line_spacing_break = BreakParagraphByLineSpacing(
      current_run_context, page_properties.paragraph_spacing_threshold);

  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    if (block_node->role == ax::mojom::Role::kFigure) {
      return false;
    }

    // Header and footer boundaries take precedence over the rules below.
    std::optional<bool> header_footer_break = BreakAtHeaderFooterBoundary(
        current_run_context, next_run_context, page_properties,
        is_large_line_spacing_break, block_node);
    if (header_footer_break.has_value()) {
      return header_footer_break.value();
    }

    const ListMarkerContext list_marker_context = {
        .layout = raw_ref(layout),
        .page_properties = raw_ref(page_properties),
        .list_levels = list_levels};
    if (BreakAtListBoundary(list_marker_context, text_run_index + 1, block_node,
                            last_recorded_lookahead_run_index)) {
      return true;
    }
  }

  // Use line spacing to determine where to break body text.
  if (!features::IsPdfAccessibilityHeuristicEnhancementsEnabled() ||
      heading_classifier == HeadingClassifier::kNone) {
    return is_large_line_spacing_break;
  }

  // Always break headings at style changes.
  if (!AreStylesAndFontsEquivalent(current_run.style, next_run.style)) {
    return true;
  }

  // For font-size classified headings, break if the next run has a different
  // heading level.
  int current_level =
      block_node->GetIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel);
  if (heading_classifier == HeadingClassifier::kFontSize) {
    int next_level = GetHeadingLevelFromSize(
        page_properties.heading_font_size_mapping, next_run.style.font_size);
    return current_level != next_level;
  }

  // For styled headings (e.g. bold, uppercase, font name), break if the next
  // run has a different classifier.
  HeadingClassifier next_classifier =
      GetHeadingClassifier(next_run_context, page_properties);
  return heading_classifier != next_classifier;
}

// Returns whether the active table cell in `layout`, starting with plain text,
// has a paragraph gap or list marker before the end of the cell. Single-block
// plain cells stay unwrapped (`kCell -> kStaticText`), while multi-block cells
// wrap paragraphs in `kParagraph`.
bool CellHasMultipleBlocks(
    const PageLayoutData& layout,
    const HeuristicPageProperties& page_properties,
    std::optional<size_t>& last_recorded_lookahead_run_index) {
  const base::span<const size_t> cell_runs =
      layout.active_cell_text_run_indices;
  CHECK(!cell_runs.empty());
  const ListMarkerContext list_marker_context = {
      .layout = raw_ref(layout),
      .page_properties = raw_ref(page_properties),
      .list_levels = {}};
  for (size_t i = 0; i + 1 < cell_runs.size(); ++i) {
    const size_t run_index = cell_runs[i];
    const size_t next_run_index = cell_runs[i + 1];
    // Only line transitions can start a new paragraph.
    if (AreRunsOnSameLine(layout.text_runs[run_index],
                          layout.text_runs[next_run_index])) {
      continue;
    }
    // `GetTextRunContext()` uses `layout.active_cell_text_run_indices` to look
    // up the next run in the cell.
    if (BreakParagraphByLineSpacing(
            GetTextRunContext(layout, run_index),
            page_properties.paragraph_spacing_threshold) ||
        ClassifyListMarker(list_marker_context, next_run_index,
                           last_recorded_lookahead_run_index)
                .form != ListMarkerForm::kNone) {
      return true;
    }
  }
  return false;
}

// Returns whether a block inside a table cell should break between
// `current_run_index` and `next_run_index` (already known to be on different
// lines). Table cells skip page-level header/footer and heading rules.
bool BreakCellBlock(size_t current_run_index,
                    size_t next_run_index,
                    const ui::AXNodeData* block_node,
                    const ListMarkerContext& list_marker_context,
                    std::optional<size_t>& last_recorded_lookahead_run_index) {
  const PageLayoutData& layout = *list_marker_context.layout;
  if (BreakParagraphByLineSpacing(
          GetTextRunContext(layout, current_run_index),
          list_marker_context.page_properties->paragraph_spacing_threshold)) {
    return true;
  }
  return BreakAtListBoundary(list_marker_context, next_run_index, block_node,
                             last_recorded_lookahead_run_index);
}

// Returns whether `text_run` differs in style, language, or position from the
// in-progress static text node, which requires starting a new one so that text
// runs of different styles (e.g. bold vs regular, or superscript vs normal) or
// languages are not merged into a single static text node.
bool BreaksStaticTextNode(const StaticTextState& static_text_state,
                          const chrome_pdf::AccessibilityTextRunInfo& text_run,
                          ax::mojom::TextPosition text_position) {
  // Check for an active node first; when none is open, `language` is empty and
  // comparing it against a non-empty `text_run.language` would falsely report a
  // break on the opening run of a block.
  if (!static_text_state.node) {
    return false;
  }
  // Check `language` before `style` because `language` is tracked on all static
  // text nodes, including inside headings where `style` is left unset.
  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled() &&
      static_text_state.language != text_run.language) {
    return true;
  }
  // Guard the style and `text_position` checks below, which are only populated
  // for non-heading nodes when the flag is enabled.
  if (!static_text_state.style) {
    return false;
  }
  // `style` is only ever set when the flag is enabled.
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  return !PdfAccessibilityTreeBuilder::AreStylesEquivalent(
             *static_text_state.style, text_run.style) ||
         static_text_state.text_position != text_position;
}

void BuildStaticNode(StaticTextState* static_text_state) {
  // If a static text node is currently being built, finish it before
  // moving on to the next object.
  if (static_text_state->node) {
    static_text_state->node->AddStringAttribute(
        ax::mojom::StringAttribute::kName, static_text_state->text);
    static_text_state->text.clear();
  }
  static_text_state->node = nullptr;
  static_text_state->style.reset();
  static_text_state->text_position.reset();
  static_text_state->language.clear();
}

void ConnectPreviousAndNextOnLine(ui::AXNodeData* previous_on_line_node,
                                  ui::AXNodeData* next_on_line_node) {
  previous_on_line_node->AddIntAttribute(ax::mojom::IntAttribute::kNextOnLineId,
                                         next_on_line_node->id);
  next_on_line_node->AddIntAttribute(ax::mojom::IntAttribute::kPreviousOnLineId,
                                     previous_on_line_node->id);
}

// Creates a table, row, or cell node with `html_tag`. `bounds` are relative to
// the page, like text run bounds.
ui::AXNodeData* CreateTableStructureNode(PdfAccessibilityTreeBuilder& builder,
                                         ax::mojom::Role role,
                                         std::string_view html_tag,
                                         const gfx::RectF& bounds) {
  ui::AXNodeData* node =
      builder.CreateAndAppendNode(role, ax::mojom::Restriction::kReadOnly);
  node->AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag,
                           std::string(html_tag));
  node->relative_bounds.bounds =
      bounds + builder.page_node()->relative_bounds.bounds.OffsetFromOrigin();
  return node;
}

// Returns whether `above_bounds` sits above `below_bounds`, overlaps it
// horizontally, and has no text runs in the vertical gap between them across
// the horizontal span of `gap_x_bounds`.
bool IsAboveWithClearGap(
    const gfx::RectF& above_bounds,
    const gfx::RectF& below_bounds,
    const gfx::RectF& gap_x_bounds,
    base::span<const chrome_pdf::AccessibilityTextRunInfo> text_runs) {
  return above_bounds.bottom() <= below_bounds.y() + kComparisonEpsilon &&
         OverlapsHorizontally(above_bounds, below_bounds) &&
         !HasTextInGap(text_runs,
                       gfx::RectF(gap_x_bounds.x(), above_bounds.bottom(),
                                  gap_x_bounds.width(),
                                  below_bounds.y() - above_bounds.bottom()));
}

// Returns whether `bounds` is right under one of `tables` with no text in
// between. A label right under a table is more likely that table's caption.
// Tables in `captioned_tables` don't count.
bool IsBelowUncaptionedTable(
    const gfx::RectF& bounds,
    base::span<const HeuristicTable> tables,
    const base::flat_set<const HeuristicTable*>& captioned_tables,
    base::span<const chrome_pdf::AccessibilityTextRunInfo> text_runs) {
  for (const HeuristicTable& table : tables) {
    if (!captioned_tables.contains(&table) &&
        IsAboveWithClearGap(/*above_bounds=*/table.bounds,
                            /*below_bounds=*/bounds,
                            /*gap_x_bounds=*/table.bounds, text_runs)) {
      return true;
    }
  }
  return false;
}

// Returns whether `bounds` is right above one of `tables` other than `table`
// with no text in between, like a line holding the captions of 2 tables side by
// side.
bool IsAboveOtherTable(
    const gfx::RectF& bounds,
    const HeuristicTable& table,
    base::span<const HeuristicTable> tables,
    base::span<const chrome_pdf::AccessibilityTextRunInfo> text_runs) {
  for (const HeuristicTable& other_table : tables) {
    if (&other_table != &table &&
        IsAboveWithClearGap(/*above_bounds=*/bounds,
                            /*below_bounds=*/other_table.bounds,
                            /*gap_x_bounds=*/other_table.bounds, text_runs)) {
      return true;
    }
  }
  return false;
}

// Returns whether `block_before_table` (starting at
// `block_start_text_run_index` and ending just before `table`) becomes the
// table's caption, or the first check that rejects it. A caption starts with a
// word and a number, like "Table 1:", and sits right above the table with no
// text in between. A block that is also right above another of `tables`, or
// right under one that has no caption, is skipped, since it may belong to that
// table. Any word works as the label, since a list of words like "Table" would
// miss other languages, so a heading like "Chapter 3" right above a table also
// becomes its caption. The label is checked across the whole block, since it
// can be split into runs, like a bold "Table" followed by " 1:".
// TODO(crbug.com/574033561): Monitor how often headings that aren't captions
// are picked up, and narrow the label check if needed.
TableCaptionOutcome GetTableCaptionOutcome(
    const PageLayoutData& layout,
    const HeuristicTable& table,
    base::span<const HeuristicTable> tables,
    const base::flat_set<const HeuristicTable*>& captioned_tables,
    base::optional_ref<const ui::AXNodeData> block_before_table,
    size_t block_start_text_run_index) {
  const size_t anchor = table.anchor_text_run_index;
  if (!block_before_table.has_value() || anchor == 0 ||
      !layout.above_table_text_run_indices->contains(anchor - 1)) {
    return TableCaptionOutcome::kNoBlockAbove;
  }
  if (!std::ranges::contains(kTableCaptionCandidateRoles,
                             block_before_table->role)) {
    return TableCaptionOutcome::kNotCandidateRole;
  }
  const uint32_t block_chars_start =
      layout.text_run_start_indices[block_start_text_run_index];
  const uint32_t block_chars_end = layout.text_run_start_indices[anchor - 1] +
                                   layout.text_runs[anchor - 1].len;
  if (!StartsWithLabelAndNumber(layout.chars.subspan(
          block_chars_start, block_chars_end - block_chars_start))) {
    return TableCaptionOutcome::kNoLabelAndNumber;
  }
  // The block's bottom is its lowest run rather than its last one, since the
  // last run may be a footnote marker raised above the line.
  gfx::RectF block_bounds;
  for (const chrome_pdf::AccessibilityTextRunInfo& run :
       layout.text_runs.subspan(block_start_text_run_index,
                                anchor - block_start_text_run_index)) {
    block_bounds.Union(run.bounds);
  }
  if (!OverlapsHorizontally(block_bounds, table.bounds)) {
    return TableCaptionOutcome::kNoHorizontalOverlap;
  }
  // Text between the block and the table, such as a subheading that comes later
  // in text order, means the block isn't the caption.
  if (HasTextInGap(layout.text_runs,
                   gfx::RectF(table.bounds.x(), block_bounds.bottom(),
                              table.bounds.width(),
                              table.bounds.y() - block_bounds.bottom()))) {
    return TableCaptionOutcome::kHasTextInGap;
  }
  if (IsBelowUncaptionedTable(block_bounds, tables, captioned_tables,
                              layout.text_runs)) {
    return TableCaptionOutcome::kBelowUncaptionedTable;
  }
  if (IsAboveOtherTable(block_bounds, table, tables, layout.text_runs)) {
    return TableCaptionOutcome::kAboveOtherTable;
  }
  if (block_before_table->role == ax::mojom::Role::kHeading) {
    return TableCaptionOutcome::kFromHeading;
  }
  CHECK_EQ(block_before_table->role, ax::mojom::Role::kParagraph);
  return TableCaptionOutcome::kFromParagraph;
}

// Turns `block_node` into the caption of `table_node`. `table_node` must have
// been created before `block_node`, since `ui::AXTree` requires parents to come
// before their children.
void MakeTableCaption(ui::AXNodeData& block_node, ui::AXNodeData& table_node) {
  block_node.role = ax::mojom::Role::kCaption;
  block_node.RemoveIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel);
  block_node.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag,
                                "caption");
  table_node.child_ids.insert(table_node.child_ids.begin(), block_node.id);
  table_node.relative_bounds.bounds.Union(block_node.relative_bounds.bounds);
}

// Adds the indices of the text runs in `range` to `indices`. Ignores runs at or
// past `text_run_count`.
void AppendTextRunRange(const chrome_pdf::AccessibilityTextRunRangeInfo& range,
                        size_t text_run_count,
                        std::vector<size_t>& indices) {
  const size_t end = std::min(range.index + range.count, text_run_count);
  for (size_t i = range.index; i < end; ++i) {
    indices.push_back(i);
  }
}

// Returns the indices of the text runs covered by a link, highlight, or
// graphic.
base::flat_set<size_t> GetAnnotatedRunIndices(
    size_t text_run_count,
    base::span<const chrome_pdf::AccessibilityLinkInfo> links,
    base::span<const chrome_pdf::AccessibilityHighlightInfo> highlights,
    base::span<const chrome_pdf::AccessibilityFormGraphicInfo> graphics) {
  std::vector<size_t> indices;
  for (const auto& link : links) {
    AppendTextRunRange(link.text_range, text_run_count, indices);
  }
  for (const auto& highlight : highlights) {
    AppendTextRunRange(highlight.text_range, text_run_count, indices);
  }
  for (const auto& graphic : graphics) {
    AppendTextRunRange(graphic.text_range, text_run_count, indices);
  }
  return base::flat_set<size_t>(std::move(indices));
}

// Records the size of `table` and how full its cells are.
//
// A very long cell suggests a paragraph next to the table was pulled into it.
void RecordTableShapeMetrics(
    const HeuristicTable& table,
    base::span<const chrome_pdf::AccessibilityTextRunInfo> text_runs) {
  base::UmaHistogramCounts100("Accessibility.PdfHeuristics.TableRowCount",
                              table.rows.size());
  base::UmaHistogramCounts100("Accessibility.PdfHeuristics.TableColumnCount",
                              table.rows[0].cells.size());

  size_t cell_count = 0;
  size_t populated_cell_count = 0;
  size_t max_cell_length = 0;
  for (const HeuristicTableRow& row : table.rows) {
    cell_count += row.cells.size();
    for (const HeuristicTableCell& cell : row.cells) {
      if (cell.text_run_indices.empty()) {
        continue;
      }
      ++populated_cell_count;
      size_t cell_length = 0;
      for (size_t run_index : cell.text_run_indices) {
        cell_length += text_runs[run_index].len;
      }
      max_cell_length = std::max(max_cell_length, cell_length);
    }
  }
  base::UmaHistogramPercentage(
      "Accessibility.PdfHeuristics.TablePopulatedCellPercentage",
      base::ClampRound(100.0 * populated_cell_count / cell_count));
  base::UmaHistogramCounts1000("Accessibility.PdfHeuristics.TableMaxCellLength",
                               max_cell_length);
}

void RecordTableDetectionLimitExceeded(TableDetectionLimitExceeded limit) {
  base::UmaHistogramEnumeration(
      "Accessibility.PdfHeuristics.TableDetectionLimitExceeded", limit);
}

// Detects grid tables on the page and collects the text runs in them and the
// runs just above them. Skips tables with a run covered by a link, highlight,
// or graphic. Returns no tables when heuristic enhancements are disabled or the
// page has no text. Records table metrics.
PageTables ComputePageTables(
    const PdfAccessibilityTreeBuilder& builder,
    const std::vector<chrome_pdf::AccessibilityFormGraphicInfo>& graphics) {
  PageTables result;
  // Skip pages with no text, such as scanned pages without OCR, so they don't
  // crowd the 0 bucket of Accessibility.PdfHeuristics.TableCountPerPage.
  if (!features::IsPdfAccessibilityHeuristicEnhancementsEnabled() ||
      builder.text_runs().empty()) {
    return result;
  }
  base::expected<std::vector<HeuristicTable>, TableDetectionLimitExceeded>
      tables;
  {
    // Only time table detection work in this block, not metric recording.
    const base::ElapsedTimer timer;
    // Leave runs covered by annotations in normal flow so their nodes stay
    // intact.
    //
    // TODO(crbug.com/574033561): Support tables with links, highlights, and
    // form graphics by building those nodes inside table cells.
    const base::flat_set<size_t> annotated_run_indices =
        GetAnnotatedRunIndices(builder.text_runs().size(), builder.links(),
                               builder.highlights(), graphics);
    tables = DetectGridTables(builder.text_runs(), builder.ruling_lines(),
                              annotated_run_indices);
    base::UmaHistogramMicrosecondsTimes(
        "Accessibility.PdfHeuristics.TableDetectionTime",
        builder.table_preprocessing_time() + timer.Elapsed());
  }
  if (builder.segment_limits_exceeded().per_path) {
    RecordTableDetectionLimitExceeded(
        TableDetectionLimitExceeded::kMaxSegmentsPerPath);
  }
  if (builder.segment_limits_exceeded().per_page) {
    RecordTableDetectionLimitExceeded(
        TableDetectionLimitExceeded::kMaxSegmentsPerPage);
  }
  if (tables.has_value()) {
    result.tables = std::move(*tables);
  } else {
    RecordTableDetectionLimitExceeded(tables.error());
  }
  base::UmaHistogramCounts100("Accessibility.PdfHeuristics.TableCountPerPage",
                              result.tables.size());
  if (result.tables.empty()) {
    return result;
  }
  // `BuildPageTree()` adds each table at its anchor, so anchors must be unique
  // and ascending.
  CHECK(std::ranges::adjacent_find(result.tables, std::ranges::greater_equal(),
                                   &HeuristicTable::anchor_text_run_index) ==
        result.tables.end());
  std::vector<size_t> table_text_run_indices;
  for (const HeuristicTable& table : result.tables) {
    RecordTableShapeMetrics(table, builder.text_runs());
    base::Extend(table_text_run_indices, GetTableTextRunIndices(table));
  }
  result.table_text_run_indices =
      base::flat_set<size_t>(std::move(table_text_run_indices));
  result.above_table_text_run_indices = GetAboveTableTextRunIndices(
      result.tables, result.table_text_run_indices, builder.text_runs());
  return result;
}

void PromoteNodeToHeading(ui::AXNodeData* block_node, int heading_level) {
  CHECK(IsValidHeadingLevel(heading_level));
  block_node->role = ax::mojom::Role::kHeading;
  block_node->AddIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel,
                              heading_level);
  block_node->AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag,
                                 "h" + base::NumberToString(heading_level));
}

}  // namespace

// This class is used as part of our heuristic to determine which text runs live
// on the same "line".  As we process runs, we keep a weighted average of the
// top and bottom coordinates of the line, and if a new run falls within that
// range (within a threshold) it is considered part of the line.
class PdfAccessibilityTreeBuilderHeuristic::LineHelper {
 public:
  explicit LineHelper(
      const std::vector<chrome_pdf::AccessibilityTextRunInfo>& text_runs)
      : text_runs_(text_runs) {
    StartNewLine(0);
  }

  LineHelper(const LineHelper&) = delete;
  LineHelper& operator=(const LineHelper&) = delete;

  void StartNewLine(size_t current_index) {
    DCHECK(current_index == 0 || current_index < text_runs_->size());
    start_index_ = current_index;
    accumulated_weight_top_ = 0.0f;
    accumulated_weight_bottom_ = 0.0f;
    accumulated_width_ = 0.0f;
  }

  void ProcessNextRun(size_t run_index) {
    DCHECK_LT(run_index, text_runs_->size());
    RemoveOldRunsUpTo(run_index);
    AddRun((*text_runs_)[run_index].bounds);
  }

  bool IsRunOnSameLine(size_t run_index) const {
    DCHECK_LT(run_index, text_runs_->size());

    // Calculate new top/bottom bounds for our line.
    if (accumulated_width_ == 0.0f) {
      return false;
    }

    float line_top = accumulated_weight_top_ / accumulated_width_;
    float line_bottom = accumulated_weight_bottom_ / accumulated_width_;
    float line_height = line_bottom - line_top;

    // Look at the next run, and determine how much it overlaps the line.
    const auto& run_bounds = (*text_runs_)[run_index].bounds;
    return DoBoundsOverlapOnLine(line_top, line_height, run_bounds.y(),
                                 run_bounds.height()) ||
           (run_index > 0 && IsSmallRaisedRun((*text_runs_)[run_index],
                                              (*text_runs_)[run_index - 1]));
  }

  // Returns whether the run at `run_index` is on the current line and
  // continues in reading order from the preceding run.
  bool ContinuesLineInReadingOrder(size_t run_index) const {
    if (!IsRunOnSameLine(run_index)) {
      return false;
    }

    if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
      CHECK_GT(run_index, 0u);
      const auto& run = (*text_runs_)[run_index];
      const auto& prev_run = (*text_runs_)[run_index - 1];

      // Reject backward-X jumps between left-to-right runs on the same
      // horizontal band (e.g. across columns or from later authoring layers)
      // from continuing the line.
      if (IsLeftToRightRun(prev_run) && IsLeftToRightRun(run) &&
          run.bounds.right() <= prev_run.bounds.x() + kComparisonEpsilon) {
        return false;
      }
    }

    return true;
  }

 private:
  void AddRun(const gfx::RectF& run_bounds) {
    float run_width = std::abs(run_bounds.width());
    accumulated_width_ += run_width;
    accumulated_weight_top_ += run_bounds.y() * run_width;
    accumulated_weight_bottom_ +=
        (run_bounds.y() + run_bounds.height()) * run_width;
  }

  void RemoveRun(const gfx::RectF& run_bounds) {
    float run_width = std::abs(run_bounds.width());
    accumulated_width_ -= run_width;
    accumulated_weight_top_ -= run_bounds.y() * run_width;
    accumulated_weight_bottom_ -=
        (run_bounds.y() + run_bounds.height()) * run_width;
  }

  void RemoveOldRunsUpTo(size_t stop_index) {
    // Remove older runs from the weighted average if we've exceeded the
    // threshold distance from them. We remove them to prevent e.g. drop-caps
    // from unduly influencing future lines.
    constexpr float kBoxRemoveWidthThreshold = 3.0f;
    while (start_index_ < stop_index &&
           accumulated_width_ > (*text_runs_)[start_index_].bounds.width() *
                                    kBoxRemoveWidthThreshold) {
      const auto& old_bounds = (*text_runs_)[start_index_].bounds;
      RemoveRun(old_bounds);
      start_index_++;
    }
  }

  const raw_ref<const std::vector<chrome_pdf::AccessibilityTextRunInfo>>
      text_runs_;
  size_t start_index_;
  float accumulated_weight_top_;
  float accumulated_weight_bottom_;
  float accumulated_width_;
};

struct PdfAccessibilityTreeBuilderHeuristic::BlockLevelNodeResult {
  raw_ptr<ui::AXNodeData> node = nullptr;
  HeadingClassifier heading_classifier = HeadingClassifier::kNone;
  // Not `kNone` only when `node` is a new `kListItem`.
  ListMarkerKind list_marker_kind;
};

StaticTextState::StaticTextState() = default;
StaticTextState::~StaticTextState() = default;

PdfAccessibilityTreeBuilderHeuristic::PdfAccessibilityTreeBuilderHeuristic(
    PdfAccessibilityTreeBuilder& builder)
    : builder_(builder),
      filtered_graphics_(
          features::IsPdfAccessibilityHeuristicEnhancementsEnabled()
              ? FilterGraphics(builder.graphics(),
                               builder.page_node()->relative_bounds.bounds)
              : std::vector<chrome_pdf::AccessibilityFormGraphicInfo>()),
      page_tables_(ComputePageTables(builder, filtered_graphics_)),
      page_layout_{
          .text_runs = builder.text_runs(),
          .chars = builder.chars(),
          .text_run_start_indices = builder.text_run_start_indices(),
          .table_text_run_indices =
              raw_ref(page_tables_.table_text_run_indices),
          .above_table_text_run_indices =
              raw_ref(page_tables_.above_table_text_run_indices),
      } {}

PdfAccessibilityTreeBuilderHeuristic::~PdfAccessibilityTreeBuilderHeuristic() =
    default;

void PdfAccessibilityTreeBuilderHeuristic::BuildPageTree() {
  std::vector<HeadingMetricsData> heading_metrics_data;
  absl::Cleanup run_on_exit = [&heading_metrics_data] {
    RecordHeadingMetrics(heading_metrics_data);
  };

  const gfx::RectF& page_bounds = builder_->page_node()->relative_bounds.bounds;
  const HeuristicPageProperties page_properties =
      ComputeHeuristicPageProperties(builder_->text_runs(), filtered_graphics_,
                                     page_bounds);

  std::vector<chrome_pdf::AccessibilityImageInfo> filtered_images;
  base::span<const chrome_pdf::AccessibilityImageInfo> images =
      builder_->images();
  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    filtered_images = FilterImages(builder_->images());
    SortImagesInReadingOrder(filtered_images, page_properties.is_rtl);
    images = filtered_images;
  }

  ui::AXNodeData* block_node = nullptr;
  // The index of the text run that `block_node` starts with.
  size_t block_start_text_run_index = 0;
  // Blocks that are direct children of the page node, with each `kList` in
  // place of its `kListItem` blocks.
  std::vector<ui::AXNodeData*> block_nodes;
  ui::AXNodeData* previous_on_line_node = nullptr;
  StaticTextState static_text_state;
  HeadingClassifier current_heading_classifier = HeadingClassifier::kNone;
  // Whether the current block opened with a superscript footnote marker. Set
  // when the block is created, so it is never stale.
  bool block_starts_with_superscript_marker = false;
  uint32_t current_graphic_index = 0;
  LineHelper line_helper(builder_->text_runs());
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  bool ocr_block = false;
  bool has_ocr_text = false;
#endif
  // Index into `page_tables_.tables` of the next table to add.
  size_t next_table_index = 0;
  // Tables in `page_tables_.tables` given a caption.
  base::flat_set<const HeuristicTable*> captioned_tables;
  // Build the tables before the blocks around them, so that a block can later
  // be moved into a table. `ui::AXTree` requires parents to come before their
  // children.
  std::vector<ui::AXNodeData*> table_nodes;
  table_nodes.reserve(page_tables_.tables.size());
  for (const HeuristicTable& table : page_tables_.tables) {
    table_nodes.push_back(BuildTableNode(table, page_properties));
  }

  for (size_t text_run_index = 0; text_run_index < builder_->text_runs().size();
       ++text_run_index) {
    // Check for a table run first. A table run's text goes in its table cell,
    // so the paragraph code below is skipped.
    if (page_layout_.table_text_run_indices->contains(text_run_index)) {
      BuildStaticNode(&static_text_state);
      // The block that ends just before a table may be its caption.
      ui::AXNodeData* block_before_table = block_node;
      block_node = nullptr;
      previous_on_line_node = nullptr;
      current_heading_classifier = HeadingClassifier::kNone;
      if (!list_levels_.empty()) {
        AddLastItemCharCount(
            list_levels_.back(),
            page_layout_.text_run_start_indices[text_run_index]);
        PopListLevels(list_levels_, /*levels_to_keep=*/0,
                      ListEndReason::kTable);
      }
      // Add each table at its first text run.
      if (next_table_index < page_tables_.tables.size() &&
          page_tables_.tables[next_table_index].anchor_text_run_index ==
              text_run_index) {
        const HeuristicTable& table = page_tables_.tables[next_table_index];
        ui::AXNodeData* table_node = table_nodes[next_table_index++];
        std::vector<ui::AXNodeID>& page_child_ids =
            builder_->page_node()->child_ids;
        const TableCaptionOutcome caption_outcome = GetTableCaptionOutcome(
            page_layout_, table, page_tables_.tables, captioned_tables,
            block_before_table, block_start_text_run_index);
        base::UmaHistogramEnumeration(
            "Accessibility.PdfHeuristics.TableCaptionOutcome", caption_outcome);
        if (caption_outcome == TableCaptionOutcome::kFromParagraph ||
            caption_outcome == TableCaptionOutcome::kFromHeading) {
          // Paragraphs and headings are added to both lists when created.
          CHECK_EQ(block_nodes.back(), block_before_table);
          CHECK_EQ(page_child_ids.back(), block_before_table->id);
          page_child_ids.pop_back();
          block_nodes.pop_back();
          MakeTableCaption(*block_before_table, *table_node);
          captioned_tables.insert(&table);
        }
        page_child_ids.push_back(table_node->id);
        block_nodes.push_back(table_node);
      }
      continue;
    }

    const TextRunContext run_context =
        GetTextRunContext(page_layout_, text_run_index);
    const chrome_pdf::AccessibilityTextRunInfo& text_run = *run_context.run;

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
    // OCR text should be marked by nodes before and after it.
    bool ocr_block_start = text_run.is_searchified && !ocr_block;
    bool ocr_block_end = !text_run.is_searchified && ocr_block;
    if (ocr_block_start || ocr_block_end) {
      // If already inside a block, end it.
      // PDF searchifier only processes pages that have no text, hence OCR text
      // is never added in the middle of a paragraph.
      if (block_node) {
        BuildStaticNode(&static_text_state);
        block_node = nullptr;
      }
      CHECK(ocr_block_start || text_run_index);
      gfx::PointF position = ocr_block_start
                                 ? text_run.bounds.origin()
                                 : (builder_->text_runs())[text_run_index - 1]
                                       .bounds.bottom_right();
      builder_->page_node()->child_ids.push_back(
          builder_->CreateOcrWrapperNode(position, ocr_block_start)->id);
      ocr_block = ocr_block_start;
      has_ocr_text = true;
    }
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

    // Close any open non-figure block when entering a graphic so the graphic
    // starts its own `kFigure` block even if `BreakParagraph()` didn't split
    // before this run.
    const chrome_pdf::AccessibilityFormGraphicInfo* current_graphic = nullptr;
    if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled() &&
        IsObjectWithRangeInTextRun(filtered_graphics_, current_graphic_index,
                                   text_run_index)) {
      current_graphic = &filtered_graphics_[current_graphic_index];
      if (block_node && block_node->role != ax::mojom::Role::kFigure) {
        BuildStaticNode(&static_text_state);
        block_node = nullptr;
        current_heading_classifier = HeadingClassifier::kNone;
        previous_on_line_node = nullptr;
      }
    }

    ListMarkerKind list_marker_kind;
    // If we don't have a block level node, create one.
    if (!block_node) {
      consumed_list_marker_.reset();
      BlockLevelNodeResult result = CreateBlockLevelNode(
          text_run_index, page_properties, current_graphic);
      block_node = result.node;
      block_start_text_run_index = text_run_index;
      current_heading_classifier = result.heading_classifier;
      list_marker_kind = result.list_marker_kind;
      block_starts_with_superscript_marker =
          GetTextPosition(run_context, run_context.chars) ==
          ax::mojom::TextPosition::kSuperscript;
      // `CreateBlockLevelNode()` already attaches `kListItem` blocks to the
      // enclosing `kList` (which is itself attached to `page_node()`).
      if (list_marker_kind.form == ListMarkerForm::kNone) {
        builder_->page_node()->child_ids.push_back(block_node->id);
        block_nodes.push_back(block_node);
      } else {
        // `CreateBlockLevelNode()` populates `list_levels_` for list items.
        CHECK(!list_levels_.empty());
        if (block_nodes.empty() ||
            block_nodes.back() != list_levels_.front().list) {
          // First item of a new list.
          block_nodes.push_back(list_levels_.front().list);
        }
      }

      if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled() &&
          current_heading_classifier != HeadingClassifier::kNone) {
        std::optional<float> size_ratio;
        if (page_properties.median_font_size > 0) {
          size_ratio =
              text_run.style.font_size / page_properties.median_font_size;
        }
        heading_metrics_data.push_back(
            {.node = raw_ref(*block_node),
             .classifier = current_heading_classifier,
             .size_ratio = size_ratio});
      }
    }

    if (list_marker_kind.form != ListMarkerForm::kNone) {
      AddListMarkerForRun(text_run_index, list_marker_kind, block_node);
      list_levels_.back().last_item_start_char_index =
          page_layout_.text_run_start_indices[text_run_index] +
          consumed_list_marker_->chars_to_skip;
      // Standalone runs consist solely of the marker, so proceed to the next
      // run. Combined runs fall through to process the remaining item text.
      if (list_marker_kind.form == ListMarkerForm::kStandalone) {
        continue;
      }
    }

    bool add_text_run = true;
    if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
      // Add every link, image, and highlight that starts at or before this run,
      // without moving `text_run_index` backward.
      size_t next_text_run_index = text_run_index;
      while (true) {
        if (IsObjectWithRangeInTextRun(builder_->links(), current_link_index_,
                                       text_run_index)) {
          BuildStaticNode(&static_text_state);
          if (AddLinkToParaNode(builder_->links()[current_link_index_++],
                                block_node, &previous_on_line_node,
                                &line_helper, &next_text_run_index)) {
            add_text_run = false;
            text_run_index = next_text_run_index - 1;
          }
        } else if (IsObjectInTextRun(images, current_image_index_,
                                     text_run_index)) {
          BuildStaticNode(&static_text_state);
          AddImageToParaNode(images[current_image_index_++], block_node,
                             &text_run_index);
        } else if (IsObjectWithRangeInTextRun(builder_->highlights(),
                                              current_highlight_index_,
                                              text_run_index)) {
          BuildStaticNode(&static_text_state);
          if (AddHighlightToParaNodeWithEnhancements(
                  builder_->highlights()[current_highlight_index_++],
                  block_node, &previous_on_line_node, &line_helper,
                  &next_text_run_index)) {
            add_text_run = false;
            text_run_index = next_text_run_index - 1;
          }
        } else {
          break;
        }
      }
    }

    // Handles one object per pass. For images and zero-length links, the
    // helper steps `text_run_index` back, so `continue` revisits this run.
    //
    // When `kPdfAccessibilityHeuristicEnhancements` is enabled, the loop above
    // already added every object at or before this run, so only the last
    // branch can run.
    //
    // If the `text_run_index` is less than or equal to the link's
    // `text_run_index`, then push the link node in the block.
    if (IsObjectWithRangeInTextRun(builder_->links(), current_link_index_,
                                   text_run_index)) {
      BuildStaticNode(&static_text_state);
      if (!AddLinkToParaNode((builder_->links())[current_link_index_++],
                             block_node, &previous_on_line_node, &line_helper,
                             &text_run_index)) {
        continue;
      }
    } else if (IsObjectInTextRun(images, current_image_index_,
                                 text_run_index)) {
      BuildStaticNode(&static_text_state);
      AddImageToParaNode(images[current_image_index_++], block_node,
                         &text_run_index);
      continue;
    } else if (IsObjectWithRangeInTextRun(builder_->highlights(),
                                          current_highlight_index_,
                                          text_run_index)) {
      BuildStaticNode(&static_text_state);
      AddHighlightToParaNode(
          (builder_->highlights())[current_highlight_index_++], block_node,
          &previous_on_line_node, &line_helper, &text_run_index);
    } else if (add_text_run) {
      // A style, language, or text position change starts a new static text
      // node, which ends any heading the current block was classified as.
      if (BreaksStaticTextNode(
              static_text_state, text_run,
              GetTextPosition(run_context, run_context.chars))) {
        current_heading_classifier = HeadingClassifier::kNone;
      }
      ui::AXNodeData* inline_text_box_node =
          AddTextRunToNode(text_run_index, block_node, &static_text_state);

      if (previous_on_line_node) {
        ConnectPreviousAndNextOnLine(previous_on_line_node,
                                     inline_text_box_node);
        // The re-check resolves lines whose opening run was ambiguous. A line
        // opening with a footnote marker is already known to be footnote
        // content, so later runs must not promote it to a header or footer.
        if (!block_starts_with_superscript_marker) {
          UpdateHeaderFooterRoleForSameLineRun(run_context, page_properties,
                                               block_node);
        }
      } else {
        line_helper.StartNewLine(text_run_index);
      }
      line_helper.ProcessNextRun(text_run_index);

      // Accumulate bounds last so the role update above measures the block
      // without this run. Otherwise a right-aligned page number would stretch
      // the block's bounding box across the gap, making a short footer look
      // too wide to promote.
      block_node->relative_bounds.bounds.Union(
          inline_text_box_node->relative_bounds.bounds);
      static_text_state.node->relative_bounds.bounds.Union(
          inline_text_box_node->relative_bounds.bounds);

      if (text_run_index < builder_->text_runs().size() - 1) {
        if (line_helper.ContinuesLineInReadingOrder(text_run_index + 1)) {
          // The next run continues on the same line in reading order.
          previous_on_line_node = inline_text_box_node;
        } else {
          // The next run is on a new line or out of reading order.
          previous_on_line_node = nullptr;
        }
      }
    }

    if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
      UnionListLevelBounds(list_levels_, block_node);
    }

    // A figure block stays open across its entire graphic text range and closes
    // once the last run in the graphic is reached.
    if (block_node->role == ax::mojom::Role::kFigure) {
      const auto& range = filtered_graphics_[current_graphic_index].text_range;
      if (text_run_index + 1 >= range.index + range.count) {
        BuildStaticNode(&static_text_state);
        block_node = nullptr;
        previous_on_line_node = nullptr;
        ++current_graphic_index;
        continue;
      }
    }

    if (text_run_index == builder_->text_runs().size() - 1) {
      BuildStaticNode(&static_text_state);
      break;
    }

    // A following table run closes the block itself.
    if (!previous_on_line_node &&
        !page_layout_.table_text_run_indices->contains(text_run_index + 1)) {
      if (BreakParagraph(text_run_index, block_node, current_heading_classifier,
                         page_layout_, page_properties, list_levels_,
                         last_recorded_lookahead_run_index_)) {
        BuildStaticNode(&static_text_state);
        block_node = nullptr;
        current_heading_classifier = HeadingClassifier::kNone;
      }
    }
  }

  if (!list_levels_.empty()) {
    AddLastItemCharCount(list_levels_.back(), page_layout_.chars.size());
    PopListLevels(list_levels_, /*levels_to_keep=*/0, ListEndReason::kPageEnd);
  }

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  // Add the wrapper node if still in OCR block and text runs finish.
  if (ocr_block) {
    builder_->page_node()->child_ids.push_back(
        builder_
            ->CreateOcrWrapperNode(
                builder_->text_runs().back().bounds.bottom_right(),
                /*start=*/false)
            ->id);
  }
#endif

  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
    // Pages OCR'd by Chrome don't add their images to the tree.
    const bool include_images = !has_ocr_text;
#else
    constexpr bool include_images = true;
#endif
    if (include_images) {
      InsertUnanchoredImageParagraphs(filtered_images, page_properties,
                                      block_nodes);
    }
    // Reorder blocks by vertical bands to restore top-to-bottom reading order
    // for pages emitted in authoring/layer order. Band sorting assumes
    // left-to-right columns, so skip pages with any right-to-left text.
    if (std::ranges::none_of(builder_->text_runs(), IsRightToLeftRun)) {
      SortBlockNodesByVerticalBands(block_nodes,
                                    builder_->page_node()->child_ids);
      // Remaining annotations go in a new paragraph rather than a trailing
      // figure, list, or table.
      block_node = !block_nodes.empty() &&
                           !std::ranges::contains(kContainerBlockRoles,
                                                  block_nodes.back()->role)
                       ? block_nodes.back()
                       : nullptr;
    }
    RecordHeaderFooterLocationHistograms(block_nodes, page_properties);
    if (include_images) {
      RecordHeuristicImageMetrics(images, builder_->text_runs(), page_bounds,
                                  page_properties);
    }
  }

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  AddRemainingAnnotations(images, block_node, has_ocr_text);
#else
  AddRemainingAnnotations(images, block_node);
#endif
}

ui::AXNodeData* PdfAccessibilityTreeBuilderHeuristic::CreateLineBreakingNode(
    ax::mojom::Role role,
    const std::string& language) {
  ui::AXNodeData* node =
      builder_->CreateAndAppendNode(role, ax::mojom::Restriction::kReadOnly);
  node->AddBoolAttribute(ax::mojom::BoolAttribute::kIsLineBreakingObject, true);
  current_block_node_ = node;
  current_block_static_text_nodes_.clear();
  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled() &&
      !language.empty()) {
    node->AddStringAttribute(ax::mojom::StringAttribute::kLanguage, language);
  }
  return node;
}

PdfAccessibilityTreeBuilderHeuristic::BlockLevelNodeResult
PdfAccessibilityTreeBuilderHeuristic::CreateBlockLevelNode(
    size_t text_run_index,
    const HeuristicPageProperties& page_properties,
    const chrome_pdf::AccessibilityFormGraphicInfo* graphic) {
  BlockLevelNodeResult result;

  // Take `list_levels_` so every return (e.g. figure, side margin, tagged PDF)
  // ends the list unless the list branch below hands it to
  // `CreateListItemNode()`. `levels` stays empty when the flag is off.
  std::vector<ListLevel> levels;
  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    std::swap(levels, list_levels_);
    if (!levels.empty()) {
      AddLastItemCharCount(levels.back(),
                           page_layout_.text_run_start_indices[text_run_index]);
    }
  }
  // Set on each path that returns with an open list.
  std::optional<ListEndReason> end_reason;
  absl::Cleanup end_lists = [&levels, &end_reason] {
    if (!levels.empty()) {
      CHECK(end_reason.has_value());
      PopListLevels(levels, /*levels_to_keep=*/0, *end_reason);
    }
  };

  const TextRunContext run_context =
      GetTextRunContext(page_layout_, text_run_index);
  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled() && graphic) {
    end_reason = ListEndReason::kGraphic;
    result.node = CreateLineBreakingNode(ax::mojom::Role::kFigure,
                                         run_context.run->language);
    result.node->relative_bounds.bounds = graphic->bounds;
    return result;
  }

  if (!builder_->mark_headings_using_heuristic()) {
    result.node = CreateLineBreakingNode(ax::mojom::Role::kParagraph,
                                         run_context.run->language);
    return result;
  }

  // Resolving the header and footer role up front also reports whether the run
  // reads as a page number, which decides the ordering below.
  std::optional<ax::mojom::Role> header_footer_ax_role;
  PageNumberKind page_number_kind = PageNumberKind::kNone;
  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    header_footer_ax_role = GetAXRoleForHeaderFooterRole(
        GetHeaderFooterRole(run_context, page_properties, &page_number_kind));

    // A standalone or combined marker starts a new `kListItem`. Append it to
    // the list that the previous block belonged to, open a nested list, or
    // start a new list if there is none. The marker run itself becomes the
    // item's `kListMarker` in `BuildPageTree()`.
    if (!header_footer_ax_role.has_value()) {
      const ListMarkerContext list_marker_context = {
          .layout = raw_ref(page_layout_),
          .page_properties = raw_ref(page_properties),
          .list_levels = levels};
      result.list_marker_kind =
          ClassifyListMarker(list_marker_context, text_run_index,
                             last_recorded_lookahead_run_index_);
    }
    if (result.list_marker_kind.form != ListMarkerForm::kNone) {
      result.node =
          CreateListItemNode(run_context, result.list_marker_kind,
                             std::exchange(levels, {}), builder_->page_node());
      return result;
    }

    // Check the side margin only after header, footer, and list marker
    // classification, so corner headers and hanging list markers keep their
    // roles.
    if (!header_footer_ax_role.has_value() &&
        IsInSideMargin(*run_context.run, page_properties)) {
      end_reason = ListEndReason::kHeaderFooter;
      result.node = CreateLineBreakingNode(ax::mojom::Role::kSectionFooter,
                                           run_context.run->language);
      return result;
    }
  }

  ui::AXNodeData* block_node = CreateLineBreakingNode(
      ax::mojom::Role::kParagraph, run_context.run->language);

  // A bare number in a margin is normally a page number, so skip heading
  // classification to keep a bold or prominent page number from being promoted
  // to a heading.
  bool is_page_number_in_margin =
      page_number_kind == PageNumberKind::kPureNumber &&
      header_footer_ax_role.has_value();

  if (!is_page_number_in_margin) {
    const HeadingClassifier classifier =
        ClassifyHeading(run_context, page_properties);
    if (classifier != HeadingClassifier::kNone) {
      end_reason = ListEndReason::kHeading;
      int heading_level = classifier == HeadingClassifier::kFontSize
                              ? kDefaultHeadingLevel
                              : kLargestStyledHeadingLevel;
      if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
        int heuristic_heading_level =
            GetHeadingLevelFromSize(page_properties.heading_font_size_mapping,
                                    run_context.run->style.font_size);
        if (IsValidHeadingLevel(heuristic_heading_level)) {
          heading_level = heuristic_heading_level;
        }
      }
      PromoteNodeToHeading(block_node, heading_level);
      result.node = block_node;
      result.heading_classifier = classifier;
      return result;
    }
  }

  if (!levels.empty()) {
    end_reason = header_footer_ax_role.has_value()
                     ? ListEndReason::kHeaderFooter
                     : GetNonMarkerListEndReason(run_context, levels.back());
  }

  // Reached by page numbers that skipped heading classification and by runs it
  // declined. Real headings in the margins (e.g. section headings at the top of
  // a page or paper titles) have returned above as headings, leaving only
  // non-heading margin text to become a header or footer.
  if (header_footer_ax_role.has_value()) {
    // Only ever set above when the flag is enabled.
    CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
    block_node->role = header_footer_ax_role.value();
  }
  result.node = block_node;
  return result;
}

ui::AXNodeData* PdfAccessibilityTreeBuilderHeuristic::CreateListItemNode(
    const TextRunContext& run_context,
    const ListMarkerKind& marker_kind,
    std::vector<ListLevel> levels,
    ui::AXNodeData* container_node) {
  const float marker_x = run_context.run->bounds.x();
  const float max_nest = GetMaxListNestingIndent(run_context, marker_kind.form);
  const std::optional<OrderedMarker>& ordered_marker =
      marker_kind.ordered_marker;
  const ListPlacement placement =
      GetListPlacement(levels, marker_x, max_nest, ordered_marker);
  const char* list_tag = ordered_marker.has_value() ? "ol" : "ul";

  switch (placement.kind) {
    case ListPlacementKind::kNewList: {
      PopListLevels(levels, /*levels_to_keep=*/0,
                    ListEndReason::kNewListMarker);
      RecordListStartReason(marker_kind);
      // Start a new top-level list if no list is currently open, or if the
      // marker is indented far to the right (e.g. crossing into a new column).
      ui::AXNodeData* list =
          CreateLineBreakingNode(ax::mojom::Role::kList, /*language=*/"");
      list->AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, list_tag);
      container_node->child_ids.push_back(list->id);
      levels = {{.list = list,
                 .marker_x = marker_x,
                 .last_ordered_marker = ordered_marker}};
      break;
    }
    case ListPlacementKind::kNested: {
      RecordListStartReason(marker_kind);
      // Deeper indent: start a nested list inside the previous list item,
      // matching Blink's <ul><li>...<ul>...</ul></li></ul> structure.
      // A sublist of the other kind at this depth replaces the current one.
      PopListLevels(levels, placement.level_index + 1,
                    ListEndReason::kNewListMarker);
      CHECK(levels.back().last_item);
      ui::AXNodeData* nested_list =
          CreateLineBreakingNode(ax::mojom::Role::kList, /*language=*/"");
      nested_list->AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag,
                                      list_tag);
      levels.back().last_item->child_ids.push_back(nested_list->id);
      levels.push_back({.list = nested_list,
                        .marker_x = marker_x,
                        .last_ordered_marker = ordered_marker});
      levels.front().max_nesting_depth =
          std::max(levels.front().max_nesting_depth, levels.size());
      break;
    }
    case ListPlacementKind::kExistingLevel:
      // Same indent, or an outdent: pop closed nested levels back to the
      // matching ancestor list. If the marker is still to the left of the
      // outermost level, keep the outermost list to tolerate slight indentation
      // variations, and update its marker position so wrapped lines and
      // sublists are measured against it.
      PopListLevels(levels, placement.level_index + 1,
                    ListEndReason::kShallowerMarker);
      levels.back().marker_x = std::min(levels.back().marker_x, marker_x);
      levels.back().last_ordered_marker = ordered_marker;
      break;
  }

  // Append the new item to the active list level and record it for nesting.
  ui::AXNodeData* block_node = CreateLineBreakingNode(
      ax::mojom::Role::kListItem, run_context.run->language);
  block_node->AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, "li");
  levels.back().list->child_ids.push_back(block_node->id);
  levels.back().last_item = block_node;
  list_levels_ = std::move(levels);
  return block_node;
}

void PdfAccessibilityTreeBuilderHeuristic::AddListMarkerForRun(
    size_t text_run_index,
    const ListMarkerKind& marker_kind,
    ui::AXNodeData* item_node) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  CHECK(!list_levels_.empty());
  const TextRunContext run_context =
      GetTextRunContext(page_layout_, text_run_index);
  gfx::RectF marker_bounds = run_context.run->bounds;
  float item_text_x;
  if (marker_kind.form == ListMarkerForm::kCombined) {
    const ListMarkerPrefix prefix = GetListMarkerPrefix(run_context.chars);
    const float prefix_width =
        GetCharsWidth(run_context.chars.first(prefix.char_count));
    consumed_list_marker_ =
        ConsumedListMarker{.run_index = text_run_index,
                           .chars_to_skip = prefix.char_count,
                           .prefix_width = prefix_width};
    marker_bounds.set_width(prefix.marker_width);
    item_text_x = run_context.run->bounds.x() + prefix_width;
  } else {
    CHECK_EQ(marker_kind.form, ListMarkerForm::kStandalone);
    // Standalone markers are only classified when item text follows in
    // `next_run`.
    CHECK(run_context.next_run);
    consumed_list_marker_ = ConsumedListMarker{
        .run_index = text_run_index, .chars_to_skip = run_context.run->len};
    item_text_x = run_context.next_run->bounds.x();
  }
  list_levels_.back().item_text_x = item_text_x;

  ui::AXNodeData* marker = builder_->CreateAndAppendNode(
      ax::mojom::Role::kListMarker, ax::mojom::Restriction::kReadOnly);
  marker->AddStringAttribute(ax::mojom::StringAttribute::kName,
                             GetListMarkerName(run_context, marker_kind));
  marker->AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag, "::marker");
  // Text run bounds are relative to the page, so offset them by the page node
  // bounds, matching inline text boxes.
  marker->relative_bounds.bounds =
      marker_bounds +
      builder_->page_node()->relative_bounds.bounds.OffsetFromOrigin();
  item_node->child_ids.push_back(marker->id);
  item_node->relative_bounds.bounds.Union(marker->relative_bounds.bounds);
  list_levels_.back().list->relative_bounds.bounds.Union(
      marker->relative_bounds.bounds);
}

ui::AXNodeData* PdfAccessibilityTreeBuilderHeuristic::AddTextRunToNode(
    size_t text_run_index,
    ui::AXNodeData* parent_node,
    StaticTextState* static_text_state) {
  chrome_pdf::AccessibilityTextRunInfo text_run =
      builder_->text_runs()[text_run_index];
  chrome_pdf::PageCharacterIndex page_char_index = {
      builder_->page_index(),
      builder_->text_run_start_indices()[text_run_index]};

  // The list item's `kListMarker` node already has the marker text, so trim it
  // off the item's opening run.
  if (consumed_list_marker_.has_value() &&
      consumed_list_marker_->run_index == text_run_index) {
    CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
    const size_t chars_to_skip = consumed_list_marker_->chars_to_skip;
    CHECK_LT(chars_to_skip, text_run.len);
    TrimTextRunPrefix(chars_to_skip, consumed_list_marker_->prefix_width,
                      text_run);
    page_char_index.char_index += chars_to_skip;
  }

  base::span<const chrome_pdf::AccessibilityCharInfo> char_span =
      base::span(builder_->chars())
          .subspan(page_char_index.char_index, text_run.len);
  const TextRunContext run_context =
      GetTextRunContext(page_layout_, text_run_index);
  ax::mojom::TextPosition text_position =
      GetTextPosition(run_context, char_span);

  // If the current block was given the opening run's language and a later run
  // in the block has a different language, move the language attribute from the
  // block node onto its individual static text children.
  ax::mojom::StringAttribute lang_attr = ax::mojom::StringAttribute::kLanguage;
  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled() &&
      current_block_node_ &&
      current_block_node_->HasStringAttribute(lang_attr)) {
    std::string block_language =
        current_block_node_->GetStringAttribute(lang_attr);
    if (text_run.language != block_language) {
      for (ui::AXNodeData* node : current_block_static_text_nodes_) {
        node->AddStringAttribute(lang_attr, block_language);
      }
      current_block_static_text_nodes_.clear();
      current_block_node_->RemoveStringAttribute(lang_attr);
    }
  }

  if (BreaksStaticTextNode(*static_text_state, text_run, text_position)) {
    BuildStaticNode(static_text_state);
  }

  // This node is for the text inside the parent node, it includes the text of
  // all of the text runs.
  if (!static_text_state->node) {
    // No need to add text styling to the node if it's a heading because the
    // heading has its own styling.
    if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled() &&
        parent_node->role != ax::mojom::Role::kHeading) {
      static_text_state->node = builder_->CreateStaticTextNodeWithStyle(
          page_char_index, text_run.style);
      static_text_state->style = text_run.style;
      static_text_state->text_position = text_position;
      if (text_position != ax::mojom::TextPosition::kNone) {
        static_text_state->node->AddIntAttribute(
            ax::mojom::IntAttribute::kTextPosition,
            static_cast<int32_t>(text_position));
      }
    } else {
      static_text_state->node = builder_->CreateStaticTextNode(page_char_index);
    }
    static_text_state->language = text_run.language;
    if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
      if (current_block_node_ && current_block_node_->HasStringAttribute(
                                     ax::mojom::StringAttribute::kLanguage)) {
        current_block_static_text_nodes_.push_back(static_text_state->node);
      } else if (!text_run.language.empty()) {
        static_text_state->node->AddStringAttribute(
            ax::mojom::StringAttribute::kLanguage, text_run.language);
      }
    }
    parent_node->child_ids.push_back(static_text_state->node->id);
  }

  // Add this text run to the current static text node.
  ui::AXNodeData* inline_text_box_node =
      builder_->CreateInlineTextBoxNode(text_run, page_char_index);
  static_text_state->node->child_ids.push_back(inline_text_box_node->id);

  static_text_state->text += inline_text_box_node->GetStringAttribute(
      ax::mojom::StringAttribute::kName);
  return inline_text_box_node;
}

void PdfAccessibilityTreeBuilderHeuristic::AddTextToAXNode(
    size_t start_text_run_index,
    uint32_t end_text_run_index,
    ui::AXNodeData* ax_node,
    ui::AXNodeData** previous_on_line_node,
    LineHelper* line_helper) {
  StaticTextState static_text_state;
  // Accumulate the text of the node.
  std::string ax_name;

  for (size_t text_run_index = start_text_run_index;
       text_run_index <= end_text_run_index; ++text_run_index) {
    // A standalone list marker run is already in the item's `kListMarker`
    // node, so skip it. `AddTextRunToNode()` trims a combined run's marker.
    if (consumed_list_marker_.has_value() &&
        consumed_list_marker_->run_index == text_run_index &&
        consumed_list_marker_->chars_to_skip >=
            builder_->text_runs()[text_run_index].len) {
      continue;
    }
    ui::AXNodeData* inline_text_box_node =
        AddTextRunToNode(text_run_index, ax_node, &static_text_state);

    static_text_state.node->relative_bounds.bounds.Union(
        inline_text_box_node->relative_bounds.bounds);
    ax_name += inline_text_box_node->GetStringAttribute(
        ax::mojom::StringAttribute::kName);

    if (*previous_on_line_node) {
      ConnectPreviousAndNextOnLine(*previous_on_line_node,
                                   inline_text_box_node);
    } else {
      line_helper->StartNewLine(text_run_index);
    }
    line_helper->ProcessNextRun(text_run_index);

    if (text_run_index < builder_->text_runs().size() - 1) {
      if (line_helper->ContinuesLineInReadingOrder(text_run_index + 1)) {
        // The next run continues on the same line in reading order.
        *previous_on_line_node = inline_text_box_node;
      } else {
        // The next run is on a new line or out of reading order.
        *previous_on_line_node = nullptr;
      }
    }
  }

  BuildStaticNode(&static_text_state);
  ax_node->AddStringAttribute(ax::mojom::StringAttribute::kName, ax_name);
}

void PdfAccessibilityTreeBuilderHeuristic::AddTextToObjectNode(
    size_t object_text_run_index,
    uint32_t object_text_run_count,
    ui::AXNodeData* object_node,
    ui::AXNodeData* para_node,
    ui::AXNodeData** previous_on_line_node,
    LineHelper* line_helper,
    size_t* text_run_index) {
  // Annotation objects can overlap in PDF. There can be two overlapping
  // scenarios: Partial overlap and Complete overlap.
  // Partial overlap
  //
  // Link A starts      Link B starts     Link A ends            Link B ends
  //      |a1                |b1               |a2                    |b2
  // -----------------------------------------------------------------------
  //                                    Text
  //
  // Complete overlap
  // Link A starts      Link B starts     Link B ends            Link A ends
  //      |a1                |b1               |b2                    |a2
  // -----------------------------------------------------------------------
  //                                    Text
  //
  // For overlapping annotations, both annotations would store the full
  // text data and nothing will get truncated. For partial overlap, link `A`
  // would contain text between a1 and a2 while link `B` would contain text
  // between b1 and b2. For complete overlap as well, link `A` would contain
  // text between a1 and a2 and link `B` would contain text between b1 and
  // b2. The links would appear in the tree in the order of which they are
  // present. In the tree for both overlapping scenarios, link `A` would
  // appear first in the tree and link `B` after it.

  // If `object_text_run_count` > 0, then the object is part of the page text.
  // Make the text runs contained by the object children of the object node.
  size_t end_text_run_index = object_text_run_index + object_text_run_count;
  uint32_t object_end_text_run_index =
      std::min(end_text_run_index, builder_->text_runs().size()) - 1;
  AddTextToAXNode(object_text_run_index, object_end_text_run_index, object_node,
                  previous_on_line_node, line_helper);

  para_node->relative_bounds.bounds.Union(object_node->relative_bounds.bounds);

  *text_run_index =
      NormalizeTextRunIndex(object_end_text_run_index, *text_run_index);
}

bool PdfAccessibilityTreeBuilderHeuristic::AddTextToObjectNodeWithEnhancements(
    size_t object_text_run_index,
    uint32_t object_text_run_count,
    ui::AXNodeData* object_node,
    ui::AXNodeData* para_node,
    ui::AXNodeData** previous_on_line_node,
    LineHelper* line_helper,
    size_t* text_run_index) {
  CHECK_LE(object_text_run_index, *text_run_index);
  if (object_text_run_count == 0) {
    return false;
  }

  const size_t object_end_text_run_index =
      std::min(object_text_run_index + object_text_run_count,
               builder_->text_runs().size()) -
      1;
  if (object_end_text_run_index < *text_run_index) {
    // The loop already passed this object's runs, e.g. an inner overlapping
    // object or one on a standalone marker run. Use a separate `LineHelper` to
    // keep the outer block's line links unchanged.
    ui::AXNodeData* inner_previous_on_line_node = nullptr;
    LineHelper inner_line_helper(builder_->text_runs());
    AddTextToAXNode(object_text_run_index, object_end_text_run_index,
                    object_node, &inner_previous_on_line_node,
                    &inner_line_helper);
    para_node->relative_bounds.bounds.Union(
        object_node->relative_bounds.bounds);
    return false;
  }

  if (object_text_run_index < *text_run_index) {
    // Partial overlap with runs already added: clear line state so the
    // previous object does not link backward to `object_text_run_index`.
    *previous_on_line_node = nullptr;
  }
  AddTextToAXNode(object_text_run_index, object_end_text_run_index, object_node,
                  previous_on_line_node, line_helper);
  para_node->relative_bounds.bounds.Union(object_node->relative_bounds.bounds);
  *text_run_index = object_end_text_run_index + 1;
  return true;
}

bool PdfAccessibilityTreeBuilderHeuristic::AddLinkToParaNode(
    const chrome_pdf::AccessibilityLinkInfo& link,
    ui::AXNodeData* para_node,
    ui::AXNodeData** previous_on_line_node,
    LineHelper* line_helper,
    size_t* text_run_index) {
  ui::AXNodeData* link_node = builder_->CreateLinkNode(link);
  para_node->child_ids.push_back(link_node->id);

  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    return AddTextToObjectNodeWithEnhancements(
        link.text_range.index, link.text_range.count, link_node, para_node,
        previous_on_line_node, line_helper, text_run_index);
  }

  // If `link.text_range.count` == 0, then the link is not part of the page
  // text. Push it ahead of the current text run.
  if (link.text_range.count == 0) {
    --(*text_run_index);
    return false;
  }

  // Make the text runs contained by the link children of
  // the link node.
  AddTextToObjectNode(link.text_range.index, link.text_range.count, link_node,
                      para_node, previous_on_line_node, line_helper,
                      text_run_index);
  return true;
}

void PdfAccessibilityTreeBuilderHeuristic::AddImageToParaNode(
    const chrome_pdf::AccessibilityImageInfo& image,
    ui::AXNodeData* para_node,
    size_t* text_run_index) {
  // If the `text_run_index` is less than or equal to the image's text run
  // index, then push the image ahead of the current text run.
  ui::AXNodeData* image_node = builder_->CreateImageNode(image);
  para_node->child_ids.push_back(image_node->id);
  if (!features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    --(*text_run_index);
  }
}

void PdfAccessibilityTreeBuilderHeuristic::AddHighlightToParaNode(
    const chrome_pdf::AccessibilityHighlightInfo& highlight,
    ui::AXNodeData* para_node,
    ui::AXNodeData** previous_on_line_node,
    LineHelper* line_helper,
    size_t* text_run_index) {
  ui::AXNodeData* highlight_node = builder_->CreateHighlightNode(highlight);
  para_node->child_ids.push_back(highlight_node->id);

  // Make the text runs contained by the highlight children of
  // the highlight node.
  AddTextToObjectNode(highlight.text_range.index, highlight.text_range.count,
                      highlight_node, para_node, previous_on_line_node,
                      line_helper, text_run_index);

  if (!highlight.note_text.empty()) {
    ui::AXNodeData* popup_note_node = builder_->CreatePopupNoteNode(highlight);
    highlight_node->child_ids.push_back(popup_note_node->id);
  }
}

bool PdfAccessibilityTreeBuilderHeuristic::
    AddHighlightToParaNodeWithEnhancements(
        const chrome_pdf::AccessibilityHighlightInfo& highlight,
        ui::AXNodeData* para_node,
        ui::AXNodeData** previous_on_line_node,
        LineHelper* line_helper,
        size_t* text_run_index) {
  ui::AXNodeData* highlight_node = builder_->CreateHighlightNode(highlight);
  para_node->child_ids.push_back(highlight_node->id);

  const bool added_runs = AddTextToObjectNodeWithEnhancements(
      highlight.text_range.index, highlight.text_range.count, highlight_node,
      para_node, previous_on_line_node, line_helper, text_run_index);

  if (!highlight.note_text.empty()) {
    ui::AXNodeData* popup_note_node = builder_->CreatePopupNoteNode(highlight);
    highlight_node->child_ids.push_back(popup_note_node->id);
  }
  return added_runs;
}

void PdfAccessibilityTreeBuilderHeuristic::InsertUnanchoredImageParagraphs(
    base::span<chrome_pdf::AccessibilityImageInfo> images,
    const HeuristicPageProperties& page_properties,
    std::vector<ui::AXNodeData*>& block_nodes) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  if (block_nodes.empty() || current_image_index_ >= images.size()) {
    return;
  }
  const gfx::RectF& page_bounds = builder_->page_node()->relative_bounds.bounds;
  const base::span<chrome_pdf::AccessibilityImageInfo> remaining =
      images.subspan(current_image_index_);
  // Leave full-page images to `AddRemainingAnnotations()` so their bounds do
  // not merge the whole page into one band.
  const auto deferred = std::ranges::stable_partition(
      remaining, [&page_bounds](const auto& image) {
        return !CoversMostOfPage(image.bounds, page_bounds);
      });
  const base::span<const chrome_pdf::AccessibilityImageInfo> to_insert =
      remaining.first(remaining.size() - deferred.size());
  if (to_insert.empty()) {
    return;
  }
  // Match against the original blocks so earlier inserts do not shift indices,
  // and look up `child_ids` separately since it can also hold non-block nodes.
  const std::vector<ui::AXNodeData*> existing_blocks = block_nodes;
  std::vector<ui::AXNodeID>& child_ids = builder_->page_node()->child_ids;
  block_nodes.reserve(block_nodes.size() + to_insert.size());
  child_ids.reserve(child_ids.size() + to_insert.size());
  for (const auto& image : to_insert) {
    const size_t idx = FindImageBlockInsertionIndex(
        image.bounds, existing_blocks, page_bounds, page_properties);
    // TODO(crbug.com/594426817): Consider wrapping header/footer margin images
    // in `kSectionHeader`/`kSectionFooter` (and updating the header/footer
    // location histograms) instead of `kParagraph`.
    ui::AXNodeData* para =
        CreateLineBreakingNode(ax::mojom::Role::kParagraph, /*language=*/"");
    para->child_ids.push_back(builder_->CreateImageNode(image)->id);
    para->relative_bounds.bounds = image.bounds;
    if (idx < existing_blocks.size()) {
      auto block_it = std::ranges::find(block_nodes, existing_blocks[idx]);
      auto id_it = std::ranges::find(child_ids, existing_blocks[idx]->id);
      CHECK(block_it != block_nodes.end());
      CHECK(id_it != child_ids.end());
      block_nodes.insert(block_it, para);
      child_ids.insert(id_it, para->id);
    } else {
      block_nodes.push_back(para);
      child_ids.push_back(para->id);
    }
  }
  current_image_index_ += to_insert.size();
}

void PdfAccessibilityTreeBuilderHeuristic::AddRemainingAnnotations(
    base::span<const chrome_pdf::AccessibilityImageInfo> images,
    ui::AXNodeData* para_node
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
    ,
    bool ocr_applied
#endif
) {
  // If we don't have additional links or images to insert in the tree, then
  // return.
  if (current_link_index_ >= builder_->links().size() &&
      current_image_index_ >= images.size()) {
    return;
  }

  // If we don't have a paragraph node, create a new one.
  if (!para_node) {
    para_node = builder_->CreateAndAppendNode(
        ax::mojom::Role::kParagraph, ax::mojom::Restriction::kReadOnly);
    builder_->page_node()->child_ids.push_back(para_node->id);
  }
  // Push all the links not anchored to any text run to the last paragraph.
  for (size_t i = current_link_index_; i < builder_->links().size(); i++) {
    ui::AXNodeData* link_node =
        builder_->CreateLinkNode((builder_->links())[i]);
    para_node->child_ids.push_back(link_node->id);
  }

  // Push all the images not anchored to any text run to the last paragraph
  // unless OCR has run. PDF Searchify either OCRs all images on a page, or none
  // of them.
  bool push_remaining_images = true;
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  push_remaining_images = !ocr_applied;
#endif
  if (push_remaining_images) {
    for (const auto& image : images.subspan(current_image_index_)) {
      ui::AXNodeData* image_node = builder_->CreateImageNode(image);
      para_node->child_ids.push_back(image_node->id);
    }
  }
}

ui::AXNodeData* PdfAccessibilityTreeBuilderHeuristic::BuildTableNode(
    const HeuristicTable& table,
    const HeuristicPageProperties& page_properties) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  CHECK(!current_block_node_);
  ui::AXNodeData* table_node = CreateTableStructureNode(
      *builder_, ax::mojom::Role::kTable, "table", table.bounds);

  // Build and add rows from top to bottom.
  table_node->child_ids.reserve(table.rows.size());
  for (const HeuristicTableRow& row : table.rows) {
    ui::AXNodeData* row_node = CreateTableStructureNode(
        *builder_, ax::mojom::Role::kRow, "tr", row.bounds);
    table_node->child_ids.push_back(row_node->id);

    // Build and add cells from left to right.
    row_node->child_ids.reserve(row.cells.size());
    for (const HeuristicTableCell& cell : row.cells) {
      ui::AXNodeData* cell_node = CreateTableStructureNode(
          *builder_, ax::mojom::Role::kCell, "td", cell.bounds);
      row_node->child_ids.push_back(cell_node->id);
      base::AutoReset<base::raw_span<const size_t>> scoped_cell(
          &page_layout_.active_cell_text_run_indices, cell.text_run_indices);
      BuildTableCellContents(cell, page_properties, cell_node);
    }
  }

  return table_node;
}

void PdfAccessibilityTreeBuilderHeuristic::BuildTableCellContents(
    const HeuristicTableCell& cell,
    const HeuristicPageProperties& page_properties,
    ui::AXNodeData* cell_node) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  CHECK(list_levels_.empty());
  if (cell.text_run_indices.empty()) {
    return;
  }

  const base::span<const size_t> cell_runs = cell.text_run_indices;
  std::optional<size_t> last_recorded_lookahead_run_index;
  const ListMarkerKind first_marker_kind =
      ClassifyListMarker({.layout = raw_ref(page_layout_),
                          .page_properties = raw_ref(page_properties),
                          .list_levels = {}},
                         cell_runs.front(), last_recorded_lookahead_run_index);
  // Keep plain single-paragraph cells unwrapped (`kCell -> kStaticText`). Wrap
  // paragraphs in `kParagraph` when the cell has a list or multiple paragraphs.
  const bool has_structured_blocks =
      first_marker_kind.form != ListMarkerForm::kNone ||
      CellHasMultipleBlocks(page_layout_, page_properties,
                            last_recorded_lookahead_run_index);

  StaticTextState static_text_state;
  ui::AXNodeData* block_node = nullptr;
  ui::AXNodeData* previous_on_line_node = nullptr;
  size_t current_item_char_count = 0;
  bool has_paragraph = false;
  bool has_list = false;

  for (size_t i = 0; i < cell_runs.size(); ++i) {
    const size_t run_index = cell_runs[i];
    const TextRunContext run_context =
        GetTextRunContext(page_layout_, run_index);
    const chrome_pdf::AccessibilityTextRunInfo& text_run = *run_context.run;

    size_t marker_char_count = 0;
    if (!block_node) {
      consumed_list_marker_.reset();
      if (!list_levels_.empty()) {
        list_levels_.back().item_char_counts.push_back(current_item_char_count);
        current_item_char_count = 0;
      }
      const ListMarkerKind list_marker_kind =
          i == 0 ? first_marker_kind
                 : ClassifyListMarker(
                       {.layout = raw_ref(page_layout_),
                        .page_properties = raw_ref(page_properties),
                        .list_levels = list_levels_},
                       run_index, last_recorded_lookahead_run_index);
      if (list_marker_kind.form != ListMarkerForm::kNone) {
        has_list = true;
        block_node =
            CreateListItemNode(run_context, list_marker_kind,
                               std::exchange(list_levels_, {}), cell_node);
        AddListMarkerForRun(run_index, list_marker_kind, block_node);
        if (list_marker_kind.form == ListMarkerForm::kStandalone) {
          continue;
        }
        marker_char_count = consumed_list_marker_->chars_to_skip;
      } else {
        if (!list_levels_.empty()) {
          const ListEndReason reason =
              GetNonMarkerListEndReason(run_context, list_levels_.back());
          PopListLevels(list_levels_, /*levels_to_keep=*/0, reason);
        }
        if (has_structured_blocks) {
          has_paragraph = true;
          block_node = CreateLineBreakingNode(ax::mojom::Role::kParagraph,
                                              text_run.language);
          cell_node->child_ids.push_back(block_node->id);
        } else {
          block_node = cell_node;
        }
      }
    }

    ui::AXNodeData* inline_text_box =
        AddTextRunToNode(run_index, block_node, &static_text_state);
    if (block_node->role == ax::mojom::Role::kListItem) {
      current_item_char_count += text_run.len - marker_char_count;
    }
    if (previous_on_line_node) {
      ConnectPreviousAndNextOnLine(previous_on_line_node, inline_text_box);
    }
    if (block_node != cell_node) {
      block_node->relative_bounds.bounds.Union(
          inline_text_box->relative_bounds.bounds);
    }
    static_text_state.node->relative_bounds.bounds.Union(
        inline_text_box->relative_bounds.bounds);
    UnionListLevelBounds(list_levels_, block_node);

    if (i + 1 < cell_runs.size()) {
      const size_t next_run_index = cell_runs[i + 1];
      if (AreRunsOnSameLine(text_run, page_layout_.text_runs[next_run_index])) {
        previous_on_line_node = inline_text_box;
      } else {
        previous_on_line_node = nullptr;
        if (has_structured_blocks &&
            BreakCellBlock(run_index, next_run_index, block_node,
                           {.layout = raw_ref(page_layout_),
                            .page_properties = raw_ref(page_properties),
                            .list_levels = list_levels_},
                           last_recorded_lookahead_run_index)) {
          BuildStaticNode(&static_text_state);
          block_node = nullptr;
        }
      }
    }
  }

  BuildStaticNode(&static_text_state);
  if (!list_levels_.empty()) {
    list_levels_.back().item_char_counts.push_back(current_item_char_count);
    PopListLevels(list_levels_, /*levels_to_keep=*/0, ListEndReason::kCellEnd);
  }
  TableCellTextContent cell_content;
  if (has_paragraph && has_list) {
    cell_content = TableCellTextContent::kParagraphAndList;
  } else if (has_list) {
    cell_content = TableCellTextContent::kListOnly;
  } else if (has_paragraph) {
    cell_content = TableCellTextContent::kMultipleParagraphs;
  } else {
    cell_content = TableCellTextContent::kPlainText;
  }
  base::UmaHistogramEnumeration(
      "Accessibility.PdfHeuristics.TableCellTextContent", cell_content);
  // `CreateLineBreakingNode()` and `AddListMarkerForRun()` set these for cell
  // blocks. Clear them so the next `BuildTableNode()` call and
  // `BuildPageTree()` start with no open block or marker.
  current_block_node_ = nullptr;
  current_block_static_text_nodes_.clear();
  consumed_list_marker_.reset();
}

}  // namespace pdf
