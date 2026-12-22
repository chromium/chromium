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
#include <iterator>
#include <numeric>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/extend.h"
#include "base/containers/fixed_flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/raw_span.h"
#include "base/metrics/histogram.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/timer/elapsed_timer.h"
#include "base/types/expected.h"
#include "base/types/optional_ref.h"
#include "components/pdf/renderer/pdf_accessibility_metrics.h"
#include "components/pdf/renderer/pdf_accessibility_run_geometry.h"
#include "components/pdf/renderer/pdf_accessibility_table_detector.h"
#include "components/pdf/renderer/pdf_accessibility_text_utils.h"
#include "components/pdf/renderer/pdf_accessibility_tree_builder.h"
#include "pdf/accessibility_structs.h"
#include "pdf/pdf_features.h"
#include "printing/units.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#include "third_party/icu/source/common/unicode/uscript.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/gfx/geometry/insets_f.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"

namespace pdf {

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

namespace {

// Histogram range parameters for recording heading-to-body font size ratios
// (ratio * 100).
constexpr int kHeadingToBodySizeRatioMin = 100;
constexpr int kHeadingToBodySizeRatioMax = 500;
// 42 buckets from 100 to 500 gives a step size of 10 units
// ((500 - 100) / (42 - 2) = 10), resulting in 10-unit wide linear buckets:
constexpr size_t kHeadingToBodySizeRatioBucketCount = 42;

// Don't try to apply font size thresholds to automatically identify headings
// if the median font size is not at least this many points.
constexpr float kMinimumFontSize = 5.0f;

// Font sizes within this threshold of each other are considered equivalent for
// heading levels.
constexpr float kFontSizeWiggleRoom = 1.0f;

// Don't try to apply paragraph break thresholds to automatically identify
// paragraph breaks if the median line break is not at least this many points.
constexpr float kMinimumLineSpacing = 5.0f;

// Ratio between the font size of one text run and the median on the page
// for that text run to be considered to be a heading instead of normal text.
constexpr float kHeadingFontSizeRatio = 1.2f;

// Ratio between the largest heading candidate font size and the median font
// size on the page for it to be considered an H1 instead of H2.
constexpr float kH1MinFontSizeRatio = 1.7f;

// Character count threshold below which a page is considered sparse (such as a
// cover page or slide) when selecting the median font size.
constexpr uint64_t kSparsePageCharCountThreshold = 250;

// On a sparse page, the second most frequent font size must account for at
// least this share of the page's characters to be chosen as the median.
constexpr float kSparsePageMinSecondFontSizeRatio = 0.1f;

// On a text-dense page, the second most frequent font size must have at least
// this many characters relative to the most frequent size to be chosen as the
// median.
constexpr float kSimilarFontSizeCharCountRatio = 0.4f;

// Ratio between the line spacing between two lines and the median on the
// page for that line spacing to be considered a paragraph break.
constexpr float kParagraphLineSpacingRatio = 1.2f;

// The default heading level used when the run is determined to be a heading.
constexpr int kDefaultHeadingLevel = 2;

// The largest heading level used when the run is determined to be a heading due
// to a combination of its font size and other styling, instead of just size.
constexpr int kLargestStyledHeadingLevel = 3;

// The largest heading level allowed (corresponds to <h1>).
constexpr int kLargestHeadingLevel = 1;

// The smallest heading level allowed (corresponds to <h6>).
constexpr int kSmallestHeadingLevel = 6;

// Font weight for semi-bold text. Used to determine if the run could be a
// heading.
constexpr int kSemiBoldWeight = 600;

// Minimum number of uppercase letters required for a standalone text run to be
// considered all-uppercase, filtering out single-letter labels or codes (e.g.
// "(A)", "P", "8B", "R1").
constexpr size_t kMinUppercaseLetterCount = 2;

// Min page height needed to label headers and footers. Page bounds are
// reported in CSS pixels at 96 DPI, so this is just over an inch. A page
// shorter than this is too small for a margin band to mean anything.
constexpr int kMinHeaderFooterPageHeight = 100;

// Margin ratios for header and footer margins. Expressed as a fraction of the
// vertical height of the page.
constexpr float kHeaderMarginRatio = 0.10f;
// Text that seems like a page number gets more leniency in how far up the page
// it can go, whereas text that doesn't seem like page numbers has a smaller
// allowable range on the page.
constexpr float kPageNumberFooterMarginRatio = 0.90f;
constexpr float kNonPageNumberFooterMarginRatio = 0.95f;

// Initial margin ratio for the left and right side margins, expressed as a
// fraction of the page width, before clamping outward to any body text that
// extends closer to the page edges.
constexpr float kSideMarginRatio = 0.085f;

// Largest width, as a fraction of the page width, allowed for text in the
// margins to be considered a page number.
constexpr float kMaxPageNumberWidthRatio = 0.30f;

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

// As defined in ISO 32000-1:2008, section 9.6.4: "Font Subsets".
// For a font subset, the PostScript name shall begin with 6 uppercase letters
// followed by a '+' tag applied by the subsetting application.
constexpr size_t kFontSubsetTagLength = 6;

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

// Indices of the runs just before and after a text run, if any. For a run in a
// table cell, these can be non-sequential page indices rather than `index +- 1`
// because PDFs often emit table rows across columns.
struct NeighborRunIndices {
  std::optional<size_t> previous;
  std::optional<size_t> next;
};

float PointsToPixels(float points) {
  return printing::ConvertUnitFloat(points, printing::kPointsPerInch,
                                    printing::kPixelsPerInch);
}

// Returns whether `heading_level` is in bounds, i.e. whether it corresponds to
// one of <h1> through <h6>.
bool IsValidHeadingLevel(int heading_level) {
  return heading_level >= kLargestHeadingLevel &&
         heading_level <= kSmallestHeadingLevel;
}

template <typename T>
bool IsObjectInTextRun(base::span<const T> objects,
                       uint32_t object_index,
                       size_t text_run_index) {
  return (object_index < objects.size() &&
          objects[object_index].text_run_index <= text_run_index);
}

template <typename T>
bool IsObjectWithRangeInTextRun(const std::vector<T>& objects,
                                uint32_t object_index,
                                size_t text_run_index) {
  return (object_index < objects.size() &&
          objects[object_index].text_range.index <= text_run_index);
}

size_t NormalizeTextRunIndex(uint32_t object_end_text_run_index,
                             size_t current_text_run_index) {
  return std::max<size_t>(
      object_end_text_run_index,
      current_text_run_index ? current_text_run_index - 1 : 0);
}

// Returns the number of uppercase letters in `chars` if `chars` contains no
// lowercase letters, or 0 otherwise.
size_t CountAllUppercaseLetters(
    base::span<const chrome_pdf::AccessibilityCharInfo> chars) {
  size_t uppercase_count = 0;
  for (const auto& char_info : chars) {
    UChar32 c = static_cast<UChar32>(char_info.unicode_character);
    if (u_islower(c)) {
      return 0;
    }
    if (u_isupper(c)) {
      ++uppercase_count;
    }
  }
  return uppercase_count;
}

bool ContainsAlphanumeric(std::string_view text) {
  for (size_t i = 0; i < text.size(); ++i) {
    // `ReadUnicodeCharacter()` advances `i` to the last byte of the code point
    // it decoded, so the loop's `++i` lands on the start of the next code
    // point. It advances `i` even when it fails, so malformed input is skipped
    // rather than decoded again.
    base_icu::UChar32 code_point;
    if (base::ReadUnicodeCharacter(text, &i, &code_point) &&
        u_isalnum(code_point)) {
      return true;
    }
  }
  return false;
}

bool IsUnicodeDigit(std::string_view text, size_t* i) {
  base_icu::UChar32 code_point;
  // `ReadUnicodeCharacter()` advances `i` to the last byte of the code point
  // it decoded, so the loop's `++i` lands on the start of the next code
  // point. It advances `i` even when it fails, so malformed input is skipped
  // rather than decoded again.
  return base::ReadUnicodeCharacter(text, i, &code_point) &&
         u_isdigit(code_point);
}

// Returns whether `text` is a Roman numeral that can be a page number.
// Excludes "I", since the pronoun often appears on its own or at the start or
// end of a line of body text.
bool IsRomanPageNumber(std::string_view text) {
  return text != "I" && ParseRomanNumeral(text).has_value();
}

// Returns whether the first or last word of `text` is a Roman numeral, e.g.
// "Page iv", "iv | Preface" or "- iv -". Words without letters or digits, such
// as dashes, are skipped, and bracket, pipe, and dash wrappers are trimmed
// without stripping list-marker punctuation such as "." or "()".
bool StartsOrEndsWithRomanNumeral(std::string_view text) {
  std::vector<std::string_view> words =
      base::SplitStringPiece(text, base::kWhitespaceASCII,
                             base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  std::erase_if(
      words, [](std::string_view word) { return !ContainsAlphanumeric(word); });
  if (words.empty()) {
    return false;
  }
  for (std::string_view word : {words.front(), words.back()}) {
    word = base::TrimString(word, "[]|-", base::TRIM_ALL);
    if (IsRomanPageNumber(word)) {
      return true;
    }
  }
  return false;
}

// Returns how `text` qualifies as a page number. Leading and trailing
// whitespace is ignored.
PageNumberKind ClassifyPageNumber(std::string_view text,
                                  float run_width,
                                  float max_page_number_width) {
  const std::string_view trimmed =
      base::TrimWhitespaceASCII(text, base::TRIM_ALL);
  if (trimmed.empty()) {
    return PageNumberKind::kNone;
  }

  // Decode once, collecting both facts the classification needs: whether any
  // digit is present, and whether anything other than digits is.
  bool has_digit = false;
  bool has_non_digit = false;
  for (size_t i = 0; i < trimmed.size(); ++i) {
    if (IsUnicodeDigit(trimmed, &i)) {
      has_digit = true;
    } else {
      has_non_digit = true;
    }
    // Both answers are known once one of each has been seen.
    if (has_digit && has_non_digit) {
      break;
    }
  }

  if (!has_digit) {
    if (IsRomanPageNumber(trimmed)) {
      return PageNumberKind::kPureNumber;
    }
    if (!StartsOrEndsWithRomanNumeral(trimmed)) {
      return PageNumberKind::kNone;
    }
  } else if (!has_non_digit) {
    return PageNumberKind::kPureNumber;
  }

  // Narrow text relative to the page width containing a number.
  // Width is measured rather than character count because the rendered
  // footprint of a page number is roughly the same in any language, while the
  // number of characters needed to express it is not.
  bool is_narrow = run_width > 0.0f && run_width <= max_page_number_width;
  return is_narrow ? PageNumberKind::kNarrowWithNumber : PageNumberKind::kNone;
}

// Returns whether a font name indicates a bold, semi-bold, black, or heavy
// heading font style based on delimited font style patterns (e.g. "-bold").
bool IsHeadingFontName(std::string_view font_name) {
  static constexpr std::string_view kHeadingPatterns[] = {
      "-bold",      ",bold",      " bold",     "+bold",      "-semibold",
      ",semibold",  " semibold",  "+semibold", "-demi",      ",demi",
      " demi",      "+demi",      "-black",    ",black",     " black",
      "+black",     "-blk",       ",blk",      " blk",       "+blk",
      "-heavy",     ",heavy",     " heavy",    "+heavy",     "-extrabld",
      ",extrabld",  " extrabld",  "+extrabld", "-ultrabold", ",ultrabold",
      " ultrabold", "+ultrabold",
  };

  std::string lower_font_name = base::ToLowerASCII(font_name);
  for (std::string_view pattern : kHeadingPatterns) {
    if (lower_font_name.contains(pattern)) {
      return true;
    }
  }

  return false;
}

// A distinct font size on the page and the total number of characters drawn at
// that size.
struct FontSizeCharCount {
  float font_size = 0.0f;
  uint32_t char_count = 0;
};

// `font_sizes` holds one entry per text run on the page. Returns the median
// font size of those entries.
float SelectUnweightedMedianFontSize(std::vector<float> font_sizes) {
  CHECK(!features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  CHECK(!font_sizes.empty());
  std::ranges::sort(font_sizes);
  return font_sizes[font_sizes.size() / 2];
}

// `font_size_char_counts` maps each distinct font size on the page (sorted
// ascending) to its total character count. Returns the dominant font size on
// the page weighted by character count.
float SelectMedianFontSize(
    const std::map<float, uint32_t>& font_size_char_counts) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());

  // Track the top two font sizes by character count (`top1` and `top2`), since
  // a title on a sparse page or a table/footnote block on a dense page can
  // outnumber the body text and push the body font size into `top2`.
  uint64_t total_chars = 0;
  FontSizeCharCount top1;
  FontSizeCharCount top2;
  for (const auto& [font_size, char_count] : font_size_char_counts) {
    total_chars += char_count;
    if (char_count >= top1.char_count) {
      top2 = top1;
      top1 = {.font_size = font_size, .char_count = char_count};
    } else if (char_count >= top2.char_count) {
      top2 = {.font_size = font_size, .char_count = char_count};
    }
  }

  // Only consider `top2` if it has enough characters to represent body text
  // rather than a short heading, footnote, or superscript.
  const bool is_sparse_page = total_chars < kSparsePageCharCountThreshold;
  const float min_top2_chars =
      is_sparse_page ? total_chars * kSparsePageMinSecondFontSizeRatio
                     : top1.char_count * kSimilarFontSizeCharCountRatio;
  if (top2.char_count >= min_top2_chars) {
    const auto [smaller_size, larger_size] =
        std::minmax(top1.font_size, top2.font_size);
    // Never select a font size at or below `kMinimumFontSize` when a larger
    // dominant size is present (e.g. leader dots or punctuation runs).
    if (smaller_size <= kMinimumFontSize) {
      return larger_size;
    }
    // On sparse pages, prefer the smaller size so that a dominant title still
    // exceeds the median font size.
    if (is_sparse_page) {
      return smaller_size;
    }
    // On text-dense pages, prefer the larger size (e.g. body text over a table
    // or footnotes) when it falls in the non-H1 heading range relative to the
    // smaller size, so that the body text is not misclassified as headings.
    if (larger_size > smaller_size * kHeadingFontSizeRatio &&
        larger_size < smaller_size * kH1MinFontSizeRatio) {
      return larger_size;
    }
  }

  // Otherwise, default to the single most frequent font size on the page.
  return top1.font_size;
}

void ComputeFontSizes(std::vector<float> font_sizes,
                      const std::map<float, uint32_t>& font_size_char_counts,
                      float* out_heading_font_size_threshold,
                      float* out_median_font_size,
                      std::map<float, int>* out_heading_font_size_mapping) {
  if (font_sizes.size() <= 2) {
    return;
  }

  const float median =
      features::IsPdfAccessibilityHeuristicEnhancementsEnabled()
          ? SelectMedianFontSize(font_size_char_counts)
          : SelectUnweightedMedianFontSize(std::move(font_sizes));
  if (median <= kMinimumFontSize) {
    return;
  }

  *out_median_font_size = median;
  *out_heading_font_size_threshold =
      *out_median_font_size * kHeadingFontSizeRatio;

  if (!features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    return;
  }

  CHECK(out_heading_font_size_mapping->empty());
  // Start at heading level 1 only if the font size is significantly
  // larger than the median.
  float current_cluster_font_size = font_size_char_counts.rbegin()->first;
  bool is_much_larger = current_cluster_font_size >=
                        (*out_median_font_size * kH1MinFontSizeRatio);
  int current_level = is_much_larger ? 1 : 2;
  float min_mapping_font_size = *out_median_font_size;
  // Iterate from the largest font size down to the median font size. The
  // largest font size is compared to itself in the first iteration of the
  // loop so that it's set as the first level.
  for (const auto& [size, _] : std::views::reverse(font_size_char_counts)) {
    if (size < min_mapping_font_size) {
      break;
    }
    // If the current cluster size and the new size are different enough,
    // update the heading level. Otherwise, maintain the current cluster.
    if (current_cluster_font_size - size > kFontSizeWiggleRoom) {
      current_cluster_font_size = size;
      if (current_level < kSmallestHeadingLevel) {
        current_level++;
      }
    }
    // Once the normal heading size threshold is reached, start at level
    // `kMaxStyledHeadingLevel` and increment from there so that no text
    // of size < heading threshold is a heading level h1 or h2.
    if (size < *out_heading_font_size_threshold &&
        current_level < kLargestStyledHeadingLevel) {
      current_level = kLargestStyledHeadingLevel;
    }
    (*out_heading_font_size_mapping)[size] = current_level;
  }
}

float ComputeLineSpacings(std::vector<float> line_spacings) {
  if (line_spacings.size() <= 4) {
    return 0.0f;
  }

  std::ranges::sort(line_spacings);
  float median_line_spacing = line_spacings[line_spacings.size() / 2];
  if (median_line_spacing > kMinimumLineSpacing) {
    return median_line_spacing * kParagraphLineSpacingRatio;
  }
  return 0.0f;
}

std::optional<uint32_t> ComputeColors(
    const std::map<uint32_t, uint32_t>& all_color_char_counts) {
  if (all_color_char_counts.size() < 2) {
    return std::nullopt;
  }

  auto it = std::ranges::max_element(
      all_color_char_counts,
      [](const auto& a, const auto& b) { return a.second < b.second; });
  return it->first;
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

// Sorts `images` in reading order: anchor text run, top-to-bottom, and
// horizontally by page direction (right-to-left on RTL pages, left-to-right
// otherwise).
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

HeuristicPageProperties ComputeHeuristicPageProperties(
    const std::vector<chrome_pdf::AccessibilityTextRunInfo>& text_runs,
    const std::vector<chrome_pdf::AccessibilityFormGraphicInfo>& graphics,
    const gfx::RectF& page_bounds) {
  const float max_page_number_width =
      page_bounds.width() * kMaxPageNumberWidthRatio;
  const float top_margin = page_bounds.height() * kHeaderMarginRatio;
  const float bottom_page_number_margin =
      page_bounds.height() * kPageNumberFooterMarginRatio;
  float left_margin = page_bounds.width() * kSideMarginRatio;
  float right_margin = page_bounds.width() - left_margin;

  std::vector<float> font_sizes;
  std::map<float, uint32_t> font_size_char_counts;
  std::vector<float> line_spacings;
  std::map<uint32_t, uint32_t> all_color_char_counts;

  uint32_t current_graphic_index = 0;
  for (size_t i = 0; i < text_runs.size(); ++i) {
    // Skip text runs inside graphics so diagram labels do not skew page-level
    // body text metrics.
    if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled() &&
        IsObjectWithRangeInTextRun(graphics, current_graphic_index, i)) {
      const auto& range = graphics[current_graphic_index++].text_range;
      i = NormalizeTextRunIndex(range.index + range.count - 1, i);
      continue;
    }

    const auto& run = text_runs[i];
    font_sizes.push_back(run.style.font_size);
    font_size_char_counts[run.style.font_size] += run.len;
    // TODO(crbug.com/525508832): Use a color distance threshold to group
    // visually indistinguishable but non-identical colors together.
    all_color_char_counts[run.style.fill_color] += run.len;

    // Clamp side margins to the horizontal bounds of body runs that overlap the
    // central body area so that short body lines or narrow table columns on
    // pages with narrow margins are not mistaken for side-margin artifacts.
    // Exclude runs in the top and bottom margins so wide headers or footers do
    // not shift the side margins outward.
    if (run.bounds.right() > left_margin && run.bounds.x() < right_margin &&
        run.bounds.bottom() > top_margin &&
        run.bounds.y() < bottom_page_number_margin) {
      left_margin = std::min(left_margin, run.bounds.x());
      right_margin = std::max(right_margin, run.bounds.right());
    }

    if (i > 0) {
      const auto& cur = run.bounds;
      const auto& prev = text_runs[i - 1].bounds;
      if (cur.y() > prev.y() + prev.height() / 2) {
        line_spacings.push_back(cur.y() - prev.y());
      }
    }
  }

  HeuristicPageProperties page_properties;
  page_properties.page_height = page_bounds.height();
  page_properties.page_offset_y = page_bounds.y();
  page_properties.max_page_number_width = max_page_number_width;
  page_properties.top_margin = top_margin;
  page_properties.bottom_page_number_margin = bottom_page_number_margin;
  page_properties.bottom_non_page_number_margin =
      page_bounds.height() * kNonPageNumberFooterMarginRatio;
  page_properties.left_margin = left_margin;
  page_properties.right_margin = right_margin;
  ComputeFontSizes(std::move(font_sizes), font_size_char_counts,
                   &page_properties.heading_font_size_threshold,
                   &page_properties.median_font_size,
                   &page_properties.heading_font_size_mapping);
  page_properties.paragraph_spacing_threshold =
      ComputeLineSpacings(std::move(line_spacings));
  page_properties.body_text_color = ComputeColors(all_color_char_counts);
  page_properties.is_rtl = IsRightToLeftPage(text_runs);

  return page_properties;
}

// Returns the hierarchical heading level (1 to 6) for a given font size,
// based on the mapping of unique heading font sizes. Returns 0 if not a
// heading.
int GetHeadingLevelFromSize(
    const std::map<float, int>& heading_font_size_mapping,
    float font_size) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  if (heading_font_size_mapping.empty()) {
    return 0;
  }

