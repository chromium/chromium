// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Implements page-level layout analysis, text and block classification, and
// related UMA recording for untagged PDF accessibility trees.

#include "components/pdf/renderer/pdf_accessibility_layout_heuristics.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/metrics/histogram.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "components/pdf/renderer/pdf_accessibility_metrics.h"
#include "components/pdf/renderer/pdf_accessibility_run_geometry.h"
#include "components/pdf/renderer/pdf_accessibility_text_utils.h"
#include "components/pdf/renderer/pdf_accessibility_tree_builder.h"
#include "pdf/accessibility_structs.h"
#include "third_party/icu/source/common/unicode/uchar.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/gfx/geometry/rect_f.h"

namespace pdf {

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

// As defined in ISO 32000-1:2008, section 9.6.4: "Font Subsets".
// For a font subset, the PostScript name shall begin with 6 uppercase letters
// followed by a '+' tag applied by the subsetting application.
constexpr size_t kFontSubsetTagLength = 6;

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
    // `kLargestStyledHeadingLevel` and increment from there so that no text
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

void RecordHeadingToBodySizeRatioHistogram(std::string_view name, int sample) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  base::HistogramBase* histogram = base::LinearHistogram::FactoryGet(
      name, kHeadingToBodySizeRatioMin, kHeadingToBodySizeRatioMax,
      kHeadingToBodySizeRatioBucketCount,
      base::HistogramBase::kUmaTargetedHistogramFlag);
  histogram->Add(sample);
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

}  // namespace

bool IsValidHeadingLevel(int heading_level) {
  return heading_level >= kLargestHeadingLevel &&
         heading_level <= kSmallestHeadingLevel;
}

size_t NormalizeTextRunIndex(uint32_t object_end_text_run_index,
                             size_t current_text_run_index) {
  return std::max<size_t>(
      object_end_text_run_index,
      current_text_run_index ? current_text_run_index - 1 : 0);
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

bool IsInHeaderOrFooterMargin(const gfx::RectF& bounds,
                              const HeuristicPageProperties& page_properties) {
  return page_properties.page_height >= kMinHeaderFooterPageHeight &&
         (bounds.bottom() <= page_properties.top_margin ||
          bounds.y() >= page_properties.bottom_page_number_margin);
}

bool IsSideMarginFooter(const ui::AXNodeData& block,
                        const HeuristicPageProperties& page_properties) {
  return block.role == ax::mojom::Role::kSectionFooter &&
         block.relative_bounds.bounds.y() - page_properties.page_offset_y <
             page_properties.bottom_page_number_margin;
}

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

std::string GetTrimmedText(
    base::span<const chrome_pdf::AccessibilityCharInfo> chars) {
  std::string result;
  for (const auto& char_info : chars) {
    base::WriteUnicodeCharacter(
        static_cast<base_icu::UChar32>(char_info.unicode_character), &result);
  }
  return std::string(base::TrimWhitespaceASCII(result, base::TRIM_ALL));
}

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

const chrome_pdf::AccessibilityTextRunInfo& GetRunSkippingSmallRaisedRun(
    const TextRunContext& run_context) {
  return run_context.previous_run &&
                 IsSmallRaisedRun(*run_context.run, *run_context.previous_run)
             ? *run_context.previous_run
             : *run_context.run;
}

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

}  // namespace pdf
