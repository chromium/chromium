// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Implements unordered and ordered list marker classification, lookahead,
// nesting placement, marker naming, boundary checks, and list UMA metrics.

#include "components/pdf/renderer/pdf_accessibility_list_detector.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/fixed_flat_map.h"
#include "base/containers/span.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/types/optional_ref.h"
#include "components/pdf/renderer/pdf_accessibility_layout_heuristics.h"
#include "components/pdf/renderer/pdf_accessibility_metrics.h"
#include "components/pdf/renderer/pdf_accessibility_run_geometry.h"
#include "components/pdf/renderer/pdf_accessibility_text_utils.h"
#include "pdf/accessibility_structs.h"
#include "printing/units.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/gfx/geometry/insets_f.h"

namespace pdf {

namespace {

// Horizontal outdent tolerance (in page pixels) before a line is considered
// outside the current list.
constexpr float kListIndentThreshold = 5.0f;

// Largest indent, in multiples of the item text's font size, that opens a
// nested list. A marker further right than this (e.g. the top of the next
// column in a multi-column layout) starts a new list instead.
constexpr float kMaxListNestingIndentEm = 4.0f;

// Exclusive max of Accessibility.PdfHeuristics.ListMaxNestingDepth. Deeper
// lists record the overflow bucket.
constexpr size_t kListMaxNestingDepthHistogramMax = 10;

// Maximum lines of item text to scan past when looking for the next ordered
// marker that confirms a new ordered list.
constexpr size_t kMaxOrderedListLookaheadLines = 15;

// Exclusive max of Accessibility.PdfHeuristics.OrderedListLookaheadLines. Kept
// independent of `kMaxOrderedListLookaheadLines` so changing the limit keeps
// the bucket layout. Reaching the limit records this value, i.e. the overflow
// bucket.
constexpr size_t kOrderedListLookaheadLinesHistogramMax = 50;

// Maximum digits in a decimal ordered list marker, so years (e.g. "2023.") are
// not mistaken for markers.
constexpr size_t kMaxOrderedMarkerDigits = 3;

// Maximum first-line indent, in multiples of the item font size, for ordered
// list items whose wrapped lines return to the margin. A line that wraps
// further left of the marker ends the item.
constexpr float kMaxFirstLineIndentEm = 3.0f;

// Tolerance in multiples of the item font size for determining whether a line
// reached close to the column's right edge before wrapping.
constexpr float kWrapRightEdgeToleranceEm = 1.5f;

// Delimiters that may follow the number or letter in an ordered list marker.
// TODO(crbug.com/525509231): Support CJK delimiters such as "．" (U+FF0E
// FULLWIDTH FULL STOP) and "、" (U+3001 IDEOGRAPHIC COMMA), which may follow
// full-width digits and have no trailing space.
constexpr auto kOrderedMarkerDelimiters = std::to_array<std::string_view>({
    ".",
    ")",
    ".)",
    "):",
    "\xC2\xBA",   // º U+00BA (masculine ordinal indicator)
    ".\xC2\xBA",  // .º
    "\xC2\xB0",   // ° U+00B0 (degree sign, used as an ordinal indicator)
});

// Markers that only count when they open or continue a nested level, because
// at the top level they usually aren't bullets (e.g. "–" as punctuation).
// LaTeX uses these for itemize levels 2-4.
constexpr auto kNestedOnlyListMarkers = std::to_array<std::string_view>({
    "\xE2\x80\x93",  // – U+2013 (en dash)
    "\xE2\x88\x97",  // ∗ U+2217 (asterisk operator)
    "\xC2\xB7",      // · U+00B7 (middle dot)
});

// Lowercase font name substrings for font-specific bullets: Courier for Word's
// nested-only 'o' bullet, and Wingdings and Symbol for bullets at any level.
constexpr std::string_view kCourierFontSubstring = "courier";
constexpr std::string_view kWingdingsFontSubstring = "wingdings";
constexpr std::string_view kSymbolFontSubstring = "symbol";

// Code points used only as bullets, covering the defaults of common authoring
// tools. Characters with other common uses, such as '-', '*', 'o', or dashes,
// are excluded to avoid false positives (e.g. "-" for an empty table cell or
// a minus sign).
constexpr auto kUnorderedListMarkers = std::to_array<std::string_view>({
    "\xE2\x80\xA2",  // • U+2022
    "\xE2\x80\xA3",  // ‣ U+2023
    "\xE2\x81\x83",  // ⁃ U+2043
    "\xE2\x97\xA6",  // ◦ U+25E6
    "\xE2\x96\xAA",  // ▪ U+25AA
    "\xE2\x97\x8B",  // ○ U+25CB
    "\xE2\x97\x8F",  // ● U+25CF
    "\xE2\x96\xA0",  // ■ U+25A0
    "\xE2\x96\xB6",  // ▶ U+25B6
    "\xE2\x96\xBA",  // ► U+25BA
    "\xE2\x97\x86",  // ◆ U+25C6
    "\xE2\x97\x97",  // ◗ U+25D7
    "\xEF\x82\xB7",  // U+F0B7 (Symbol font bullet)
    "\xEF\x82\xA7",  // U+F0A7 (Wingdings square bullet)
});

// • U+2022, the standard bullet for Symbol markers.
constexpr uint32_t kBulletCodePoint = 0x2022;

// The Symbol font's bullet glyph is commonly extracted as one of these code
// points.
constexpr uint32_t kSymbolLatin1BulletCodePoint = 0xB7;
constexpr uint32_t kSymbolPrivateUseBulletCodePoint = 0xF0B7;

// ▪ U+25AA, the standard bullet for Wingdings markers.
constexpr uint32_t kSquareBulletCodePoint = 0x25AA;

// Maps Wingdings bullet glyphs to their Unicode equivalents. Keys are the low
// byte of the extracted code point, which normalizes the private-use (U+F0xx),
// Latin-1 and ASCII encodings.
constexpr auto kWingdingsBulletMap =
    base::MakeFixedFlatMap<uint32_t, uint32_t>({
        {0x6C, 0x25CF},  // ● U+25CF
        {0x6E, 0x25A0},  // ■ U+25A0
        {0x71, 0x2751},  // ❑ U+2751
        {0x76, 0x2756},  // ❖ U+2756
        // InDesign's Wingdings subsets can put the square bullet at 0x83 or
        // 0x84.
        {0x83, kSquareBulletCodePoint},
        {0x84, kSquareBulletCodePoint},
        {0x9F, kBulletCodePoint},
        {0xA7, kSquareBulletCodePoint},
        {0xD8, 0x27A2},  // ➢ U+27A2
        {0xFC, 0x2713},  // ✓ U+2713
    });

// Maps private-use bullets that PDFium produces for common authoring fonts in
// `kUnorderedListMarkers` to their standard Unicode equivalents so screen
// readers announce them properly. All other markers in `kUnorderedListMarkers`
// are already valid standard Unicode characters and do not need remapping.
constexpr auto kPrivateUseBulletMap =
    base::MakeFixedFlatMap<uint32_t, uint32_t>({
        // Wingdings square bullet -> ▪ U+25AA
        {0xF0A7, kSquareBulletCodePoint},
        // Symbol font bullet -> • U+2022
        {kSymbolPrivateUseBulletCodePoint, kBulletCodePoint},
    });

// Result of `IsOrderedListStartConfirmed()` and
// `ContinuesOrConfirmsOrderedList()`.
struct OrderedListCheck {
  // The checked marker, or empty if it doesn't continue or start a list.
  ListMarkerKind kind;
  // Lines scanned by `IsOrderedListStartConfirmed()` before the next marker
  // confirmed the list, or the overflow bucket when it hit the limit. Unset
  // otherwise.
  std::optional<size_t> lookahead_lines;
};

float PointsToPixels(float points) {
  return printing::ConvertUnitFloat(points, printing::kPointsPerInch,
                                    printing::kPixelsPerInch);
}

// Returns whether a standalone marker run is followed by item text on the same
// visual line.
bool IsStandaloneMarkerFollowedByText(const TextRunContext& run_context) {
  // Standalone markers are single-character `kNone` runs, so the item
  // run's direction must be checked separately before comparing x-order.
  const bool are_runs_in_ltr_order =
      run_context.next_run && IsLeftToRightRun(*run_context.next_run) &&
      run_context.next_run->bounds.x() >= run_context.run->bounds.x();
  // `AreRunsOnSameLine(a, b)` measures vertical overlap relative to `b`.
  // Passing `run` second ensures the marker's smaller glyph box does not
  // prevent overlap.
  return are_runs_in_ltr_order &&
         AreRunsOnSameLine(*run_context.next_run, *run_context.run) &&
         ContainsAlphanumeric(GetTrimmedText(run_context.next_chars));
}

// Classifies `text` against a set of marker strings.
ListMarkerForm ClassifyUnorderedMarker(
    std::string_view text,
    base::span<const std::string_view> markers,
    const TextRunContext& run_context) {
  for (std::string_view marker : markers) {
    if (!text.starts_with(marker)) {
      continue;
    }
    // A run containing only a marker is a standalone marker if the item text
    // follows in the next run on the same line. Otherwise, it is not a list
    // marker (e.g. a marker used decoratively or followed by more markers).
    if (text.size() == marker.size()) {
      if (IsStandaloneMarkerFollowedByText(run_context)) {
        return ListMarkerForm::kStandalone;
      }
      return ListMarkerForm::kNone;
    }
    // If the run text is a list marker, followed by a space and then text,
    // it is a combined list marker and text run.
    if (base::IsAsciiWhitespace(text[marker.size()]) &&
        ContainsAlphanumeric(text.substr(marker.size() + 1))) {
      return ListMarkerForm::kCombined;
    }
  }
  return ListMarkerForm::kNone;
}

// Returns the standard Unicode bullet code point for a font-specific list
// marker, or `std::nullopt` if `code_point` in `font_name` is not one. Word's
// level-2 bullet is a Courier 'o' (◦), and its deeper levels use Wingdings.
// Set `allow_nested_only` when checking nested markers or naming a marker.
std::optional<uint32_t> GetFontBulletCodePoint(uint32_t code_point,
                                               std::string_view font_name,
                                               bool allow_nested_only) {
  const std::string lower_font_name = base::ToLowerASCII(font_name);
  // Courier is a text font, so only 'o' counts as a possible bullet point.
  if (allow_nested_only && code_point == 'o' &&
      lower_font_name.contains(kCourierFontSubstring)) {
    return 0x25E6;  // ◦
  }
  if (lower_font_name.contains(kWingdingsFontSubstring)) {
    // The low byte normalizes the private-use (U+F0xx), Latin-1 and ASCII
    // encodings. Glyphs missing from the map are often icons (e.g. ✉ or ☎).
    const auto it = kWingdingsBulletMap.find(code_point & 0xFF);
    if (it != kWingdingsBulletMap.end()) {
      return it->second;
    }
    // Word's nested markers can be any Wingdings glyph, so uncommon ones are
    // shown as ▪.
    if (allow_nested_only) {
      return kSquareBulletCodePoint;
    }
  }
  // Symbol's other glyphs, such as Greek letters and math operators, are not
  // bullets.
  if (lower_font_name.contains(kSymbolFontSubstring) &&
      (code_point == kSymbolLatin1BulletCodePoint ||
       code_point == kSymbolPrivateUseBulletCodePoint)) {
    return kBulletCodePoint;
  }
  return std::nullopt;
}

// Returns the code point of `text` if it is a single non-whitespace character.
std::optional<base_icu::UChar32> GetSingleCharacter(std::string_view text) {
  size_t char_index = 0;
  base_icu::UChar32 code_point;
  if (!base::ReadUnicodeCharacter(text, &char_index, &code_point) ||
      char_index + 1 != text.size() || base::IsUnicodeWhitespace(code_point)) {
    return std::nullopt;
  }
  return code_point;
}

// Returns the code point of `text` if it is a single character followed by
// item text on the same line.
std::optional<base_icu::UChar32> GetStandaloneMarkerCharacter(
    std::string_view text,
    const TextRunContext& run_context) {
  const std::optional<base_icu::UChar32> code_point = GetSingleCharacter(text);
  if (!code_point.has_value() ||
      !IsStandaloneMarkerFollowedByText(run_context)) {
    return std::nullopt;
  }
  return code_point;
}

// Returns the parent list level for a marker at `run_x`, or nullptr if there is
// no shallower list level.
//
// Nested-only markers (such as en dashes) must be indented deeper than their
// parent list to be recognized. For the first item in a sublist, the parent is
// the innermost list level. For subsequent sibling items at the same sublist
// level, the innermost list shares the marker's x-coordinate, so scanning
// backwards locates the enclosing parent level.
const ListLevel* GetParentListLevel(base::span<const ListLevel> list_levels,
                                    float run_x) {
  for (const ListLevel& list_level : std::views::reverse(list_levels)) {
    if (run_x > list_level.marker_x + kListIndentThreshold) {
      return &list_level;
    }
  }
  return nullptr;
}

// Returns the last marker of the list that a marker at `run_x` would join. This
// is the innermost list whose markers are in the same column as `run_x`.
//
// Returns std::nullopt if no list is in that column, or if that list is
// unordered.
base::optional_ref<const OrderedMarker> GetAlignedListMarker(
    base::span<const ListLevel> list_levels,
    float run_x) {
  for (const ListLevel& list_level : std::views::reverse(list_levels)) {
    if (std::abs(run_x - list_level.marker_x) <= kListIndentThreshold) {
      return list_level.last_ordered_marker;
    }
  }
  return std::nullopt;
}

// Classifies `text` as a marker used only for nested list levels, without
// checking its indentation.
ListMarkerForm ClassifyNestedOnlyMarker(std::string_view text,
                                        const TextRunContext& run_context) {
  if (text.empty()) {
    return ListMarkerForm::kNone;
  }

  // LaTeX nested markers (itemize levels 2–4: en dash, asterisk, middle dot).
  const ListMarkerForm nested_marker_form =
      ClassifyUnorderedMarker(text, kNestedOnlyListMarkers, run_context);
  if (nested_marker_form != ListMarkerForm::kNone) {
    return nested_marker_form;
  }

  // Word's remaining nested markers are standalone single non-whitespace
  // characters. Combined "o text" is never accepted because 'o' is also a word.
  const std::optional<base_icu::UChar32> code_point =
      GetStandaloneMarkerCharacter(text, run_context);
  if (code_point.has_value() &&
      GetFontBulletCodePoint(*code_point, run_context.run->style.font_name,
                             /*allow_nested_only=*/true)
          .has_value()) {
    return ListMarkerForm::kStandalone;
  }
  return ListMarkerForm::kNone;
}

// Returns the ASCII lowercase letters at the start of `text`.
std::string_view GetLeadingLowercaseLetters(std::string_view text) {
  size_t end = 0;
  while (end < text.size() && base::IsAsciiLower(text[end])) {
    ++end;
  }
  return text.substr(0, end);
}

// Returns the ordered marker for lowercase `letters`: a Roman numeral, or the
// first letter's position in the alphabet. The caller sets `parenthesized`.
//
// "i", "v" and "x" are both, so they follow the style of `list_marker`, the
// last marker of the list they would join. Without a lettered or Roman list,
// only "i" is a Roman numeral.
OrderedMarker GetLetterMarker(
    std::string_view letters,
    base::optional_ref<const OrderedMarker> list_marker) {
  const OrderedMarker letter_marker = {
      .value = letters.front() - 'a' + 1,
      .type = {.counter_style = OrderedMarkerType::CounterStyle::kLowerAlpha}};
  const std::optional<int> roman_value = ParseRomanNumeral(letters);
  if (!roman_value.has_value()) {
    return letter_marker;
  }

  const OrderedMarker roman_marker = {
      .value = *roman_value,
      .type = {.counter_style = OrderedMarkerType::CounterStyle::kLowerRoman}};
  // Letter markers are one letter, so longer numerals such as "iv" are Roman.
  if (letters.size() > 1) {
    return roman_marker;
  }

  // "i", "v" and "x" are the only single letters that are also supported Roman
  // numerals.
  CHECK(letters == "i" || letters == "v" || letters == "x");

  // A lone "i", "v" or "x" takes the style of the lettered or Roman list it
  // joins, e.g. "i" after "h" is a letter, and "v" after "iv" is Roman.
  if (list_marker.has_value()) {
    switch (list_marker->type.counter_style) {
      case OrderedMarkerType::CounterStyle::kLowerRoman:
        return roman_marker;
      case OrderedMarkerType::CounterStyle::kLowerAlpha:
        return letter_marker;
      case OrderedMarkerType::CounterStyle::kDecimal:
        break;
    }
  }
  // Otherwise, the marker likely starts a new list. Lists usually start at
  // their first item, which "i" is as a Roman numeral.
  //
  // "v" and "x" would start partway through either kind of list, so they're
  // read as letters. If this guess doesn't confirm a list,
  // `CheckOrderedMarkerInEitherStyle()` tries the other style.
  return letters == "i" ? roman_marker : letter_marker;
}

// Classifies `run_context` as an ordered list marker: 1-3 digits, a single
// ASCII lowercase letter, or a lowercase Roman numeral up to
// `kMaxRomanNumeralValue`, followed by one of `kOrderedMarkerDelimiters` (e.g.
// "1.", "12)", "a.", "iv.") or wrapped in parentheses (e.g. "(1)", "(a)",
// "(iv)"). On a match, returns `ordered_marker` set to the marker's type and
// value (the number, the letter's position in the alphabet, or the Roman
// numeral's value), and form `kStandalone` if the marker is alone in its run
// with item text in the next run on the same line, or `kCombined` if
// whitespace and item text follow it in the same run. Otherwise, returns form
// `kNone` with no `ordered_marker`, e.g. for years ("2023.", "(2020)"),
// decimals ("1.5"), abbreviations ("e.g."), or a marker with no item text after
// it.
//
// `list_marker` is the last marker of the list the run would join. See
// `GetLetterMarker()` for how it settles "i", "v" and "x".
ListMarkerKind ClassifyOrderedMarker(
    const TextRunContext& run_context,
    base::optional_ref<const OrderedMarker> list_marker) {
  const std::string text = GetTrimmedText(run_context.chars);
  // TODO(crbug.com/525509231): Support uppercase markers (e.g. "B)").
  const bool is_parenthesized = text.starts_with('(');
  const size_t value_start = is_parenthesized ? 1 : 0;
  size_t i = value_start;
  while (i < text.size() && base::IsAsciiDigit(text[i])) {
    ++i;
  }
  const size_t digit_count = i - value_start;
  if (digit_count > kMaxOrderedMarkerDigits) {
    return {};
  }
  OrderedMarker marker;
  if (digit_count > 0) {
    if (!base::StringToInt(text.substr(value_start, digit_count),
                           &marker.value)) {
      return {};
    }
    marker.type.counter_style = OrderedMarkerType::CounterStyle::kDecimal;
  } else if (i < text.size() && base::IsAsciiLower(text[i])) {
    const std::string_view letters =
        GetLeadingLowercaseLetters(std::string_view(text).substr(i));
    marker = GetLetterMarker(letters, list_marker);
    i += marker.type.counter_style ==
                 OrderedMarkerType::CounterStyle::kLowerRoman
             ? letters.size()
             : 1;
  } else {
    return {};
  }
  marker.type.parenthesized = is_parenthesized;
  // The marker ends at the first whitespace, or at the end of a standalone run.
  // This also rejects decimals such as "1.5".
  const size_t marker_size =
      std::min(text.find_first_of(base::kWhitespaceASCII), text.size());
  const std::string delimiter = text.substr(i, marker_size - i);
  if (is_parenthesized
          ? delimiter != ")"
          : !std::ranges::contains(kOrderedMarkerDelimiters, delimiter)) {
    return {};
  }
  // A run containing only the marker is a standalone marker if the item text
  // follows in the next run on the same line.
  if (marker_size == text.size()) {
    if (!IsStandaloneMarkerFollowedByText(run_context)) {
      return {};
    }
    return {.form = ListMarkerForm::kStandalone, .ordered_marker = marker};
  }
  // Otherwise, it is a combined run if item text follows the marker.
  if (!ContainsAlphanumeric(text.substr(marker_size))) {
    return {};
  }
  return {.form = ListMarkerForm::kCombined, .ordered_marker = marker};
}

// Returns whether `run_context` starts with an ordered marker of `level`'s
// type, or a decimal marker if `level` is unordered. Markers of other types,
// such as "(2)" in a "1." item, may be wrapped item text.
bool StartsWithOrderedMarkerOfLevelType(const TextRunContext& run_context,
                                        const ListLevel& level) {
  const ListMarkerKind kind =
      ClassifyOrderedMarker(run_context, level.last_ordered_marker);
  if (kind.form == ListMarkerForm::kNone) {
    return false;
  }
  return kind.ordered_marker->type ==
         level.last_ordered_marker.value_or(OrderedMarker()).type;
}

// Records Accessibility.PdfHeuristics.OrderedListLookaheadLines unless it was
// already recorded for `marker_run_index` or a later run.
// `BuildPageTree()` and `BuildTableCellContents()` classify runs in index
// order, but a cell's runs can be checked twice (once to decide whether it
// needs `kParagraph` blocks, then again while building them).
void RecordOrderedListLookaheadLines(
    size_t marker_run_index,
    size_t lines,
    std::optional<size_t>& last_recorded_run_index) {
  if (last_recorded_run_index.has_value() &&
      marker_run_index <= last_recorded_run_index.value()) {
    return;
  }
  last_recorded_run_index = marker_run_index;
  base::UmaHistogramExactLinear(
      "Accessibility.PdfHeuristics.OrderedListLookaheadLines", lines,
      kOrderedListLookaheadLinesHistogramMax);
}

// Returns whether `run_context` starts with a list marker indented past
// `marker_x`, but not past the nesting limit, i.e. the first item of a sublist
// under the marker's item. `ordered_kind` is the run's
// `ClassifyOrderedMarker()` result.
bool StartsIndentedSublist(const TextRunContext& run_context,
                           const ListMarkerKind& ordered_kind,
                           float marker_x) {
  const float run_x = run_context.run->bounds.x();
  if (run_x <= marker_x + kListIndentThreshold) {
    return false;
  }
  ListMarkerForm form = ordered_kind.form;
  if (form == ListMarkerForm::kNone) {
    const std::string text = GetTrimmedText(run_context.chars);
    form = ClassifyUnorderedMarker(text, kUnorderedListMarkers, run_context);
    if (form == ListMarkerForm::kNone) {
      form = ClassifyNestedOnlyMarker(text, run_context);
    }
  }
  if (form == ListMarkerForm::kNone) {
    return false;
  }
  const float max_nest = GetMaxListNestingIndent(run_context, form);
  return run_x <= marker_x + max_nest;
}

// Returns the right edge of the visual line starting at `run_index`, staying
// within its table cell if one is active.
float GetLineRightEdgeInScope(const PageLayoutData& layout, size_t run_index) {
  if (!layout.active_cell_text_run_indices.empty()) {
    const base::span<const size_t> cell_runs =
        layout.active_cell_text_run_indices;
    const auto it = std::ranges::lower_bound(cell_runs, run_index);
    CHECK(it != cell_runs.end() && *it == run_index);
    return GetLineRightEdgeForSubset(
        layout.text_runs,
        cell_runs.subspan(static_cast<size_t>(it - cell_runs.begin())));
  }
  return GetLineRightEdge(layout.text_runs, run_index);
}

// Checks whether the first line after the marker run at `marker_run_index`
// that starts with an ordered marker of the same type continues
// `marker_kind`'s numbering in the same column, within
// `kMaxOrderedListLookaheadLines` lines.
OrderedListCheck IsOrderedListStartConfirmed(
    const ListMarkerContext& context,
    size_t marker_run_index,
    const ListMarkerKind& marker_kind) {
  CHECK(marker_kind.ordered_marker.has_value());
  const PageLayoutData& layout = *context.layout;
  const HeuristicPageProperties& page_properties = *context.page_properties;
  const float marker_x = layout.text_runs[marker_run_index].bounds.x();
  const bool in_table_cell = !layout.active_cell_text_run_indices.empty();

  // Start after the item text run, which follows a standalone marker.
  // `GetNeighborRunIndices()` stays within the cell for a table run and stops
  // at table boundaries for a page run.
  size_t prev_run_index = marker_run_index;
  std::optional<size_t> run_index =
      GetNeighborRunIndices(layout, marker_run_index).next;
  if (marker_kind.form == ListMarkerForm::kStandalone &&
      run_index.has_value()) {
    prev_run_index = *run_index;
    run_index = GetNeighborRunIndices(layout, *run_index).next;
  }
  size_t lines_count = 0;
  for (; run_index.has_value();
       prev_run_index = *run_index,
       run_index = GetNeighborRunIndices(layout, *run_index).next) {
    const chrome_pdf::AccessibilityTextRunInfo& prev_run =
        layout.text_runs[prev_run_index];
    const chrome_pdf::AccessibilityTextRunInfo& run =
        layout.text_runs[*run_index];
    if (AreRunsOnSameLine(prev_run, run)) {
      continue;
    }
    const TextRunContext run_context = GetTextRunContext(layout, *run_index);
    // Only a line in the marker's column joins its list, so an indented "(i)"
    // under "(a)" is read as a Roman numeral, not the letter "i".
    const bool is_aligned =
        std::abs(run.bounds.x() - marker_x) <= kListIndentThreshold;
    const ListMarkerKind next_marker_kind = ClassifyOrderedMarker(
        run_context, is_aligned ? marker_kind.ordered_marker : std::nullopt);
    // Markers of another type (e.g. "(1)" sub-items in a "1." list) are
    // scanned past like item text.
    if (next_marker_kind.form != ListMarkerForm::kNone &&
        next_marker_kind.ordered_marker->type ==
            marker_kind.ordered_marker->type) {
      if (!is_aligned || next_marker_kind.ordered_marker->value !=
                             marker_kind.ordered_marker->value + 1) {
        return {};
      }
      return {.kind = marker_kind, .lookahead_lines = lines_count};
    }
    // A paragraph gap right after the marker's line suggests a numbered
    // heading followed by body text (e.g. "1. Introduction"), except when a
    // sublist follows the gap (e.g. "81. Notify the board of:" before indented
    // bullets).
    if (lines_count == 0 &&
        BreakParagraphByLineSpacing(
            GetTextRunContext(layout, prev_run_index),
            page_properties.paragraph_spacing_threshold) &&
        !StartsIndentedSublist(run_context, next_marker_kind, marker_x)) {
      return {};
    }
    // A heading-styled line ends the candidate list on the page. Table cells
    // don't have headings, so bold or colored cell text doesn't stop lookahead.
    if (!in_table_cell && ClassifyHeading(run_context, page_properties) !=
                              HeadingClassifier::kNone) {
      return {};
    }
    if (++lines_count > kMaxOrderedListLookaheadLines) {
      return {.lookahead_lines = kOrderedListLookaheadLinesHistogramMax};
    }
  }
  return {};
}

// Checks whether `ordered_kind`, the ordered marker of the run at `run_index`,
// is next in sequence in the list it joins, or starts a new list that the next
// marker confirms.
OrderedListCheck ContinuesOrConfirmsOrderedList(
    const ListMarkerContext& context,
    size_t run_index,
    const ListMarkerKind& ordered_kind) {
  CHECK(ordered_kind.ordered_marker.has_value());
  const PageLayoutData& layout = *context.layout;
  const HeuristicPageProperties& page_properties = *context.page_properties;
  const base::span<const ListLevel> list_levels = context.list_levels;
  const TextRunContext run_context = GetTextRunContext(layout, run_index);
  const float max_nest =
      GetMaxListNestingIndent(run_context, ordered_kind.form);
  const ListPlacement placement =
      GetListPlacement(list_levels, run_context.run->bounds.x(), max_nest,
                       ordered_kind.ordered_marker);

  const int value = ordered_kind.ordered_marker->value;
  if (placement.kind == ListPlacementKind::kExistingLevel) {
    // Continuing a list requires the next number or letter in sequence.
    if (list_levels[placement.level_index].last_ordered_marker->value !=
        value - 1) {
      return {};
    }
    return {.kind = ordered_kind};
  }
  // A new list may start at any positive number (e.g. when it resumes on a
  // new page). "0." is excluded because table decimals such as "0.98" are
  // often split into "0." and "98" runs. Heading-styled numbering (e.g. a
  // bold "1. Introduction") cannot start a page list, though table cells don't
  // have headings so bold or colored cell lists are still allowed.
  const bool in_table_cell = !layout.active_cell_text_run_indices.empty();
  if (value < 1 ||
      (!in_table_cell && ClassifyHeading(run_context, page_properties) !=
                             HeadingClassifier::kNone)) {
    return {};
  }
  return IsOrderedListStartConfirmed(context, run_index, ordered_kind);
}

// Checks `ordered_kind` with `ContinuesOrConfirmsOrderedList()`, then tries the
// other style if it doesn't match. A lone "i", "v" or "x" may be read in the
// wrong style, e.g. letter "i" at the top of a page that continues an "h." list
// from the previous page.
//
// Keeps the first check's lookahead if neither style matches.
OrderedListCheck CheckOrderedMarkerInEitherStyle(
    const ListMarkerContext& context,
    size_t run_index,
    const ListMarkerKind& ordered_kind) {
  const PageLayoutData& layout = *context.layout;
  const OrderedListCheck check =
      ContinuesOrConfirmsOrderedList(context, run_index, ordered_kind);
  const OrderedMarkerType::CounterStyle counter_style =
      ordered_kind.ordered_marker->type.counter_style;
  if (check.kind.form != ListMarkerForm::kNone ||
      counter_style == OrderedMarkerType::CounterStyle::kDecimal) {
    return check;
  }
  const OrderedMarker other_style_marker = {
      .type = {.counter_style =
                   counter_style == OrderedMarkerType::CounterStyle::kLowerRoman
                       ? OrderedMarkerType::CounterStyle::kLowerAlpha
                       : OrderedMarkerType::CounterStyle::kLowerRoman}};
  const ListMarkerKind other_kind = ClassifyOrderedMarker(
      GetTextRunContext(layout, run_index), other_style_marker);
  // Changing the style keeps the same marker text, so it still matches.
  CHECK(other_kind.ordered_marker.has_value());
  if (other_kind.ordered_marker->type == ordered_kind.ordered_marker->type) {
    return check;
  }
  const OrderedListCheck other_check =
      ContinuesOrConfirmsOrderedList(context, run_index, other_kind);
  return other_check.kind.form != ListMarkerForm::kNone ? other_check : check;
}

// Records end metrics for `level`. `level.item_char_counts` must include its
// last item.
void RecordListEndMetrics(const ListLevel& level,
                          ListEndReason reason,
                          bool is_top_level) {
  CHECK_EQ(level.item_char_counts.size(), level.list->child_ids.size());
  base::UmaHistogramCounts100(
      base::StrCat(
          {"Accessibility.PdfHeuristics.", is_top_level ? "TopLevel" : "Nested",
           level.last_ordered_marker.has_value() ? "Ordered" : "Unordered",
           "ListItemCount"}),
      level.list->child_ids.size());
  base::UmaHistogramEnumeration("Accessibility.PdfHeuristics.ListEndReason",
                                reason);

  if (level.item_char_counts.size() >= 2) {
    std::vector<size_t> others = level.item_char_counts;
    // Exclude the last item from the median so it can't skew the baseline it
    // is compared against.
    const size_t last = others.back();
    others.pop_back();
    std::ranges::sort(others);
    const size_t median = others[others.size() / 2];
    if (median > 0) {
      base::UmaHistogramCounts1000(
          "Accessibility.PdfHeuristics.ListLastItemLengthRatio",
          base::ClampRound(100.0 * last / median));
    }
  }

  if (is_top_level) {
    base::UmaHistogramExactLinear(
        "Accessibility.PdfHeuristics.ListMaxNestingDepth",
        level.max_nesting_depth, kListMaxNestingDepthHistogramMax);
  }
}

}  // namespace

float GetMaxListNestingIndent(const TextRunContext& run_context,
                              ListMarkerForm form) {
  float font_size = run_context.run->style.font_size;
  if (form == ListMarkerForm::kStandalone) {
    CHECK(run_context.next_run);
    font_size = run_context.next_run->style.font_size;
  }
  return kMaxListNestingIndentEm * PointsToPixels(font_size);
}

ListPlacement GetListPlacement(
    base::span<const ListLevel> levels,
    float x,
    float max_nest,
    base::optional_ref<const OrderedMarker> ordered_marker) {
  if (levels.empty() || x > levels.back().marker_x + max_nest) {
    return {.kind = ListPlacementKind::kNewList};
  }

  const ListLevel& last = levels.back();
  if (x > last.marker_x + kListIndentThreshold && last.last_item) {
    return {.kind = ListPlacementKind::kNested,
            .level_index = levels.size() - 1};
  }

  size_t target_level = levels.size() - 1;
  while (target_level > 0 &&
         x < levels[target_level].marker_x - kListIndentThreshold) {
    --target_level;
  }

  // A marker can't join a level of another type (e.g. ordered vs. unordered,
  // or "(1)" vs. "1."), so start a new list at the same depth instead: a new
  // top-level list, or a new sublist in the parent level's last item.
  const std::optional<OrderedMarker>& level_ordered_marker =
      levels[target_level].last_ordered_marker;
  const bool different_list_kind =
      level_ordered_marker.has_value() != ordered_marker.has_value();
  const bool different_ordered_type =
      ordered_marker.has_value() && level_ordered_marker.has_value() &&
      level_ordered_marker->type != ordered_marker->type;
  if (different_list_kind || different_ordered_type) {
    if (target_level == 0) {
      return {.kind = ListPlacementKind::kNewList};
    }
    return {.kind = ListPlacementKind::kNested,
            .level_index = target_level - 1};
  }

  return {.kind = ListPlacementKind::kExistingLevel,
          .level_index = target_level};
}

ListMarkerKind ClassifyListMarker(
    const ListMarkerContext& context,
    size_t run_index,
    std::optional<size_t>& last_recorded_lookahead_run_index) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  const PageLayoutData& layout = *context.layout;
  const base::span<const ListLevel> list_levels = context.list_levels;
  const TextRunContext run_context = GetTextRunContext(layout, run_index);
  if (!IsLeftToRightRun(*run_context.run)) {
    return {};
  }

