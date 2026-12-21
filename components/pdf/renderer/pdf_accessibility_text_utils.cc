// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/pdf/renderer/pdf_accessibility_text_utils.h"

#include <algorithm>
#include <cstddef>
#include <string>

#include "base/containers/fixed_flat_map.h"
#include "base/containers/span.h"
#include "base/strings/string_util.h"
#include "pdf/accessibility_structs.h"
#include "third_party/icu/source/common/unicode/uchar.h"

namespace pdf {

namespace {

// Roman numerals for the ones place, from 0 ("") to 9.
constexpr auto kRomanNumeralOnesPlace =
    base::MakeFixedFlatMap<std::string_view, int>({
        {"", 0},
        {"i", 1},
        {"ii", 2},
        {"iii", 3},
        {"iv", 4},
        {"v", 5},
        {"vi", 6},
        {"vii", 7},
        {"viii", 8},
        {"ix", 9},
    });

// `ParseRomanNumeral()` only reads "X" in the tens place. 40 needs "L".
static_assert(kMaxRomanNumeralValue < 40);

}  // namespace

bool IsWhitespace(const chrome_pdf::AccessibilityCharInfo& char_info) {
  return base::IsUnicodeWhitespace(char_info.unicode_character);
}

bool IsLeftToRightRun(const chrome_pdf::AccessibilityTextRunInfo& run) {
  // `kNone` is assigned to single-character runs, whose direction cannot be
  // inferred. Treat them as LTR, the default, like `PDFiumPage` does.
  return run.direction ==
             chrome_pdf::AccessibilityTextDirection::kLeftToRight ||
         run.direction == chrome_pdf::AccessibilityTextDirection::kNone;
}

bool IsRightToLeftRun(const chrome_pdf::AccessibilityTextRunInfo& run) {
  return run.direction == chrome_pdf::AccessibilityTextDirection::kRightToLeft;
}

bool IsRightToLeftPage(
    base::span<const chrome_pdf::AccessibilityTextRunInfo> text_runs) {
  size_t rtl_chars = 0;
  size_t ltr_chars = 0;
  for (const auto& run : text_runs) {
    if (IsRightToLeftRun(run)) {
      rtl_chars += run.len;
    } else if (run.direction ==
               chrome_pdf::AccessibilityTextDirection::kLeftToRight) {
      ltr_chars += run.len;
    }
  }
  return rtl_chars > ltr_chars;
}

bool IsVerticalTextDirection(chrome_pdf::AccessibilityTextDirection direction) {
  return direction == chrome_pdf::AccessibilityTextDirection::kTopToBottom ||
         direction == chrome_pdf::AccessibilityTextDirection::kBottomToTop;
}

std::optional<int> ParseRomanNumeral(std::string_view text) {
  if (text.empty() || !(std::ranges::all_of(text, base::IsAsciiLower<char>) ||
                        std::ranges::all_of(text, base::IsAsciiUpper<char>))) {
    return std::nullopt;
  }
  const std::string lower_text = base::ToLowerASCII(text);

  // Up to `kMaxRomanNumeralValue`, a numeral is an "x" for each ten in the tens
  // place, followed by the ones place, e.g. "xx" + "iv" for 24.
  int tens_place_value = 0;
  std::string_view ones_place = lower_text;
  while (ones_place.starts_with('x')) {
    tens_place_value += 10;
    ones_place.remove_prefix(1);
  }
  const auto ones_place_entry = kRomanNumeralOnesPlace.find(ones_place);
  if (ones_place_entry == kRomanNumeralOnesPlace.end() ||
      tens_place_value + ones_place_entry->second > kMaxRomanNumeralValue) {
    return std::nullopt;
  }
  return tens_place_value + ones_place_entry->second;
}

bool StartsWithLabelAndNumber(
    base::span<const chrome_pdf::AccessibilityCharInfo> chars) {
  constexpr auto kCodePoint =
      &chrome_pdf::AccessibilityCharInfo::unicode_character;
  // The label is a word in any script, followed by whitespace or a digit, so
  // that "B.1.2" isn't read as the word "B".
  auto it = std::ranges::find_if_not(chars, IsWhitespace);
  auto label_end =
      std::ranges::find_if_not(it, chars.end(), u_isalpha, kCodePoint);
  if (label_end == it ||
      (label_end != chars.end() && !IsWhitespace(*label_end) &&
       !u_isdigit(label_end->unicode_character))) {
    return false;
  }
  // The number has at least one digit, and may also have letters, dots and
  // hyphens, like "3A", "SPM.1" or "A-2".
  it = std::ranges::find_if_not(label_end, chars.end(), IsWhitespace);
  auto number_end = std::ranges::find_if_not(
      it, chars.end(),
      [](UChar32 c) { return u_isalnum(c) || c == '.' || c == '-'; },
      kCodePoint);
  if (std::ranges::none_of(it, number_end, u_isdigit, kCodePoint)) {
    return false;
  }
  // A lowercase letter after the number means the text reads on as a sentence.
  // Scripts without case always pass.
  it = std::ranges::find_if_not(number_end, chars.end(), IsWhitespace);
  return it == chars.end() || !u_islower(it->unicode_character);
}

}  // namespace pdf
