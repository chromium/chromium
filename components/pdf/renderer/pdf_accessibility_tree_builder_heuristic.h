// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_TREE_BUILDER_HEURISTIC_H_
#define COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_TREE_BUILDER_HEURISTIC_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/raw_span.h"
#include "components/pdf/renderer/pdf_accessibility_table_detector.h"
#include "pdf/accessibility_structs.h"
#include "services/screen_ai/buildflags/buildflags.h"
#include "ui/accessibility/ax_enums.mojom-forward.h"

namespace chrome_pdf {
struct AccessibilityCharInfo;
struct AccessibilityHighlightInfo;
struct AccessibilityImageInfo;
struct AccessibilityLinkInfo;
struct AccessibilityTextRunInfo;
}  // namespace chrome_pdf

namespace ui {
struct AXNodeData;
}

namespace pdf {

class PdfAccessibilityTreeBuilder;
struct ListMarkerKind;

// The type of an ordered list marker. Markers of different types (e.g. "1." and
// "(1)") don't join the same list.
struct OrderedMarkerType {
  enum class CounterStyle {
    // "1", "2", "3", ...
    kDecimal,
    // ASCII "a", "b", "c", ...
    kLowerAlpha,
    // ASCII "i", "ii", "iii", ...
    kLowerRoman,
  };

  friend bool operator==(const OrderedMarkerType&,
                         const OrderedMarkerType&) = default;

  CounterStyle counter_style = CounterStyle::kDecimal;
  // Whether the marker is wrapped in parentheses, e.g. "(1)".
  //
  // If not, the marker ends with a delimiter instead, e.g. "1." or "1)". All
  // delimiters count as the same type.
  bool parenthesized = false;
};

// An ordered list marker.
struct OrderedMarker {
  // The marker's position in its list, not its text, e.g. 2 for "2.", "b)" or
  // "ii.".
  int value = 0;
  OrderedMarkerType type;
};

// One nesting level of the list being built: the top-level list, or a sublist
// inside an item of the level above. A level stays active, accepting new items,
// until a marker outdents past it or a non-list block ends the list.
//
// Levels are determined only by marker indentation, not by glyph, so a marker
// whose glyph changes (e.g. "•" to "‣") at the same indent is a sibling item.
struct ListLevel {
  raw_ptr<ui::AXNodeData> list;
  // The x-coordinate, in page pixels, of this level's first marker. Only
  // markers that start a new line are compared against it; mid-line bullets
  // stay in the current item's text.
  float marker_x = 0.0f;
  // The most recent `kListItem` at this level. A deeper marker opens a
  // nested list inside it.
  raw_ptr<ui::AXNodeData> last_item;
  // The x-coordinate, in page pixels, where `last_item`'s text starts.
  float item_text_x = 0.0f;
  // Page character index where `last_item`'s text starts, after its marker.
  size_t last_item_start_char_index = 0;
  // Character counts of this level's ended items, excluding markers and
  // nested lists.
  std::vector<size_t> item_char_counts;
  // The most recent item's marker if this is an ordered list; unset for an
  // unordered list. A marker of another type can't join this level.
  std::optional<OrderedMarker> last_ordered_marker;
  // Deepest level count reached under this list, including itself. Only
  // tracked on the top-level list.
  size_t max_nesting_depth = 1;
};

// Heuristic-based accessibility tree building for untagged PDFs.
//
// This file contains functions used to build accessibility trees from untagged
// PDFs that lack semantic structure information. These functions use:
//
// 1. Index-based tracking: Matches page objects (links, images, highlights,
//    form fields) to text runs using sequential index tracking.
//
// 2. Heuristic analysis: Infers semantic structure (paragraphs, headings,
//    lines) by analyzing visual layout properties like font sizes, line
//    spacing, and spatial relationships.
//

// Tables to add to a page, and which text runs they contain.
struct PageTables {
  // Tables that share no text runs, in increasing `anchor_text_run_index`
  // order.
  std::vector<HeuristicTable> tables;

  // Indices of the text runs in `tables`.
  base::flat_set<size_t> table_text_run_indices;

  // Indices of the text runs just before a table's anchor run that sit above
  // the table, such as the last line of a table title.
  base::flat_set<size_t> above_table_text_run_indices;
};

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

// Tracks the in-progress static text node being accumulated across consecutive
// text runs with matching style and text position.
struct StaticTextState {
  StaticTextState();
  ~StaticTextState();

  // The static text node currently being built, or nullptr if none is active.
  raw_ptr<ui::AXNodeData> node = nullptr;

  // The accumulated UTF-8 text of all inline text boxes added to `node` so far.
  std::string text;

  // The text style of `node` when style tracking is active.
  std::optional<chrome_pdf::AccessibilityTextStyleInfo> style;

