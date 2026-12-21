// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/pdf/renderer/pdf_accessibility_text_utils.h"

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "pdf/accessibility_structs.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace pdf {

namespace {

using chrome_pdf::AccessibilityCharInfo;
using chrome_pdf::AccessibilityTextDirection;
using chrome_pdf::AccessibilityTextRunInfo;

AccessibilityTextRunInfo CreateTextRun(AccessibilityTextDirection direction,
                                       uint32_t len) {
  AccessibilityTextRunInfo run;
  run.direction = direction;
  run.len = len;
  return run;
}

// Returns a character for each code point in the UTF-8 `text`.
std::vector<AccessibilityCharInfo> CreateChars(std::string_view text) {
  std::vector<AccessibilityCharInfo> chars;
  for (size_t i = 0; i < text.size(); ++i) {
    base_icu::UChar32 code_point;
    CHECK(base::ReadUnicodeCharacter(text, &i, &code_point));
    chars.push_back({.unicode_character = static_cast<uint32_t>(code_point)});
  }
  return chars;
}

TEST(PdfAccessibilityTextUtilsTest, IsRightToLeftRun) {
  AccessibilityTextRunInfo run;
  run.direction = AccessibilityTextDirection::kRightToLeft;
  EXPECT_TRUE(IsRightToLeftRun(run));
  run.direction = AccessibilityTextDirection::kNone;
  EXPECT_FALSE(IsRightToLeftRun(run));
  run.direction = AccessibilityTextDirection::kLeftToRight;
  EXPECT_FALSE(IsRightToLeftRun(run));
  run.direction = AccessibilityTextDirection::kTopToBottom;
  EXPECT_FALSE(IsRightToLeftRun(run));
  run.direction = AccessibilityTextDirection::kBottomToTop;
  EXPECT_FALSE(IsRightToLeftRun(run));
}

TEST(PdfAccessibilityTextUtilsTest, IsRightToLeftPage) {
  EXPECT_FALSE(IsRightToLeftPage({}));

  EXPECT_TRUE(IsRightToLeftPage(
      std::array{CreateTextRun(AccessibilityTextDirection::kRightToLeft, 5)}));
  EXPECT_FALSE(IsRightToLeftPage(
      std::array{CreateTextRun(AccessibilityTextDirection::kLeftToRight, 5)}));

  // Ties default to false (LTR).
  EXPECT_FALSE(IsRightToLeftPage(
      std::array{CreateTextRun(AccessibilityTextDirection::kRightToLeft, 5),
                 CreateTextRun(AccessibilityTextDirection::kLeftToRight, 5)}));

  // Character length determines direction, not run count (e.g., short LTR
  // numbers do not outvote a longer RTL line).
  EXPECT_TRUE(IsRightToLeftPage(
      std::array{CreateTextRun(AccessibilityTextDirection::kLeftToRight, 2),
                 CreateTextRun(AccessibilityTextDirection::kLeftToRight, 2),
                 CreateTextRun(AccessibilityTextDirection::kLeftToRight, 2),
                 CreateTextRun(AccessibilityTextDirection::kRightToLeft, 10)}));
  EXPECT_FALSE(IsRightToLeftPage(
      std::array{CreateTextRun(AccessibilityTextDirection::kRightToLeft, 2),
                 CreateTextRun(AccessibilityTextDirection::kRightToLeft, 2),
                 CreateTextRun(AccessibilityTextDirection::kLeftToRight, 10)}));

  // Neutral (`kNone`) and vertical runs are ignored.
  EXPECT_TRUE(IsRightToLeftPage(
      std::array{CreateTextRun(AccessibilityTextDirection::kRightToLeft, 3),
                 CreateTextRun(AccessibilityTextDirection::kNone, 10),
                 CreateTextRun(AccessibilityTextDirection::kTopToBottom, 10),
                 CreateTextRun(AccessibilityTextDirection::kBottomToTop, 10)}));
  EXPECT_FALSE(IsRightToLeftPage(
      std::array{CreateTextRun(AccessibilityTextDirection::kNone, 5),
                 CreateTextRun(AccessibilityTextDirection::kTopToBottom, 5),
                 CreateTextRun(AccessibilityTextDirection::kBottomToTop, 5)}));

  // Zero-length runs do not contribute.
  EXPECT_FALSE(IsRightToLeftPage(
      std::array{CreateTextRun(AccessibilityTextDirection::kRightToLeft, 0)}));
}

TEST(PdfAccessibilityTextUtilsTest, IsVerticalTextDirection) {
  EXPECT_TRUE(
      IsVerticalTextDirection(AccessibilityTextDirection::kTopToBottom));
  EXPECT_TRUE(
      IsVerticalTextDirection(AccessibilityTextDirection::kBottomToTop));
  EXPECT_FALSE(IsVerticalTextDirection(AccessibilityTextDirection::kNone));
  EXPECT_FALSE(
      IsVerticalTextDirection(AccessibilityTextDirection::kLeftToRight));
  EXPECT_FALSE(
      IsVerticalTextDirection(AccessibilityTextDirection::kRightToLeft));
}

TEST(PdfAccessibilityTextUtilsTest, ParseRomanNumeralValid) {
  EXPECT_EQ(1, ParseRomanNumeral("i"));
  EXPECT_EQ(4, ParseRomanNumeral("iv"));
  EXPECT_EQ(9, ParseRomanNumeral("ix"));
  EXPECT_EQ(14, ParseRomanNumeral("xiv"));
  EXPECT_EQ(38, ParseRomanNumeral("xxxviii"));
  EXPECT_EQ(39, ParseRomanNumeral("xxxix"));
  EXPECT_EQ(1, ParseRomanNumeral("I"));
  EXPECT_EQ(4, ParseRomanNumeral("IV"));
  EXPECT_EQ(12, ParseRomanNumeral("XII"));
}

TEST(PdfAccessibilityTextUtilsTest, ParseRomanNumeralNonStandard) {
  EXPECT_FALSE(ParseRomanNumeral("iiii").has_value());
  EXPECT_FALSE(ParseRomanNumeral("vv").has_value());
  EXPECT_FALSE(ParseRomanNumeral("vx").has_value());
  EXPECT_FALSE(ParseRomanNumeral("iix").has_value());
  EXPECT_FALSE(ParseRomanNumeral("viv").has_value());
  EXPECT_FALSE(ParseRomanNumeral("ixi").has_value());
  EXPECT_FALSE(ParseRomanNumeral("IIII").has_value());
}

TEST(PdfAccessibilityTextUtilsTest, ParseRomanNumeralMixedCase) {
  EXPECT_FALSE(ParseRomanNumeral("iV").has_value());
  EXPECT_FALSE(ParseRomanNumeral("Iv").has_value());
  EXPECT_FALSE(ParseRomanNumeral("Xii").has_value());
}

// Values above `kMaxRomanNumeralValue` aren't supported, e.g. "xl", "mix" or
// "CD".
TEST(PdfAccessibilityTextUtilsTest, ParseRomanNumeralAboveMax) {
  EXPECT_FALSE(ParseRomanNumeral("xxxx").has_value());
  EXPECT_FALSE(ParseRomanNumeral("xl").has_value());
  EXPECT_FALSE(ParseRomanNumeral("l").has_value());
  EXPECT_FALSE(ParseRomanNumeral("mix").has_value());
  EXPECT_FALSE(ParseRomanNumeral("CD").has_value());
}

// Only the whole text is parsed, so a sentence or word that starts with "I"
// doesn't match.
TEST(PdfAccessibilityTextUtilsTest, ParseRomanNumeralStartsWithI) {
  EXPECT_FALSE(ParseRomanNumeral("I think so.").has_value());
  EXPECT_FALSE(ParseRomanNumeral("I'm").has_value());
  EXPECT_FALSE(ParseRomanNumeral("If").has_value());
}

TEST(PdfAccessibilityTextUtilsTest, ParseRomanNumeralInvalid) {
  EXPECT_FALSE(ParseRomanNumeral("").has_value());
  EXPECT_FALSE(ParseRomanNumeral("a").has_value());
  EXPECT_FALSE(ParseRomanNumeral("iv.").has_value());
  EXPECT_FALSE(ParseRomanNumeral(" iv").has_value());
  EXPECT_FALSE(ParseRomanNumeral("i v").has_value());
  EXPECT_FALSE(ParseRomanNumeral("1").has_value());
}

TEST(PdfAccessibilityTextUtilsTest, StartsWithLabelAndNumber) {
  static constexpr std::string_view kLabels[] = {
      "Table 1: Results",
      "Table 1: Results from the first experiment.",
      "Table 3",
      "  Table 2 ",
      "Tabla1. Resultados",
      "Tableau RID.1 | Évaluation",
      "Table 7.3 (continued)",
      "Table 3A (continued)",
      "Table A-2",
      "Table 2-1. Summary",
      "Table 2 Classification performance",
      "Table 1, continued",
      "Tableau 1 : répartition",
      "表2 实验结果",
      "第1表 結果",
      "Таблица 2. Данные",
      "Bảng 1. Cấu trúc",
  };
  for (std::string_view text : kLabels) {
    SCOPED_TRACE(text);
    EXPECT_TRUE(StartsWithLabelAndNumber(CreateChars(text)));
  }
}

TEST(PdfAccessibilityTextUtilsTest, StartsWithLabelAndNumberNotLabel) {
  static constexpr std::string_view kNotLabels[] = {
      "",
      "Table",
      "Table of contents",
      "Table 2 shows the results",
      "Table 2-3 show the results",
      "B.1.2 Results",
      "Tableau: Résumé",
      "5.1 Results",
      "2025",
      "Annex III",
  };
  for (std::string_view text : kNotLabels) {
    SCOPED_TRACE(text);
    EXPECT_FALSE(StartsWithLabelAndNumber(CreateChars(text)));
  }
}

}  // namespace

}  // namespace pdf