  // Find the first key in the map that is >= font_size.
  auto it = heading_font_size_mapping.lower_bound(font_size);
  float best_diff = kFontSizeWiggleRoom;
  int best_level = 0;

  // Check the mapped candidate font size that is greater than or equal to
  // `font_size` (the upper bound).
  if (it != heading_font_size_mapping.end()) {
    float diff = std::abs(it->first - font_size);
    if (diff <= best_diff) {
      best_diff = diff;
      best_level = it->second;
    }
  }

  // Check the mapped candidate font size that is strictly smaller than
  // `font_size` (the lower neighbor).
  if (it != heading_font_size_mapping.begin()) {
    auto prev_it = std::prev(it);
    float diff = std::abs(prev_it->first - font_size);
    if (diff <= best_diff) {
      best_diff = diff;
      best_level = prev_it->second;
    }
  }

  return best_level;
}

void RecordHeadingToBodySizeRatioHistogram(std::string_view name, int sample) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  base::HistogramBase* histogram = base::LinearHistogram::FactoryGet(
      name, kHeadingToBodySizeRatioMin, kHeadingToBodySizeRatioMax,
      kHeadingToBodySizeRatioBucketCount,
      base::HistogramBase::kUmaTargetedHistogramFlag);
  histogram->Add(sample);
}