  // Whether `node` is superscript or subscript, when style tracking is active.
  std::optional<ax::mojom::TextPosition> text_position;

  // The language of `node`.
  std::string language;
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

// This class implements the complete heuristic accessibility tree building
// algorithm for untagged PDFs.
class PdfAccessibilityTreeBuilderHeuristic {
 public:
  explicit PdfAccessibilityTreeBuilderHeuristic(
      PdfAccessibilityTreeBuilder& builder);

  PdfAccessibilityTreeBuilderHeuristic(
      const PdfAccessibilityTreeBuilderHeuristic&) = delete;
  PdfAccessibilityTreeBuilderHeuristic& operator=(
      const PdfAccessibilityTreeBuilderHeuristic&) = delete;
  ~PdfAccessibilityTreeBuilderHeuristic();

  // Main entry point for heuristic tree building. Processes all text runs
  // sequentially, applying heuristics to determine block structure and
  // inserting page objects (links, images, forms) based on index tracking.
  void BuildPageTree();

 private:
  // Result of `CreateBlockLevelNode()`.
  struct BlockLevelNodeResult;

  // Tracks the list marker on the current item's opening run so links and
  // highlights covering that run do not duplicate the marker text.
  struct ConsumedListMarker {
    size_t run_index = 0;
    // Leading characters to skip on `run_index`: the marker and surrounding
    // whitespace, or the whole run for a standalone marker.
    size_t chars_to_skip = 0;
    // Visual width of `chars_to_skip` for a combined run; 0 for standalone.
    float prefix_width = 0.0f;
  };

  // Tracks which text runs are on the same line.
  class LineHelper;

  BlockLevelNodeResult CreateBlockLevelNode(
      size_t text_run_index,
      const HeuristicPageProperties& page_properties,
      const chrome_pdf::AccessibilityFormGraphicInfo* graphic);

  // Creates a `kListItem` node for `run_context` with `marker_kind`, updating
  // `list_levels_` to open a new list in `container_node`, nest inside the
  // previous item, or pop outdented levels.
  ui::AXNodeData* CreateListItemNode(const TextRunContext& run_context,
                                     const ListMarkerKind& marker_kind,
                                     std::vector<ListLevel> levels,
                                     ui::AXNodeData* container_node);

  ui::AXNodeData* CreateLineBreakingNode(ax::mojom::Role role,
                                         const std::string& language);

  // Appends a list marker node for the run at `text_run_index` to `item_node`,
  // records the marker characters in `consumed_list_marker_`, and updates
  // `item_text_x` and bounds on the innermost list level.
  void AddListMarkerForRun(size_t text_run_index,
                           const ListMarkerKind& marker_kind,
                           ui::AXNodeData* item_node);

  // Appends inline text box and static text nodes for the text run at
  // `text_run_index` to `parent_node`, without the marker of a combined
  // marker+text run in `consumed_list_marker_`.
  ui::AXNodeData* AddTextRunToNode(size_t text_run_index,
                                   ui::AXNodeData* parent_node,
                                   StaticTextState* static_text_state);

  // Adds the text runs in [`start_text_run_index`, `end_text_run_index`] to
  // `ax_node`. `line_helper` is shared with `BuildPageTree()` so lines that
  // start or end inside an object are tracked like body text.
  void AddTextToAXNode(size_t start_text_run_index,
                       uint32_t end_text_run_index,
                       ui::AXNodeData* ax_node,
                       ui::AXNodeData** previous_on_line_node,
                       LineHelper* line_helper);

  void AddTextToObjectNode(size_t object_text_run_index,
                           uint32_t object_text_run_count,
                           ui::AXNodeData* object_node,
                           ui::AXNodeData* para_node,
                           ui::AXNodeData** previous_on_line_node,
                           LineHelper* line_helper,
                           size_t* text_run_index);

  // Like `AddTextToObjectNode()`, but `*text_run_index` is the first run not
  // added yet, so it only moves forward. Returns false if no new runs were
  // added.
  //
  // TODO(crbug.com/467180032): Rename to `AddTextToObjectNode()` and remove the
  // old one when `kPdfAccessibilityHeuristicEnhancements` is removed.
  bool AddTextToObjectNodeWithEnhancements(
      size_t object_text_run_index,
      uint32_t object_text_run_count,
      ui::AXNodeData* object_node,
      ui::AXNodeData* para_node,
      ui::AXNodeData** previous_on_line_node,
      LineHelper* line_helper,
      size_t* text_run_index);

