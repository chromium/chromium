// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_TEXT_UTILS_H_
#define COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_TEXT_UTILS_H_

#include <optional>
#include <string_view>

#include "base/containers/span.h"

namespace chrome_pdf {
enum class AccessibilityTextDirection;
struct AccessibilityCharInfo;
struct AccessibilityTextRunInfo;
}  // namespace chrome_pdf

namespace pdf {

// The largest value `ParseRomanNumeral()` accepts. Values from 40 ("XL") up
// aren't supported.
//
// Larger values need "L", "C", "D" or "M", which also spell words and
// abbreviations, e.g. "mix", "civ." or "CD".
inline constexpr int kMaxRomanNumeralValue = 39;  // "XXXIX"

// Returns whether `char_info` is a Unicode whitespace character.
bool IsWhitespace(const chrome_pdf::AccessibilityCharInfo& char_info);

// Returns whether `run` is horizontal left-to-right text.
bool IsLeftToRightRun(const chrome_pdf::AccessibilityTextRunInfo& run);

// Returns whether `run` is horizontal right-to-left text.
bool IsRightToLeftRun(const chrome_pdf::AccessibilityTextRunInfo& run);

// Returns whether `text_runs` has more right-to-left than explicit
// left-to-right characters. Ignores `kNone` (single-character) and vertical
// runs, defaulting to false on ties or when no directional horizontal runs are
// present.
bool IsRightToLeftPage(
    base::span<const chrome_pdf::AccessibilityTextRunInfo> text_runs);

// Returns whether `direction` represents vertical text.
bool IsVerticalTextDirection(chrome_pdf::AccessibilityTextDirection direction);

// Returns the value of `text` as a Roman numeral from 1 to
// `kMaxRomanNumeralValue`, or `std::nullopt` if it isn't one.
//
// Only standard forms in a single case are accepted, e.g. "iv" or "IV" but not
// "iiii", "IIII" or "iV".
std::optional<int> ParseRomanNumeral(std::string_view text);

// Returns whether `chars` start with a word and a number, like "Table 1:
// Results", "Tabla1." or "Table A-2", the way table captions do in many
// languages. A lowercase word right after the number, like "Table 2 shows the
// results", means body text, and so does a numbered paragraph like "B.1.2
// Results".
bool StartsWithLabelAndNumber(
    base::span<const chrome_pdf::AccessibilityCharInfo> chars);

}  // namespace pdf

#endif  // COMPONENTS_PDF_RENDERER_PDF_ACCESSIBILITY_TEXT_UTILS_H_