// Heading metrics for a block created as a heading.
struct HeadingMetricsData {
  raw_ref<const ui::AXNodeData> node;
  HeadingClassifier classifier;
  // The heading's font size divided by the page's median font size, if known.
  std::optional<float> size_ratio;
};

// Records heading metrics for the blocks in `headings` that are still headings
// once the page is built, since a heading can later become something else.
void RecordHeadingMetrics(base::span<const HeadingMetricsData> headings) {
  std::optional<float> min_ratio;
  std::optional<float> max_ratio;
  for (const HeadingMetricsData& heading : headings) {
    if (heading.node->role != ax::mojom::Role::kHeading) {
      continue;
    }
    base::UmaHistogramEnumeration(
        "Accessibility.PdfHeuristics.HeadingClassifier", heading.classifier);
    if (heading.size_ratio.has_value()) {
      const float ratio = heading.size_ratio.value();
      min_ratio = std::min(min_ratio.value_or(ratio), ratio);
      max_ratio = std::max(max_ratio.value_or(ratio), ratio);
    }
  }
  if (min_ratio.has_value() && max_ratio.has_value()) {
    RecordHeadingToBodySizeRatioHistogram(
        "Accessibility.PdfHeuristics.HeadingToBodySizeRatioMax",
        base::ClampRound(max_ratio.value() * 100.0f));
    RecordHeadingToBodySizeRatioHistogram(
        "Accessibility.PdfHeuristics.HeadingToBodySizeRatioMin",
        base::ClampRound(min_ratio.value() * 100.0f));
  }
}