  // Adds `link` to `para_node`. Returns false if the link has no text, or if
  // `kPdfAccessibilityHeuristicEnhancements` is enabled and all of its runs
  // were already added.
  //
  // When `kPdfAccessibilityHeuristicEnhancements` is enabled, `*text_run_index`
  // is the first run not added yet, so it only moves forward. Otherwise, it's
  // the current run, and moves backward for a link with no text, so the caller
  // revisits it.
  bool AddLinkToParaNode(const chrome_pdf::AccessibilityLinkInfo& link,
                         ui::AXNodeData* para_node,
                         ui::AXNodeData** previous_on_line_node,
                         LineHelper* line_helper,
                         size_t* text_run_index);

  // Adds `image` to `para_node`. Only moves `*text_run_index` backward when
  // `kPdfAccessibilityHeuristicEnhancements` is disabled.
  void AddImageToParaNode(const chrome_pdf::AccessibilityImageInfo& image,
                          ui::AXNodeData* para_node,
                          size_t* text_run_index);

  void AddHighlightToParaNode(
      const chrome_pdf::AccessibilityHighlightInfo& highlight,
      ui::AXNodeData* para_node,
      ui::AXNodeData** previous_on_line_node,
      LineHelper* line_helper,
      size_t* text_run_index);

  // Creates a `kPdfActionableHighlight` node (with its text runs and optional
  // popup note) as a child of `para_node`. `*text_run_index` is the first run
  // not added yet and only moves forward. Returns true if the highlight added
  // new runs and advanced `*text_run_index`, or false if it had no new runs to
  // add.
  // TODO(crbug.com/467180032): Rename to `AddHighlightToParaNode()` and remove
  // the old one when `kPdfAccessibilityHeuristicEnhancements` is removed.
  bool AddHighlightToParaNodeWithEnhancements(
      const chrome_pdf::AccessibilityHighlightInfo& highlight,
      ui::AXNodeData* para_node,
      ui::AXNodeData** previous_on_line_node,
      LineHelper* line_helper,
      size_t* text_run_index);

  // Wraps remaining unanchored images in standalone paragraphs and inserts them
  // into `block_nodes` and `page_node()->child_ids` in reading order before
  // band sorting so wide images can split multi-column bands. Reorders `images`
  // in place so full-page images come last, and advances `current_image_index_`
  // past the inserted ones so `AddRemainingAnnotations()` handles the rest (as
  // well as image-only pages).
  void InsertUnanchoredImageParagraphs(
      base::span<chrome_pdf::AccessibilityImageInfo> images,
      const HeuristicPageProperties& page_properties,
      std::vector<ui::AXNodeData*>& block_nodes);

  void AddRemainingAnnotations(
      base::span<const chrome_pdf::AccessibilityImageInfo> images,
      ui::AXNodeData* para_node
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
      ,
      bool ocr_applied
#endif
  );

  // Builds a `kTable` node for `table`, with a `kRow` for each row and a
  // `kCell` for each cell, including empty ones. Returns the table node; the
  // caller adds it to the page. Must be called before any block node is
  // created.
  ui::AXNodeData* BuildTableNode(
      const HeuristicTable& table,
      const HeuristicPageProperties& page_properties);

  // Populates `cell_node` with the text runs of `cell`, building lists and
  // multiple paragraphs when present and leaving plain single-paragraph cells
  // unwrapped.
  void BuildTableCellContents(const HeuristicTableCell& cell,
                              const HeuristicPageProperties& page_properties,
                              ui::AXNodeData* cell_node);

  raw_ref<PdfAccessibilityTreeBuilder> builder_;

  // Filtered graphics from `builder_`.
  const std::vector<chrome_pdf::AccessibilityFormGraphicInfo>
      filtered_graphics_;

  // The page's tables. Backs `page_layout_.table_text_run_indices` and
  // `page_layout_.above_table_text_run_indices`.
  const PageTables page_tables_;

  // The page's text runs and characters from `builder_`.
  // `active_cell_text_run_indices` is scoped to the active cell during
  // `BuildTableNode()`.
  PageLayoutData page_layout_;

  // Sequential index tracking for page objects.
  uint32_t current_link_index_ = 0;
  uint32_t current_image_index_ = 0;
  uint32_t current_highlight_index_ = 0;

  // The block node currently being built and the static text nodes created
  // while the block still has a uniform language.
  raw_ptr<ui::AXNodeData> current_block_node_ = nullptr;
  std::vector<raw_ptr<ui::AXNodeData>> current_block_static_text_nodes_;

  // List levels from outermost to innermost. Empty if the current block is not
  // in a list.
  std::vector<ListLevel> list_levels_;

  // The current list item's marker. Unset outside list items.
  std::optional<ConsumedListMarker> consumed_list_marker_;

  // Marker run whose ordered list lookahead was last recorded to UMA, so a
  // marker checked by both `BreakParagraph()` and `CreateBlockLevelNode()` is
  // recorded once.
  std::optional<size_t> last_recorded_lookahead_run_index_;
};

}  // namespace pdf

#endif  // COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_TREE_BUILDER_HEURISTIC_H_
