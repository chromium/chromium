// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// List detection, placement, marker naming, boundary, and metrics helpers for
// building unordered and ordered lists in untagged PDF accessibility trees.

#ifndef COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_LIST_DETECTOR_H_
#define COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_LIST_DETECTOR_H_

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/raw_span.h"
#include "base/types/optional_ref.h"

namespace chrome_pdf {
struct AccessibilityCharInfo;
struct AccessibilityTextRunInfo;
}  // namespace chrome_pdf

namespace ui {
struct AXNodeData;
}  // namespace ui

namespace pdf {

enum class ListEndReason;
struct HeuristicPageProperties;
struct PageLayoutData;
struct TextRunContext;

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

// How a list marker appears in its text run.
enum class ListMarkerForm {
  // Not a list marker. This includes marker-only runs without item text after
  // them on the same line, such as decorative rows of bullets.
  kNone,
  // A marker-only run (e.g. "•") followed by a separate item text run on the
  // same visual line.
  kStandalone,
  // A single run combining a marker and item text (e.g. "• Item").
  kCombined,
};

// Classifies a list marker and records its properties.
struct ListMarkerKind {
  ListMarkerForm form = ListMarkerForm::kNone;
  // The marker if it is an ordered list marker; unset for unordered markers.
  std::optional<OrderedMarker> ordered_marker;
  // Whether this is one of `kNestedOnlyListMarkers` or a Word nested marker.
  bool nested_only = false;
};

// Where a list marker goes relative to the active list levels.
enum class ListPlacementKind {
  // Starts a new top-level list.
  kNewList,
  // Starts a nested list inside the innermost level's last item.
  kNested,
  // Joins an active level, popping any deeper levels.
  kExistingLevel,
};

// Result of `GetListPlacement()`.
struct ListPlacement {
  ListPlacementKind kind;
  // For `kNested` or `kExistingLevel`, the index of the level the item joins.
  size_t level_index = 0;
};

// Page inputs shared by the list marker checks.
struct ListMarkerContext {
  const raw_ref<const PageLayoutData> layout;
  const raw_ref<const HeuristicPageProperties> page_properties;
  // The open list levels, outermost first.
  base::raw_span<const ListLevel> list_levels;
};

// Returns the largest indent, in pixels, that nests a list marker of `form`
// (`kMaxListNestingIndentEm` of the item text's font size). Font sizes are in
// points but bounds are in pixels, so the font size is converted first. A
// standalone marker's font size can differ from its item text's because some
// authoring tools size bullets separately. For example, PowerPoint sizes
// bullets as a percentage of the text size, so a 20pt item with a 70% bullet
// has a 14pt marker run. Standalone markers therefore use the following run.
float GetMaxListNestingIndent(const TextRunContext& run_context,
                              ListMarkerForm form);

// Returns how a list marker at `x` should be placed relative to `levels`.
// `ordered_marker` is the marker if it is ordered, or unset if it is unordered;
// a level of another type cannot accept it, so it starts a new list instead.
ListPlacement GetListPlacement(
    base::span<const ListLevel> levels,
    float x,
    float max_nest,
    base::optional_ref<const OrderedMarker> ordered_marker);

// Classifies whether the run at `run_index` is a standalone list marker run or
// combines a list marker with item text. Also records ordered-list lookahead
// UMA for runs not already recorded in `last_recorded_lookahead_run_index`.
ListMarkerKind ClassifyListMarker(
    const ListMarkerContext& context,
    size_t run_index,
    std::optional<size_t>& last_recorded_lookahead_run_index);

struct ListMarkerPrefix {
  // Number of leading characters belonging to the marker prefix (leading
  // whitespace, marker chars, and trailing whitespace).
  size_t char_count = 0;
  // Visual width of the marker chars.
  float marker_width = 0.0f;
};

// Returns the prefix info for a combined marker+text run: the number of leading
// chars belonging to the marker (leading whitespace, marker chars, trailing
// whitespace) and the visual width of the marker chars.
ListMarkerPrefix GetListMarkerPrefix(
    base::span<const chrome_pdf::AccessibilityCharInfo> chars);

// Returns the accessible name for the list marker of `kind` that starts
// `run_context`, followed by a space to match Blink's list markers (e.g. "• ",
// "1. "). Ordered markers use the PDF's own number and delimiter. For unordered
// markers, private-use bullets and Wingdings, Symbol and Courier font bullets
// are mapped to standard Unicode bullets so they are spoken and rendered
// correctly.
std::string GetListMarkerName(const TextRunContext& run_context,
                              const ListMarkerKind& kind);

// Returns the total visual width of `chars`.
float GetCharsWidth(base::span<const chrome_pdf::AccessibilityCharInfo> chars);

// Adjusts `text_run` to skip `prefix_char_count` leading characters, shifting
// its visual bounds rightward by `prefix_width`.
void TrimTextRunPrefix(size_t prefix_char_count,
                       float prefix_width,
                       chrome_pdf::AccessibilityTextRunInfo& text_run);

// Returns whether to break before the run at `next_run_index` due to a list
// boundary, such as a new standalone or combined marker run, an
// out-of-sequence ordered marker, an outdent past the innermost list level's
// indent, or a first-line-indented paragraph after the last item.
//
// Known limitation: a non-marker block inside a list (e.g. a paragraph under a
// nested item, or text continuing the parent item after a nested list) either
// merges into the previous item's text or ends the list.
// TODO(crbug.com/525509231): Investigate whether it's worth handling this.
bool BreakAtListBoundary(
    const ListMarkerContext& context,
    size_t next_run_index,
    const ui::AXNodeData* block_node,
    std::optional<size_t>& last_recorded_lookahead_run_index);

void RecordListStartReason(const ListMarkerKind& kind);

// Returns why a non-marker block starting at `run_context` ends the list: an
// out-of-sequence ordered marker, an outdent, or a new paragraph.
ListEndReason GetNonMarkerListEndReason(const TextRunContext& run_context,
                                        const ListLevel& innermost);

// Adds the character count of `level`'s last item, which ends at
// `end_char_index`, to `level.item_char_counts`.
void AddLastItemCharCount(ListLevel& level, size_t end_char_index);

// Ends all but the outermost `levels_to_keep` levels. All level removals must
// go through here so that end metrics are recorded.
void PopListLevels(std::vector<ListLevel>& levels,
                   size_t levels_to_keep,
                   ListEndReason reason);

// Grows each open list in `list_levels`, and its last item if that isn't
// `block_node` itself, to include the bounds of `block_node`.
void UnionListLevelBounds(base::span<const ListLevel> list_levels,
                          const ui::AXNodeData* block_node);

}  // namespace pdf

#endif  // COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_LIST_DETECTOR_H_