// Returns whether `bounds` is fully inside the top or bottom margin of the
// page. Like headers and footers, a page too short to have margins has none.
bool IsInHeaderOrFooterMargin(const gfx::RectF& bounds,
                              const HeuristicPageProperties& page_properties) {
  return page_properties.page_height >= kMinHeaderFooterPageHeight &&
         (bounds.bottom() <= page_properties.top_margin ||
          bounds.y() >= page_properties.bottom_page_number_margin);
}

// Returns whether `block` is a side-margin footer sitting above the bottom
// margin. `block` bounds are in document coordinates.
bool IsSideMarginFooter(const ui::AXNodeData& block,
                        const HeuristicPageProperties& page_properties) {
  return block.role == ax::mojom::Role::kSectionFooter &&
         block.relative_bounds.bounds.y() - page_properties.page_offset_y <
             page_properties.bottom_page_number_margin;
}

// Records the body-facing edge of each header (bottom) and footer (top) block
// as a percentage of the page height, matching the edges the margin checks
// use. Called once block roles are final, since later runs can promote or
// demote a block.
void RecordHeaderFooterLocationHistograms(
    base::span<const ui::AXNodeData* const> block_nodes,
    const HeuristicPageProperties& page_properties) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  if (page_properties.page_height <= 0) {
    return;
  }

  for (const ui::AXNodeData* block_node : block_nodes) {
    const gfx::RectF& bounds = block_node->relative_bounds.bounds;
    std::string_view histogram_name;
    float edge_y;
    switch (block_node->role) {
      case ax::mojom::Role::kSectionHeader:
        histogram_name = "Accessibility.PdfHeuristics.HeaderNormalizedLocation";
        edge_y = bounds.bottom();
        break;
      case ax::mojom::Role::kSectionFooter:
        if (IsSideMarginFooter(*block_node, page_properties)) {
          continue;
        }
        edge_y = bounds.y();
        histogram_name = "Accessibility.PdfHeuristics.FooterNormalizedLocation";
        break;
      default:
        continue;
    }
    // Block bounds are in document coordinates.
    float page_edge_y = edge_y - page_properties.page_offset_y;
    base::UmaHistogramPercentage(
        histogram_name,
        static_cast<int>(
            std::round(page_edge_y * 100.0f / page_properties.page_height)));
  }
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

// Returns the index in `blocks` before which `image` belongs (document coords).
// Margin images match only headers or footers on the same edge (falling back to
// the page start or end). Body images prefer horizontally overlapping
// non-header/footer blocks so column images stay in column; if none match, this
// falls back to all blocks and treats a same-row block to the left (or right
// when `page_properties.is_rtl` is true) as above.
//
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

// Records image count, classification, and reading order histograms for the
// images added to a non-OCR page's tree.
void RecordHeuristicImageMetrics(
    base::span<const chrome_pdf::AccessibilityImageInfo> images,
    base::span<const chrome_pdf::AccessibilityTextRunInfo> text_runs,
    const gfx::RectF& page_bounds,
    const HeuristicPageProperties& page_properties) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  base::UmaHistogramCounts100("Accessibility.PdfHeuristics.ImageCountPerPage",
                              images.size());
  if (images.empty()) {
    return;
  }

  // TODO(crbug.com/594426817): Reword the histograms.xml summary now that
  // images are placed in reading order.
  // Collect body text centers to measure the share of body text below each
  // image. Header and footer runs are left out since they sit above or below
  // nearly every image, and so are runs with empty bounds, such as whitespace.
  std::vector<float> body_run_center_ys;
  body_run_center_ys.reserve(text_runs.size());
  for (const auto& run : text_runs) {
    if (!run.bounds.IsEmpty() &&
        !IsInHeaderOrFooterMargin(run.bounds, page_properties)) {
      body_run_center_ys.push_back(run.bounds.CenterPoint().y());
    }
  }
  std::ranges::sort(body_run_center_ys);
  for (const auto& image : images) {
    base::UmaHistogramEnumeration(
        "Accessibility.PdfHeuristics.ImageClassification",
        ClassifyImage(image, text_runs, page_bounds, page_properties));
    // Image bounds include the page's offset in the document, unlike text runs.
    const gfx::RectF bounds = image.bounds - page_bounds.OffsetFromOrigin();
    // Header and footer images and full-page backgrounds always have all or
    // none of the text below them, which would skew the signal.
    if (body_run_center_ys.empty() || CoversMostOfPage(bounds, page_bounds) ||
        IsInHeaderOrFooterMargin(bounds, page_properties)) {
      continue;
    }
    // Binary search for the first run below the image. Since the list is
    // sorted, every run after it is also below the image.
    const ptrdiff_t runs_below = std::distance(
        std::ranges::upper_bound(body_run_center_ys, bounds.bottom()),
        body_run_center_ys.end());
    base::UmaHistogramPercentage(
        "Accessibility.PdfHeuristics.ImageTextBelowPercentage",
        base::ClampRound(100.0 * runs_below / body_run_center_ys.size()));
  }
}

// Returns a span of AccessibilityCharInfo corresponding to the text run at
// `text_run_index`.
base::span<const chrome_pdf::AccessibilityCharInfo> GetTextRunChars(
    const PageLayoutData& layout,
    size_t text_run_index) {
  uint32_t start_index = layout.text_run_start_indices[text_run_index];
  uint32_t len = layout.text_runs[text_run_index].len;
  return base::span(layout.chars).subspan(start_index, len);
}

// Returns the text of `chars` as a UTF-8 string, with leading and trailing
// whitespace removed.
std::string GetTrimmedText(
    base::span<const chrome_pdf::AccessibilityCharInfo> chars) {
  std::string result;
  for (const auto& char_info : chars) {
    base::WriteUnicodeCharacter(
        static_cast<base_icu::UChar32>(char_info.unicode_character), &result);
  }
  return std::string(base::TrimWhitespaceASCII(result, base::TRIM_ALL));
}