  const std::string text = GetTrimmedText(run_context.chars);
  const ListMarkerForm unordered_form =
      ClassifyUnorderedMarker(text, kUnorderedListMarkers, run_context);
  if (unordered_form != ListMarkerForm::kNone) {
    return {.form = unordered_form};
  }

  // Wingdings and Symbol bullets are often extracted as letters (e.g. Wingdings
  // 'l' for ●), so they count as markers only when standalone.
  const std::optional<base_icu::UChar32> code_point =
      GetStandaloneMarkerCharacter(text, run_context);
  if (code_point.has_value() &&
      GetFontBulletCodePoint(*code_point, run_context.run->style.font_name,
                             /*allow_nested_only=*/false)
          .has_value()) {
    return {.form = ListMarkerForm::kStandalone};
  }

  // Nested-only markers require an enclosing list level and must start right of
  // the parent item's text, so a wrapped line that begins with punctuation such
  // as "–" stays in the item.
  const float run_x = run_context.run->bounds.x();
  const ListLevel* parent = GetParentListLevel(list_levels, run_x);
  if (parent && run_x > parent->item_text_x + kListIndentThreshold) {
    const ListMarkerForm nested_form =
        ClassifyNestedOnlyMarker(text, run_context);
    if (nested_form != ListMarkerForm::kNone) {
      const float max_nest = GetMaxListNestingIndent(run_context, nested_form);
      if (run_x <= parent->marker_x + max_nest) {
        return {.form = nested_form, .nested_only = true};
      }
    }
  }