// Returns the indices of the runs just before and after `text_run_index`.
NeighborRunIndices GetNeighborRunIndices(const PageLayoutData& layout,
                                         size_t text_run_index) {
  NeighborRunIndices neighbors;
  if (!layout.active_cell_text_run_indices.empty()) {
    // A cell's runs may not be sequential on the page, so look up its
    // neighbors within the cell.
    const base::span<const size_t> cell_runs =
        layout.active_cell_text_run_indices;
    const auto it = std::ranges::lower_bound(cell_runs, text_run_index);
    CHECK(it != cell_runs.end() && *it == text_run_index);
    if (it != cell_runs.begin()) {
      neighbors.previous = *std::prev(it);
    }
    if (std::next(it) != cell_runs.end()) {
      neighbors.next = *std::next(it);
    }
    return neighbors;
  }
  // A table ends the current block, so a run just outside a table isn't a
  // neighbor of a run just inside it.
  const base::flat_set<size_t>& table_runs = *layout.table_text_run_indices;
  CHECK(!table_runs.contains(text_run_index));
  if (text_run_index > 0 && !table_runs.contains(text_run_index - 1)) {
    neighbors.previous = text_run_index - 1;
  }
  if (text_run_index + 1 < layout.text_runs.size() &&
      !table_runs.contains(text_run_index + 1)) {
    neighbors.next = text_run_index + 1;
  }
  return neighbors;
}

TextRunContext GetTextRunContext(const PageLayoutData& layout,
                                 size_t text_run_index) {
  const NeighborRunIndices neighbors =
      GetNeighborRunIndices(layout, text_run_index);
  return {
      .run = raw_ref(layout.text_runs[text_run_index]),
      .previous_run = neighbors.previous.has_value()
                          ? &layout.text_runs[*neighbors.previous]
                          : nullptr,
      .next_run = neighbors.next.has_value()
                      ? &layout.text_runs[*neighbors.next]
                      : nullptr,
      .chars = GetTextRunChars(layout, text_run_index),
      .next_chars = neighbors.next.has_value()
                        ? GetTextRunChars(layout, *neighbors.next)
                        : base::span<const chrome_pdf::AccessibilityCharInfo>(),
      .is_above_table =
          layout.above_table_text_run_indices->contains(text_run_index),
  };
}

// Symbols conventionally used as footnote or reference markers. Unlike other
// punctuation, they carry content when set as a super or subscript.
bool IsFootnoteMarkerSymbol(base_icu::UChar32 code_point) {
  switch (code_point) {
    case '*':
    case 0x00A7:  // Section sign.
    case 0x00B6:  // Pilcrow sign.
    case 0x2020:  // Dagger.
    case 0x2021:  // Double dagger.
    case 0x2217:  // Asterisk.
      return true;
    default:
      return false;
  }
}

// Returns whether `chars` can read as a superscript or subscript. Superscripts
// and subscripts are short and carry letters, digits, or footnote marker
// symbols. A run of only separators, such as a comma between two words, is
// geometrically indistinguishable from a super or subscript but is not one.
bool CanBeSuperOrSubScriptText(
    base::span<const chrome_pdf::AccessibilityCharInfo> chars) {
  if (chars.size() > kMaxSuperOrSubScriptCharCount) {
    return false;
  }

  return std::ranges::any_of(chars, [](const auto& char_info) {
    auto code_point =
        static_cast<base_icu::UChar32>(char_info.unicode_character);
    return u_isalnum(code_point) || IsFootnoteMarkerSymbol(code_point);
  });
}

// Returns whether `run_context.run` reads as a superscript or a subscript
// relative to the run beside it on the same visual line, or `kNone`. `chars`
// are the run's characters, which may exclude a list marker prefix that
// `run_context.chars` includes.
ax::mojom::TextPosition GetTextPosition(
    const TextRunContext& run_context,
    base::span<const chrome_pdf::AccessibilityCharInfo> chars) {
  if (!features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    return ax::mojom::TextPosition::kNone;
  }

  if (!CanBeSuperOrSubScriptText(chars)) {
    return ax::mojom::TextPosition::kNone;
  }

  const chrome_pdf::AccessibilityTextRunInfo& run = *run_context.run;

  // Check against the preceding run first (e.g., "x²", "H₂O", "word¹"), then
  // against the following run (e.g., "¹Footnote text" at the start of a line).
  if (run_context.previous_run) {
    ax::mojom::TextPosition position =
        ClassifySuperOrSubScriptRelativeToHost(run, *run_context.previous_run);
    if (position != ax::mojom::TextPosition::kNone) {
      return position;
    }
  }

  if (run_context.next_run) {
    ax::mojom::TextPosition position =
        ClassifySuperOrSubScriptRelativeToHost(run, *run_context.next_run);
    if (position != ax::mojom::TextPosition::kNone) {
      return position;
    }
  }

  return ax::mojom::TextPosition::kNone;
}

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
    PageNumberKind* out_page_number_kind) {
  *out_page_number_kind = PageNumberKind::kNone;
  if (!features::IsPdfAccessibilityHeuristicEnhancementsEnabled() ||
      page_properties.page_height < kMinHeaderFooterPageHeight) {
    return HeaderFooterRole::kNone;
  }

  // Must contain at least one alphanumeric character (letter or digit) to be a
  // header or footer. This filters out isolated bullets, decorative rules, or
  // symbols.
  std::string run_text = GetTrimmedText(run_context.chars);
  if (run_text.empty() || !ContainsAlphanumeric(run_text)) {
    return HeaderFooterRole::kNone;
  }

  const chrome_pdf::AccessibilityTextRunInfo& current_run = *run_context.run;
  const chrome_pdf::AccessibilityTextRunInfo* next_run = run_context.next_run;

  // Margin check: early return for text outside top/bottom margins.
  bool is_in_top_margin =
      current_run.bounds.bottom() <= page_properties.top_margin &&
      current_run.bounds.bottom() > 0.0f;

  PageNumberKind page_number_kind =
      ClassifyPageNumber(run_text, current_run.bounds.width(),
                         page_properties.max_page_number_width);
  *out_page_number_kind = page_number_kind;
  bool is_page_number = page_number_kind != PageNumberKind::kNone;
  float bottom_margin = is_page_number
                            ? page_properties.bottom_page_number_margin
                            : page_properties.bottom_non_page_number_margin;
  bool is_in_bottom_margin =
      current_run.bounds.y() >= bottom_margin &&
      current_run.bounds.y() < page_properties.page_height;
  if (!is_in_top_margin && !is_in_bottom_margin) {
    return HeaderFooterRole::kNone;
  }

  bool has_median_font_size = page_properties.median_font_size > 0;
  bool has_same_line_neighbor =
      next_run && AreRunsOnSameLine(current_run, *next_run);
  bool is_larger_than_body_text =
      has_median_font_size &&
      current_run.style.font_size > page_properties.median_font_size;
  bool is_lone_numeral = page_number_kind == PageNumberKind::kPureNumber &&
                         !has_same_line_neighbor;

  // Headers and footers are not usually larger than body text. A lone numeral
  // is exempt, since page numbers are sometimes set large, but one with text
  // beside it on the same line is a section number, such as the "1" of
  // "1 Introduction", which PDFium splits into its own run.
  if (is_larger_than_body_text && !is_lone_numeral) {
    return HeaderFooterRole::kNone;
  }

  // A bare number in a margin (e.g. "42" or "iv") is a page number, unless it
  // is a superscript or subscript marker relative to the text beside it on the
  // same line, which belongs to the body content, so leave it unclassified.
  if (page_number_kind == PageNumberKind::kPureNumber) {
    if (next_run &&
        ClassifySuperOrSubScriptRelativeToHost(current_run, *next_run) !=
            ax::mojom::TextPosition::kNone) {
      return HeaderFooterRole::kNone;
    }
    return is_in_top_margin ? HeaderFooterRole::kHeader
                            : HeaderFooterRole::kFooter;
  }

  if (has_median_font_size) {
    // Headers and footers (running heads, copyright notices) are usually set
    // smaller than body text, so text at body size here is more likely body
    // content spilling into the margin. Page numbers are exempt.
    bool is_strictly_smaller =
        current_run.style.font_size <
        (page_properties.median_font_size - kComparisonEpsilon);
    if (!is_strictly_smaller && !is_page_number) {
      return HeaderFooterRole::kNone;
    }
  }

  if (is_in_top_margin) {
    return HeaderFooterRole::kHeader;
  }
  // The margin check above returns early unless the run is in one of the two
  // margin bands.
  CHECK(is_in_bottom_margin);
  return HeaderFooterRole::kFooter;
}

// Returns the AX role that corresponds to `role`, or `std::nullopt` for
// `kNone` so that callers can continue with heading classification.
std::optional<ax::mojom::Role> GetAXRoleForHeaderFooterRole(
    HeaderFooterRole role) {
  switch (role) {
    case HeaderFooterRole::kHeader:
      return ax::mojom::Role::kSectionHeader;
    case HeaderFooterRole::kFooter:
      return ax::mojom::Role::kSectionFooter;
    case HeaderFooterRole::kNone:
      return std::nullopt;
  }
}

// Returns whether `run` is narrow and lies in the left or right side margin.
// Geometry only; callers exclude runs already classified as headers or footers.
bool IsInSideMargin(const chrome_pdf::AccessibilityTextRunInfo& run,
                    const HeuristicPageProperties& page_properties) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  const bool in_left_margin =
      run.bounds.right() <= page_properties.left_margin &&
      run.bounds.right() > 0.0f;
  const bool in_right_margin = run.bounds.x() >= page_properties.right_margin;
  return (in_left_margin || in_right_margin) &&
         run.bounds.width() <= page_properties.max_page_number_width;
}

std::string_view GetFontWithoutSubset(std::string_view font_name) {
  // As defined in ISO 32000-1:2008, section 9.6.4: "Font Subsets".
  // For a font subset, the PostScript name shall begin with 6 uppercase letters
  // followed by a '+' tag applied by the subsetting application.
  const bool has_plus_tag = font_name.size() > kFontSubsetTagLength + 1 &&
                            font_name[kFontSubsetTagLength] == '+';
  if (has_plus_tag &&
      std::ranges::all_of(font_name.substr(0, kFontSubsetTagLength),
                          &base::IsAsciiUpper<char>)) {
    return font_name.substr(kFontSubsetTagLength + 1);
  }
  return font_name;
}

bool AreStylesAndFontsEquivalent(
    const chrome_pdf::AccessibilityTextStyleInfo& style1,
    const chrome_pdf::AccessibilityTextStyleInfo& style2) {
  return PdfAccessibilityTreeBuilder::AreStylesEquivalent(style1, style2) &&
         GetFontWithoutSubset(style1.font_name) ==
             GetFontWithoutSubset(style2.font_name) &&
         style1.fill_color == style2.fill_color;
}

HeadingClassifier GetHeadingClassifier(
    const TextRunContext& run_context,
    const HeuristicPageProperties& page_properties) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());

  const chrome_pdf::AccessibilityTextRunInfo& current_run = *run_context.run;
  const chrome_pdf::AccessibilityTextRunInfo* next_run = run_context.next_run;
  const chrome_pdf::AccessibilityTextStyleInfo& style = current_run.style;
  if (style.font_size < page_properties.median_font_size) {
    return HeadingClassifier::kNone;
  }

  // Any styled heading candidate must terminate its visual line (the next run
  // cannot be on the same line unless it has the exact same style).
  bool is_same_line = next_run && AreRunsOnSameLine(current_run, *next_run);
  bool is_same_style = next_run && AreStylesAndFontsEquivalent(
                                       current_run.style, next_run->style);
  if (is_same_line && !is_same_style) {
    return HeadingClassifier::kNone;
  }

  // Handle styled text that is the same size as the normal body text with more
  // caution so that stylized body text isn't mistaken as a heading.
  size_t uppercase_count = CountAllUppercaseLetters(run_context.chars);
  bool is_run_all_uppercase =
      uppercase_count >= kMinUppercaseLetterCount ||
      (uppercase_count > 0 && is_same_line &&
       CountAllUppercaseLetters(run_context.next_chars) > 0);
  if (style.font_size == page_properties.median_font_size) {
    // If this is the last run of the page, label this body text. A run above a
    // table has no `next_run` either, but it may be part of a table title.
    if (!next_run && !run_context.is_above_table) {
      return HeadingClassifier::kNone;
    }

    // Inline uppercase tokens followed by more text on the same line (e.g.
    // acronyms or labels like "A.1") are body text.
    if (uppercase_count > 0 && is_same_line) {
      return HeadingClassifier::kNone;
    }

    // Non-all-caps text continuing onto a new line with the same style is body
    // text. All caps text continuing onto a new line with the same style is
    // more likely a heading.
    if (!is_run_all_uppercase && !is_same_line && is_same_style) {
      return HeadingClassifier::kNone;
    }

    // The last line of a table title has no `next_run`, so check whether it
    // continues the line above it with the same style instead.
    const chrome_pdf::AccessibilityTextRunInfo* previous_run =
        run_context.previous_run;
    if (!next_run && !is_run_all_uppercase && previous_run &&
        !AreRunsOnSameLine(*previous_run, current_run) &&
        AreStylesAndFontsEquivalent(previous_run->style, style)) {
      return HeadingClassifier::kNone;
    }
  }

  // Check all-caps before bold styling because if a run has both, the all caps
  // classification should take precedence. If `is_run_all_uppercase` is true
  // here, then this must be either larger than the median font size, or the
  // next run must be on a different line. In either case, it's likely to be a
  // heading.
  if (is_run_all_uppercase) {
    return HeadingClassifier::kAllUppercase;
  }

  if (PdfAccessibilityTreeBuilder::IsBoldStyle(style)) {
    return HeadingClassifier::kBoldStyle;
  }

  // `IsBoldStyle()` above is only true for weight >= 700, but semi-bold text
  // runs can still be headings.
  if (PdfAccessibilityTreeBuilder::GetFontWeight(style) >= kSemiBoldWeight) {
    return HeadingClassifier::kSemiBoldWeight;
  }

  // Not every PDF specifies its /FontWeight or /StemV properly. If none of the
  // above cases apply, check the font name which will often include the word
  // "bold" or similar.
  if (IsHeadingFontName(style.font_name)) {
    return HeadingClassifier::kFontName;
  }

  // Text color differs from dominant body text color.
  if (page_properties.body_text_color.has_value() &&
      style.fill_color != *page_properties.body_text_color) {
    return HeadingClassifier::kTextColor;
  }

  return HeadingClassifier::kNone;
}