  const ListMarkerKind ordered_kind = ClassifyOrderedMarker(
      run_context, GetAlignedListMarker(list_levels, run_x));
  if (ordered_kind.form == ListMarkerForm::kNone) {
    return {};
  }

  const OrderedListCheck check =
      CheckOrderedMarkerInEitherStyle(context, run_index, ordered_kind);
  if (check.lookahead_lines.has_value()) {
    RecordOrderedListLookaheadLines(run_index, *check.lookahead_lines,
                                    last_recorded_lookahead_run_index);
  }
  return check.kind;
}

ListMarkerPrefix GetListMarkerPrefix(
    base::span<const chrome_pdf::AccessibilityCharInfo> chars) {
  ListMarkerPrefix prefix;
  size_t prefix_char_count = 0;
  // Skip leading whitespace before the marker.
  while (prefix_char_count < chars.size() &&
         IsWhitespace(chars[prefix_char_count])) {
    ++prefix_char_count;
  }
  // Record the marker chars' width and skip them. Combined markers are always
  // followed by whitespace (e.g. "• Item", "12. Item").
  while (prefix_char_count < chars.size() &&
         !IsWhitespace(chars[prefix_char_count])) {
    prefix.marker_width +=
        static_cast<float>(chars[prefix_char_count].char_width);
    ++prefix_char_count;
  }
  // Skip trailing whitespace between the marker and the item text.
  while (prefix_char_count < chars.size() &&
         IsWhitespace(chars[prefix_char_count])) {
    ++prefix_char_count;
  }
  prefix.char_count = prefix_char_count;
  return prefix;
}