// Returns how `run_context` classifies as a heading: `kFontSize` if its font
// size exceeds the heading threshold, otherwise its styled classifier.
HeadingClassifier ClassifyHeading(
    const TextRunContext& run_context,
    const HeuristicPageProperties& page_properties) {
  if (page_properties.heading_font_size_threshold > 0 &&
      run_context.run->style.font_size >
          page_properties.heading_font_size_threshold) {
    return HeadingClassifier::kFontSize;
  }
  if (!features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    return HeadingClassifier::kNone;
  }
  return GetHeadingClassifier(run_context, page_properties);
}

void PromoteNodeToHeading(ui::AXNodeData* block_node, int heading_level) {
  CHECK(IsValidHeadingLevel(heading_level));
  block_node->role = ax::mojom::Role::kHeading;
  block_node->AddIntAttribute(ax::mojom::IntAttribute::kHierarchicalLevel,
                              heading_level);
  block_node->AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag,
                                 "h" + base::NumberToString(heading_level));
}

// Re-evaluates the header or footer role of `block_node` for a later run on
// the same visual line, since the first run alone may not identify the line.
void UpdateHeaderFooterRoleForSameLineRun(
    const TextRunContext& run_context,
    const HeuristicPageProperties& page_properties,
    ui::AXNodeData* block_node) {
  if (!features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    return;
  }

  // Only the header or footer role matters here. The page number kind is not
  // needed, since heading classification already ran when the block was
  // created.
  PageNumberKind unused_page_number_kind;
  HeaderFooterRole role = GetHeaderFooterRole(run_context, page_properties,
                                              &unused_page_number_kind);

  // Block bounds are in document coordinates, so subtract the page offset to
  // compare against page-relative margins.
  float block_page_y =
      block_node->relative_bounds.bounds.y() - page_properties.page_offset_y;

  // Wide text that is not a page number reads as body content, so demote the
  // footer back to a paragraph. Also demote when a block that started in the
  // side margin (outside the bottom margin) continues onto a run outside the
  // side margin on the same visual line (e.g. a bullet or footnote marker).
  if (block_node->role == ax::mojom::Role::kSectionFooter &&
      role == HeaderFooterRole::kNone) {
    if (run_context.run->bounds.width() >
            page_properties.max_page_number_width ||
        (block_page_y < page_properties.bottom_page_number_margin &&
         !IsInSideMargin(*run_context.run, page_properties))) {
      block_node->role = ax::mojom::Role::kParagraph;
    }
    return;
  }

  if (block_node->role != ax::mojom::Role::kParagraph) {
    return;
  }

  // Require the block to have started in the matching margin, and for footers
  // to still be narrow, so body text that merely reaches into the margin is not
  // promoted. Block bounds are in document coordinates, so subtract the page
  // offset to compare against page-relative margins.
  float block_page_bottom = block_node->relative_bounds.bounds.bottom() -
                            page_properties.page_offset_y;
  bool is_header = role == HeaderFooterRole::kHeader &&
                   block_page_bottom <= page_properties.top_margin;
  bool is_footer = role == HeaderFooterRole::kFooter &&
                   block_page_y >= page_properties.bottom_page_number_margin &&
                   block_node->relative_bounds.bounds.width() <=
                       page_properties.max_page_number_width;

  if (is_header || is_footer) {
    // `role` is a header or footer here, so the role always has a value.
    block_node->role = GetAXRoleForHeaderFooterRole(role).value();
  }
}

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
    ui::AXNodeData* block_node) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());

  HeaderFooterRole current_role = HeaderFooterRole::kNone;
  if (block_node->role == ax::mojom::Role::kSectionHeader) {
    current_role = HeaderFooterRole::kHeader;
  } else if (block_node->role == ax::mojom::Role::kSectionFooter) {
    current_role = HeaderFooterRole::kFooter;
  }

  // Resolve the next run's header/footer role before the side-margin check, so
  // that headers and footers in a corner are not treated as side-margin runs.
  PageNumberKind next_page_number_kind;
  HeaderFooterRole next_role = GetHeaderFooterRole(
      next_run_context, page_properties, &next_page_number_kind);

  // Always break when transitioning into or out of the side margin so that
  // side-margin artifacts are isolated from body blocks.
  float block_page_y =
      block_node->relative_bounds.bounds.y() - page_properties.page_offset_y;
  bool current_in_side_margin =
      current_role == HeaderFooterRole::kFooter &&
      block_page_y < page_properties.bottom_page_number_margin &&
      IsInSideMargin(*current_run_context.run, page_properties);
  bool next_in_side_margin =
      next_role == HeaderFooterRole::kNone &&
      IsInSideMargin(*current_run_context.next_run, page_properties);
  if (current_in_side_margin != next_in_side_margin) {
    return true;
  }

  // Consecutive runs in the side margin break only on a paragraph-sized gap.
  if (current_in_side_margin) {
    return is_large_line_spacing_break;
  }

  if (current_role != HeaderFooterRole::kNone) {
    // Without a large gap, the next run continues the current line or opens one
    // at ordinary paragraph spacing, so this block was really the first line of
    // body text, or of a multi-line footnote in a margin. Demote it back to a
    // paragraph so it keeps growing.
    if (next_role == HeaderFooterRole::kNone && !is_large_line_spacing_break) {
      block_node->role = ax::mojom::Role::kParagraph;
      return false;
    }
    // Otherwise break when transitioning away from the active header or footer
    // block.
    return current_role != next_role;
  }

  // A header should never be part of a preceding body paragraph.
  if (next_role == HeaderFooterRole::kHeader) {
    return true;
  }

  // Only break into a footer on a paragraph-sized gap, or when the footer is a
  // pure page number (digits or a Roman numeral only). Narrow text containing
  // a number alongside words or punctuation (kNarrowWithNumber, such as a
  // trailing date or citation at the end of a footnote) requires a
  // paragraph-sized gap so it is not severed from its paragraph.
  if (next_role == HeaderFooterRole::kFooter &&
      (is_large_line_spacing_break ||
       next_page_number_kind == PageNumberKind::kPureNumber)) {
    return true;
  }

  return std::nullopt;
}

// Returns `run_context.previous_run` if `run_context.run` is a small raised run
// on its line, e.g. a marker or accent emitted at the end of the line.
// Otherwise, returns `run_context.run`.
const chrome_pdf::AccessibilityTextRunInfo& GetRunSkippingSmallRaisedRun(
    const TextRunContext& run_context) {
  return run_context.previous_run &&
                 IsSmallRaisedRun(*run_context.run, *run_context.previous_run)
             ? *run_context.previous_run
             : *run_context.run;
}

// Returns whether the gap between `run_context.run` and the run after it is
// large enough to break the paragraph.
//
// If `run_context.run` is a small raised run, the gap is measured from the run
// before it instead.
bool BreakParagraphByLineSpacing(const TextRunContext& run_context,
                                 float paragraph_spacing_threshold) {
  const chrome_pdf::AccessibilityTextRunInfo& current_run =
      GetRunSkippingSmallRaisedRun(run_context);
  CHECK(run_context.next_run);
  const chrome_pdf::AccessibilityTextRunInfo& next_run = *run_context.next_run;
  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled() &&
      IsLeftToRightRun(current_run) && IsLeftToRightRun(next_run)) {
    // `y` increases down the page, so this checks whether the next run sits
    // entirely above the current one, i.e. the stream moved back up the page
    // (e.g. a title emitted after body text). Break even when the jump is
    // smaller than the paragraph spacing threshold, so the out-of-order text
    // gets its own block that SortBlockNodesByVerticalBands() can reorder.
    if (next_run.bounds.bottom() <=
        current_run.bounds.y() + kComparisonEpsilon) {
      return true;
    }

    // A backward X jump on the same vertical line indicates text emitted out
    // of reading order across side-by-side frames, which breaks the paragraph.
    if (next_run.bounds.right() <=
            current_run.bounds.x() + kComparisonEpsilon &&
        AreRunsOnSameLine(current_run, next_run)) {
      return true;
    }
  }

  float line_spacing = std::abs(next_run.bounds.y() - current_run.bounds.y());
  if (paragraph_spacing_threshold > 0) {
    return line_spacing > paragraph_spacing_threshold;
  }

  // If there's no threshold, that means there weren't enough lines to compute
  // an accurate median, so compare against the line size instead.
  return line_spacing >
         kParagraphLineSpacingRatio * current_run.bounds.height();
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