std::string GetListMarkerName(const TextRunContext& run_context,
                              const ListMarkerKind& kind) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  if (kind.ordered_marker.has_value()) {
    // A combined run's marker ends at the first whitespace.
    const std::string text = GetTrimmedText(run_context.chars);
    const size_t first_whitespace = text.find_first_of(base::kWhitespaceASCII);
    return base::StrCat(
        {std::string_view(text).substr(0, first_whitespace), " "});
  }
  for (const auto& char_info : run_context.chars) {
    if (IsWhitespace(char_info)) {
      continue;
    }
    uint32_t code_point = char_info.unicode_character;
    if (const auto font_bullet =
            GetFontBulletCodePoint(code_point, run_context.run->style.font_name,
                                   /*allow_nested_only=*/true);
        font_bullet.has_value()) {
      code_point = *font_bullet;
    } else if (const auto it = kPrivateUseBulletMap.find(code_point);
               it != kPrivateUseBulletMap.end()) {
      code_point = it->second;
    }
    std::string name;
    base::WriteUnicodeCharacter(static_cast<base_icu::UChar32>(code_point),
                                &name);
    // Without the space, the marker and item text concatenate into a single
    // token (e.g. "•Item"), preventing word-by-word navigation from separating
    // them and causing speech synthesis to run them together without a pause.
    name += ' ';
    return name;
  }
  // Only called for runs that `ClassifyListMarker()` matched, whose trimmed
  // text starts with a non-whitespace marker, so `chars` always contains a
  // non-whitespace character.
  NOTREACHED();
}

float GetCharsWidth(base::span<const chrome_pdf::AccessibilityCharInfo> chars) {
  float width = 0.0f;
  for (const auto& char_info : chars) {
    width += static_cast<float>(char_info.char_width);
  }
  return width;
}

void TrimTextRunPrefix(size_t prefix_char_count,
                       float prefix_width,
                       chrome_pdf::AccessibilityTextRunInfo& text_run) {
  CHECK_LE(prefix_char_count, text_run.len);
  text_run.start_index += prefix_char_count;
  text_run.len -= prefix_char_count;
  text_run.bounds.Inset(gfx::InsetsF().set_left(prefix_width));
}

bool BreakAtListBoundary(
    const ListMarkerContext& context,
    size_t next_run_index,
    const ui::AXNodeData* block_node,
    std::optional<size_t>& last_recorded_lookahead_run_index) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  CHECK(block_node);
  const PageLayoutData& layout = *context.layout;
  const HeuristicPageProperties& page_properties = *context.page_properties;
  const base::span<const ListLevel> list_levels = context.list_levels;
  const ListMarkerKind kind = ClassifyListMarker(
      context, next_run_index, last_recorded_lookahead_run_index);
  if (kind.form != ListMarkerForm::kNone) {
    return true;
  }
  // The remaining checks only apply when continuing a list item.
  if (block_node->role != ax::mojom::Role::kListItem || list_levels.empty()) {
    return false;
  }
  // Keep out-of-sequence ordered markers from being absorbed as wrapped text.
  const TextRunContext next_run_context =
      GetTextRunContext(layout, next_run_index);
  const ListLevel& level = list_levels.back();
  if (StartsWithOrderedMarkerOfLevelType(next_run_context, level)) {
    return true;
  }
  // A heading-styled line ends an ordered list on the page. Table cells don't
  // have headings, so bold or colored cell text doesn't break a cell list.
  if (level.last_ordered_marker.has_value() &&
      layout.active_cell_text_run_indices.empty() &&
      ClassifyHeading(next_run_context, page_properties) !=
          HeadingClassifier::kNone) {
    return true;
  }
  const float next_x = next_run_context.run->bounds.x();
  const std::optional<size_t> prev_run_index =
      GetNeighborRunIndices(layout, next_run_index).previous;
  CHECK(prev_run_index.has_value());
  const chrome_pdf::AccessibilityTextRunInfo& prev_line_run =
      GetRunSkippingSmallRaisedRun(GetTextRunContext(layout, *prev_run_index));
  const float font_size_px = PointsToPixels(prev_line_run.style.font_size);
  const bool prev_line_ends_short =
      prev_line_run.bounds.right() <
      GetLineRightEdgeInScope(layout, next_run_index) -
          kWrapRightEdgeToleranceEm * font_size_px;
  if (next_x >= level.marker_x - kListIndentThreshold) {
    // A line indented past both wrap columns (the marker and the item text)
    // after a short line starts a first-line-indented paragraph.
    return prev_line_ends_short &&
           next_x > std::max(level.marker_x, level.item_text_x) +
                        kListIndentThreshold;
  }
  if (!level.last_ordered_marker.has_value()) {
    return true;
  }
  // Ordered items may wrap back left of an indented number, up to a limit, but
  // only after a line that reached the column's right edge.
  if (next_x < level.marker_x - kMaxFirstLineIndentEm * font_size_px) {
    return true;
  }
  return prev_line_ends_short;
}