// Returns the standard Unicode bullet code point for `code_point` in a
// Wingdings font, or `std::nullopt` if it is not a common bullet. Other glyphs
// are often icons (e.g. ✉ or ☎). The low byte normalizes the private-use
// (U+F0xx), Latin-1 and ASCII encodings.
std::optional<uint32_t> GetWingdingsFontBulletCodePoint(uint32_t code_point) {
  const auto it = kWingdingsBulletMap.find(code_point & 0xFF);
  return it != kWingdingsBulletMap.end() ? std::make_optional(it->second)
                                         : std::nullopt;
}

// Returns the standard Unicode bullet code point for `code_point` in the Symbol
// font, or `std::nullopt` if it is not the bullet glyph. Symbol's other glyphs,
// such as Greek letters and math operators, are not bullets.
std::optional<uint32_t> GetSymbolFontBulletCodePoint(uint32_t code_point) {
  if (code_point == kSymbolLatin1BulletCodePoint ||
      code_point == kSymbolPrivateUseBulletCodePoint) {
    return kBulletCodePoint;
  }
  return std::nullopt;
}

// Returns the standard Unicode bullet code point for a font-specific list
// marker, or `std::nullopt` if `code_point` in `font_name` is not one. Word's
// level-2 bullet is a Courier 'o' (◦), and its deeper levels use Wingdings.
std::optional<uint32_t> GetFontBulletCodePoint(uint32_t code_point,
                                               std::string_view font_name) {
  const std::string lower_font_name = base::ToLowerASCII(font_name);
  // Courier is a text font, so only 'o' counts as a possible bullet point.
  if (code_point == 'o' && lower_font_name.contains(kCourierFontSubstring)) {
    return 0x25E6;  // ◦
  }
  // Word's nested markers can be any Wingdings glyph, so uncommon ones are
  // shown as ▪.
  if (lower_font_name.contains(kWingdingsFontSubstring)) {
    return GetWingdingsFontBulletCodePoint(code_point)
        .value_or(kSquareBulletCodePoint);
  }
  if (lower_font_name.contains(kSymbolFontSubstring)) {
    return GetSymbolFontBulletCodePoint(code_point);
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

// Returns the largest indent, in pixels, that nests a list marker of `form`
// (`kMaxListNestingIndentEm` of the item text's font size). Font sizes are in
// points but bounds are in pixels, so the font size is converted first. A
// standalone marker's font size can differ from its item text's because some
// authoring tools size bullets separately. For example, PowerPoint sizes
// bullets as a percentage of the text size, so a 20pt item with a 70% bullet
// has a 14pt marker run. Standalone markers therefore use the following run.
float GetMaxListNestingIndent(const TextRunContext& run_context,
                              ListMarkerForm form) {
  float font_size = run_context.run->style.font_size;
  if (form == ListMarkerForm::kStandalone) {
    CHECK(run_context.next_run);
    font_size = run_context.next_run->style.font_size;
  }
  return kMaxListNestingIndentEm * PointsToPixels(font_size);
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
      GetFontBulletCodePoint(*code_point, run_context.run->style.font_name)
          .has_value()) {
    return ListMarkerForm::kStandalone;
  }
  return ListMarkerForm::kNone;
}

// Returns how a list marker at `x` should be placed relative to `levels`.
// `ordered_marker` is the marker if it is ordered, or unset if it is unordered;
// a level of another type cannot accept it, so it starts a new list instead.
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

// Classifies whether the run at `run_index` is a standalone list marker run or
// combines a list marker with item text. Also records ordered-list lookahead
// UMA for runs not already recorded in `last_recorded_lookahead_run_index`.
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
  if (code_point.has_value()) {
    const std::string lower_font_name =
        base::ToLowerASCII(run_context.run->style.font_name);
    if ((lower_font_name.contains(kWingdingsFontSubstring) &&
         GetWingdingsFontBulletCodePoint(*code_point).has_value()) ||
        (lower_font_name.contains(kSymbolFontSubstring) &&
         GetSymbolFontBulletCodePoint(*code_point).has_value())) {
      return {.form = ListMarkerForm::kStandalone};
    }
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

// Returns the accessible name for the list marker of `kind` that starts
// `run_context`, followed by a space to match Blink's list markers (e.g. "• ",
// "1. "). Ordered markers use the PDF's own number and delimiter. For unordered
// markers, private-use bullets and Wingdings, Symbol and Courier font bullets
// are mapped to standard Unicode bullets so they are spoken and rendered
// correctly.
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
    if (const auto font_bullet = GetFontBulletCodePoint(
            code_point, run_context.run->style.font_name)) {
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

// Returns the total visual width of `chars`.
float GetCharsWidth(base::span<const chrome_pdf::AccessibilityCharInfo> chars) {
  float width = 0.0f;
  for (const auto& char_info : chars) {
    width += static_cast<float>(char_info.char_width);
  }
  return width;
}

// Adjusts `text_run` to skip `prefix_char_count` leading characters, shifting
// its visual bounds rightward by `prefix_width`.
void TrimTextRunPrefix(size_t prefix_char_count,
                       float prefix_width,
                       chrome_pdf::AccessibilityTextRunInfo& text_run) {
  CHECK_LE(prefix_char_count, text_run.len);
  text_run.start_index += prefix_char_count;
  text_run.len -= prefix_char_count;
  text_run.bounds.Inset(gfx::InsetsF().set_left(prefix_width));
}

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

// Reorders `block_nodes` and the matching block entries in `page_child_ids`
// into top-to-bottom reading order. Every block must appear in
// `page_child_ids`, in the same relative order as in `block_nodes`. PDF content
// streams sometimes emit blocks in authoring/layer order (e.g. a footer emitted
// before body text, or a title emitted last). Sorting all blocks purely by `y`
// would scramble multi-column layouts where side-by-side column blocks have
// slightly different top `y` coordinates.
//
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

// Returns why a non-marker block starting at `run_context` ends the list: an
// out-of-sequence ordered marker, an outdent, or a new paragraph.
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

// Adds the character count of `level`'s last item, which ends at
// `end_char_index`, to `level.item_char_counts`.
void AddLastItemCharCount(ListLevel& level, size_t end_char_index) {
  CHECK_GE(end_char_index, level.last_item_start_char_index);
  level.item_char_counts.push_back(end_char_index -
                                   level.last_item_start_char_index);
}

// Ends all but the outermost `levels_to_keep` levels. All level removals must
// go through here so that end metrics are recorded.
void PopListLevels(std::vector<ListLevel>& levels,
                   size_t levels_to_keep,
                   ListEndReason reason) {
  CHECK_LE(levels_to_keep, levels.size());
  for (size_t i = levels_to_keep; i < levels.size(); ++i) {
    RecordListEndMetrics(levels[i], reason, /*is_top_level=*/i == 0);
  }
  levels.resize(levels_to_keep);
}

// Grows each open list in `list_levels`, and its last item if that isn't
// `block_node` itself, to include the bounds of `block_node`.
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