void RecordListStartReason(const ListMarkerKind& kind) {
  ListStartReason reason;
  if (kind.ordered_marker.has_value()) {
    // New ordered lists start at 1, "a" or "i", or above that when resuming
    // numbering (e.g. on a new page); see `ClassifyListMarker()`.
    const bool starts_at_one = kind.ordered_marker->value == 1;
    switch (kind.ordered_marker->type.counter_style) {
      case OrderedMarkerType::CounterStyle::kDecimal:
        reason = starts_at_one ? ListStartReason::kDecimalStartsAtOne
                               : ListStartReason::kDecimalStartsAboveOne;
        break;
      case OrderedMarkerType::CounterStyle::kLowerAlpha:
        reason = starts_at_one ? ListStartReason::kLowerAlphaStartsAtA
                               : ListStartReason::kLowerAlphaStartsAboveA;
        break;
      case OrderedMarkerType::CounterStyle::kLowerRoman:
        reason = starts_at_one ? ListStartReason::kLowerRomanStartsAtI
                               : ListStartReason::kLowerRomanStartsAboveI;
        break;
    }
  } else if (kind.nested_only) {
    reason = ListStartReason::kNestedOnlyMarker;
  } else {
    reason = ListStartReason::kUnorderedMarker;
  }
  base::UmaHistogramEnumeration("Accessibility.PdfHeuristics.ListStartReason",
                                reason);
}

ListEndReason GetNonMarkerListEndReason(const TextRunContext& run_context,
                                        const ListLevel& innermost) {
  if (StartsWithOrderedMarkerOfLevelType(run_context, innermost)) {
    return ListEndReason::kOutOfSequenceMarker;
  }
  if (run_context.run->bounds.x() < innermost.marker_x - kListIndentThreshold) {
    return ListEndReason::kOutdent;
  }
  return ListEndReason::kParagraph;
}

void AddLastItemCharCount(ListLevel& level, size_t end_char_index) {
  CHECK_GE(end_char_index, level.last_item_start_char_index);
  level.item_char_counts.push_back(end_char_index -
                                   level.last_item_start_char_index);
}

void PopListLevels(std::vector<ListLevel>& levels,
                   size_t levels_to_keep,
                   ListEndReason reason) {
  CHECK_LE(levels_to_keep, levels.size());
  for (size_t i = levels_to_keep; i < levels.size(); ++i) {
    RecordListEndMetrics(levels[i], reason, /*is_top_level=*/i == 0);
  }
  levels.resize(levels_to_keep);
}

void UnionListLevelBounds(base::span<const ListLevel> list_levels,
                          const ui::AXNodeData* block_node) {
  for (const ListLevel& list_level : list_levels) {
    list_level.list->relative_bounds.bounds.Union(
        block_node->relative_bounds.bounds);
    if (list_level.last_item && list_level.last_item != block_node) {
      list_level.last_item->relative_bounds.bounds.Union(
          block_node->relative_bounds.bounds);
    }
  }
}

}  // namespace pdf
