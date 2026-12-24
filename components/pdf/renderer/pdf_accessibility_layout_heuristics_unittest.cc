// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Unit tests for page-level layout metrics, text run context, and block
// classification helpers in `pdf_accessibility_layout_heuristics.h`.

#include "components/pdf/renderer/pdf_accessibility_layout_heuristics.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "base/test/scoped_feature_list.h"
#include "components/pdf/renderer/pdf_accessibility_metrics.h"
#include "pdf/accessibility_structs.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/gfx/geometry/rect_f.h"

namespace pdf {

namespace {

using chrome_pdf::AccessibilityCharInfo;
using chrome_pdf::AccessibilityTextRunInfo;

constexpr float kPageWidth = 800.0f;
constexpr float kPageHeight = 1000.0f;
constexpr gfx::RectF kPageBounds(0, 0, kPageWidth, kPageHeight);
constexpr float kBodyFontSize = 12.0f;
constexpr float kMarkerFontSize = 8.0f;
constexpr uint32_t kBlack = 0xFF000000;
constexpr uint32_t kBlue = 0xFF0000FF;
constexpr int kNormalFontWeight = 400;
constexpr int kSemiBoldFontWeight = 600;
constexpr int kBoldFontWeight = 700;

HeuristicPageProperties MakePageProperties(float body_font_size = kBodyFontSize,
                                           float page_height = kPageHeight) {
  HeuristicPageProperties props = ComputeHeuristicPageProperties(
      {}, {}, gfx::RectF(0, 0, kPageWidth, page_height));
  props.median_font_size = body_font_size;
  props.heading_font_size_threshold = body_font_size * 1.2f;
  props.body_text_color = kBlack;
  return props;
}

std::vector<AccessibilityCharInfo> MakeChars(std::string_view text) {
  std::vector<AccessibilityCharInfo> chars;
  chars.reserve(text.size());
  for (unsigned char c : text) {
    chars.push_back({.unicode_character = c, .char_width = 8.0});
  }
  return chars;
}

AccessibilityTextRunInfo MakeRun(const gfx::RectF& bounds,
                                 float font_size = kBodyFontSize,
                                 int font_weight = kNormalFontWeight,
                                 std::string_view font_name = "Arial",
                                 uint32_t color = kBlack) {
  AccessibilityTextRunInfo run;
  run.bounds = bounds;
  run.direction = chrome_pdf::AccessibilityTextDirection::kLeftToRight;
  run.style.font_size = font_size;
  run.style.font_weight = font_weight;
  run.style.font_name = std::string(font_name);
  run.style.fill_color = color;
  return run;
}

AccessibilityTextRunInfo MakeMarkerRun(const gfx::RectF& bounds) {
  AccessibilityTextRunInfo run = MakeRun(bounds, kMarkerFontSize);
  run.len = 1;
  return run;
}

struct HeaderFooterResult {
  HeaderFooterRole role;
  PageNumberKind page_number_kind;
};

HeaderFooterResult ClassifyHeaderFooter(
    const AccessibilityTextRunInfo& run,
    std::string_view text,
    const HeuristicPageProperties& props,
    const AccessibilityTextRunInfo* next_run = nullptr) {
  const auto chars = MakeChars(text);
  PageNumberKind kind;
  const HeaderFooterRole role = GetHeaderFooterRole(
      {.run = raw_ref(run), .next_run = next_run, .chars = chars}, props,
      &kind);
  return {.role = role, .page_number_kind = kind};
}

struct RunSize {
  float font_size;
  uint32_t char_count;
};

float MedianFontSize(base::span<const RunSize> sizes) {
  std::vector<AccessibilityTextRunInfo> runs;
  runs.reserve(sizes.size());
  for (const auto& [font_size, char_count] : sizes) {
    auto& run = runs.emplace_back();
    run.style.font_size = font_size;
    run.len = char_count;
  }
  return ComputeHeuristicPageProperties(runs, {}, kPageBounds).median_font_size;
}

bool FontsMatch(std::string_view first, std::string_view second) {
  chrome_pdf::AccessibilityTextStyleInfo style1;
  style1.font_name = first;
  chrome_pdf::AccessibilityTextStyleInfo style2;
  style2.font_name = second;
  return AreStylesAndFontsEquivalent(style1, style2);
}

ui::AXNodeData MakeBlockNode(ax::mojom::Role role, const gfx::RectF& bounds) {
  ui::AXNodeData node;
  node.role = role;
  node.relative_bounds.bounds = bounds;
  return node;
}

std::optional<bool> BreakBefore(ui::AXNodeData& block,
                                const AccessibilityTextRunInfo& next,
                                std::string_view next_text,
                                bool large_gap = false) {
  auto current = MakeRun(block.relative_bounds.bounds);
  auto chars = MakeChars(next_text);
  return BreakAtHeaderFooterBoundary(
      {.run = raw_ref(current), .next_run = &next},
      {.run = raw_ref(next), .previous_run = &current, .chars = chars},
      MakePageProperties(), large_gap, &block);
}

class PdfAccessibilityHeuristicLayoutTest : public testing::Test {
 private:
  base::test::ScopedFeatureList feature_list_{
      features::kPdfAccessibilityHeuristicEnhancements};
};

class PdfAccessibilityHeuristicLayoutDisabledTest : public testing::Test {
 private:
  base::test::ScopedFeatureList feature_list_{
      {},
      {features::kPdfAccessibilityHeuristicEnhancements}};
};

TEST_F(PdfAccessibilityHeuristicLayoutTest, TextRunNeighborsAndCharacters) {
  std::array<AccessibilityTextRunInfo, 3> runs;
  runs[0].len = 3;
  runs[1].len = 2;
  runs[2].len = 4;
  const auto chars = MakeChars("OneIsLast");
  constexpr auto kStarts = std::to_array<uint32_t>({0, 3, 5});
  const base::flat_set<size_t> empty;
  const PageLayoutData layout{.text_runs = runs,
                              .chars = chars,
                              .text_run_start_indices = kStarts,
                              .table_text_run_indices = raw_ref(empty),
                              .above_table_text_run_indices = raw_ref(empty)};

  const auto first = GetTextRunContext(layout, 0);
  EXPECT_EQ(first.previous_run, nullptr);
  EXPECT_EQ(first.next_run, &runs[1]);
  EXPECT_EQ(GetTrimmedText(first.chars), "One");
  EXPECT_EQ(GetTrimmedText(first.next_chars), "Is");

  const auto middle = GetTextRunContext(layout, 1);
  EXPECT_EQ(middle.previous_run, &runs[0]);
  EXPECT_EQ(&*middle.run, &runs[1]);
  EXPECT_EQ(middle.next_run, &runs[2]);
  EXPECT_EQ(GetTrimmedText(middle.chars), "Is");
  EXPECT_EQ(GetTrimmedText(middle.next_chars), "Last");

  const auto last = GetTextRunContext(layout, 2);
  EXPECT_EQ(last.previous_run, &runs[1]);
  EXPECT_EQ(last.next_run, nullptr);
  EXPECT_EQ(GetTrimmedText(last.chars), "Last");
  EXPECT_TRUE(last.next_chars.empty());
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, TextRunNeighborsRespectTables) {
  std::array<AccessibilityTextRunInfo, 7> runs;
  for (auto& run : runs) {
    run.len = 1;
  }
  const auto chars = MakeChars("ABCDEFG");
  constexpr auto kStarts = std::to_array<uint32_t>({0, 1, 2, 3, 4, 5, 6});
  const base::flat_set<size_t> table = {1, 2, 3, 4, 5};
  const base::flat_set<size_t> above_table = {0};
  const PageLayoutData layout{
      .text_runs = runs,
      .chars = chars,
      .text_run_start_indices = kStarts,
      .table_text_run_indices = raw_ref(table),
      .above_table_text_run_indices = raw_ref(above_table)};

  const auto before = GetTextRunContext(layout, 0);
  EXPECT_TRUE(before.is_above_table);
  EXPECT_EQ(before.next_run, nullptr);
  EXPECT_TRUE(before.next_chars.empty());
  const auto after = GetTextRunContext(layout, 6);
  EXPECT_FALSE(after.is_above_table);
  EXPECT_EQ(after.previous_run, nullptr);

  // PDFium interleaved another cell's runs with this cell's text.
  constexpr auto kCellRuns = std::to_array<size_t>({1, 3, 5});
  PageLayoutData cell = layout;
  cell.active_cell_text_run_indices = kCellRuns;
  const auto middle = GetTextRunContext(cell, 3);
  EXPECT_EQ(middle.previous_run, &runs[1]);
  EXPECT_EQ(middle.next_run, &runs[5]);
  EXPECT_EQ(GetTrimmedText(middle.chars), "D");
  EXPECT_EQ(GetTrimmedText(middle.next_chars), "F");
  EXPECT_EQ(GetTextRunContext(cell, 1).previous_run, nullptr);
  EXPECT_EQ(GetTextRunContext(cell, 5).next_run, nullptr);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, FootnoteSymbolButNotPunctuation) {
  auto host = MakeRun(gfx::RectF(20, 100, 100, 20));
  auto marker = MakeMarkerRun(gfx::RectF(120, 96, 10, 10));
  const TextRunContext context{.run = raw_ref(marker), .previous_run = &host};
  EXPECT_EQ(GetTextPosition(context, MakeChars("*")),
            ax::mojom::TextPosition::kSuperscript);
  EXPECT_EQ(GetTextPosition(context, MakeChars(",")),
            ax::mojom::TextPosition::kNone);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, TextPositionPrefersPreviousHost) {
  // The marker is raised relative to the previous run and lowered relative to
  // the next run.
  auto previous = MakeRun(gfx::RectF(20, 100, 100, 20));
  auto marker = MakeMarkerRun(gfx::RectF(120, 96, 10, 10));
  auto next = MakeRun(gfx::RectF(130, 84, 100, 20));
  const auto chars = MakeChars("2");
  EXPECT_EQ(GetTextPosition({.run = raw_ref(marker),
                             .previous_run = &previous,
                             .next_run = &next},
                            chars),
            ax::mojom::TextPosition::kSuperscript);
  EXPECT_EQ(GetTextPosition({.run = raw_ref(marker), .next_run = &next}, chars),
            ax::mojom::TextPosition::kSubscript);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, BackwardJumpsBreakParagraphs) {
  auto run = MakeRun(gfx::RectF(200, 200, 100, 12));
  auto left = MakeRun(gfx::RectF(50, 200, 100, 12));
  auto above = MakeRun(gfx::RectF(200, 185, 100, 12));
  EXPECT_TRUE(BreakParagraphByLineSpacing(
      {.run = raw_ref(run), .next_run = &left}, 20.0f));
  EXPECT_TRUE(BreakParagraphByLineSpacing(
      {.run = raw_ref(run), .next_run = &above}, 20.0f));
}

TEST_F(PdfAccessibilityHeuristicLayoutTest,
       MissingSpacingThresholdUsesLineHeight) {
  auto run = MakeRun(gfx::RectF(20, 100, 100, 20));
  auto nearby = MakeRun(gfx::RectF(20, 122, 100, 20));
  auto distant = MakeRun(gfx::RectF(20, 130, 100, 20));
  EXPECT_FALSE(BreakParagraphByLineSpacing(
      {.run = raw_ref(run), .next_run = &nearby}, 0.0f));
  EXPECT_TRUE(BreakParagraphByLineSpacing(
      {.run = raw_ref(run), .next_run = &distant}, 0.0f));
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, RaisedMarkerUsesHostLineSpacing) {
  auto host = MakeRun(gfx::RectF(20, 100, 100, 20));
  auto marker = MakeMarkerRun(gfx::RectF(120, 96, 10, 10));
  auto next = MakeRun(gfx::RectF(20, 122, 100, 20));
  // The gap is 22 pixels from the host but 26 from the raised marker.
  const TextRunContext context{
      .run = raw_ref(marker), .previous_run = &host, .next_run = &next};
  EXPECT_FALSE(BreakParagraphByLineSpacing(context, 24.0f));
  EXPECT_TRUE(BreakParagraphByLineSpacing(context, 20.0f));
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, PageNumberKinds) {
  struct TestCase {
    std::string_view text;
    float width;
    PageNumberKind kind;
  };
  constexpr auto kCases = std::to_array<TestCase>({
      {"", 50.0f, PageNumberKind::kNone},
      {"   ", 50.0f, PageNumberKind::kNone},
      {"42", 20.0f, PageNumberKind::kPureNumber},
      {"  iv  ", 20.0f, PageNumberKind::kPureNumber},
      {"I", 10.0f, PageNumberKind::kNone},
      {"I think so", 80.0f, PageNumberKind::kNone},
      {"iv | Preface", 80.0f, PageNumberKind::kNarrowWithNumber},
      {"Page 3 of 10", 120.0f, PageNumberKind::kNarrowWithNumber},
      {"Page 3 of 10", 200.0f, PageNumberKind::kNarrowWithNumber},
      {"Page 3 of 10", 250.0f, PageNumberKind::kNone},
      {"Page 3 of 10", 0.0f, PageNumberKind::kNone},
  });
  auto props = MakePageProperties();
  props.max_page_number_width = 200.0f;
  for (const auto& test : kCases) {
    SCOPED_TRACE(::testing::Message() << test.text << " width " << test.width);
    const auto run = MakeRun(gfx::RectF(50, 920, test.width, 12));
    EXPECT_EQ(ClassifyHeaderFooter(run, test.text, props).page_number_kind,
              test.kind);
  }
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, MedianFontSizeByCharacterCount) {
  // On a sparse cover page, use the subtitle size so the title stands out.
  EXPECT_FLOAT_EQ(MedianFontSize({{36.0f, 40}, {36.0f, 40}, {28.0f, 15}}),
                  28.0f);

  // On a dense page, prefer body text even when a table has more characters.
  EXPECT_FLOAT_EQ(
      MedianFontSize(
          {{16.0f, 20}, {8.0f, 150}, {10.0f, 75}, {8.0f, 150}, {10.0f, 75}}),
      10.0f);

  // Ignore tiny leader dots even when they outnumber the body text.
  EXPECT_FLOAT_EQ(
      MedianFontSize({{16.0f, 20}, {10.0f, 100}, {1.5f, 100}, {1.5f, 100}}),
      10.0f);

  // A sparse page favors the smaller size only if it exceeds the minimum.
  EXPECT_FLOAT_EQ(MedianFontSize({{16.0f, 15}, {10.0f, 100}, {4.0f, 20}}),
                  10.0f);

  // Uncontested dominant font size.
  EXPECT_FLOAT_EQ(MedianFontSize({{24.0f, 10}, {24.0f, 10}, {12.0f, 500}}),
                  12.0f);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, GraphicLabelsDoNotSkewBodyStyle) {
  auto short_run = MakeRun(gfx::RectF(100, 200, 80, 12));
  short_run.len = 10;
  auto long_run = MakeRun(gfx::RectF(100, 240, 400, 12), kBodyFontSize,
                          kNormalFontWeight, "Arial", kBlue);
  long_run.len = 50;
  auto label = MakeRun(gfx::RectF(100, 220, 600, 8), 8.0f);
  label.len = 200;
  // Outside the graphic, blue has more characters but fewer runs than black.
  const auto props = ComputeHeuristicPageProperties(
      {short_run, label, label, long_run, short_run},
      {{.text_range = {.index = 1, .count = 2}}}, kPageBounds);
  EXPECT_FLOAT_EQ(props.median_font_size, kBodyFontSize);
  EXPECT_EQ(props.body_text_color, kBlue);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, PredominantlyRightToLeftPage) {
  auto ltr = MakeRun(gfx::RectF(100, 200, 80, 12));
  ltr.len = 10;
  auto rtl = MakeRun(gfx::RectF(100, 220, 160, 12));
  rtl.direction = chrome_pdf::AccessibilityTextDirection::kRightToLeft;
  rtl.len = 20;

  EXPECT_TRUE(
      ComputeHeuristicPageProperties({ltr, rtl}, {}, kPageBounds).is_rtl);
  EXPECT_FALSE(ComputeHeuristicPageProperties({ltr}, {}, kPageBounds).is_rtl);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, BodyMarginsAndParagraphSpacing) {
  const std::vector<AccessibilityTextRunInfo> runs = {
      MakeRun(gfx::RectF(0, 20, 800, 12)),
      MakeRun(gfx::RectF(50, 200, 700, 12)),
      MakeRun(gfx::RectF(5, 220, 20, 12)),
      MakeRun(gfx::RectF(760, 240, 20, 12)),
      MakeRun(gfx::RectF(100, 260, 200, 12)),
      MakeRun(gfx::RectF(0, 950, 800, 12)),
  };
  const auto props = ComputeHeuristicPageProperties(runs, {}, kPageBounds);
  EXPECT_FLOAT_EQ(props.left_margin, 50.0f);
  EXPECT_FLOAT_EQ(props.right_margin, 750.0f);
  // The two large gaps around the body don't change the median spacing of 20.
  EXPECT_FLOAT_EQ(props.paragraph_spacing_threshold, 24.0f);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, GetHeadingLevelFromSize) {
  std::map<float, int> empty;
  EXPECT_EQ(GetHeadingLevelFromSize(empty, 18.0f), 0);

  std::map<float, int> mapping = {{14.0f, 3}, {18.0f, 2}, {24.0f, 1}};
  EXPECT_EQ(GetHeadingLevelFromSize(mapping, 24.0f), 1);
  EXPECT_EQ(GetHeadingLevelFromSize(mapping, 23.5f), 1);
  EXPECT_EQ(GetHeadingLevelFromSize(mapping, 18.8f), 2);
  EXPECT_EQ(GetHeadingLevelFromSize(mapping, 14.0f), 3);
  EXPECT_EQ(GetHeadingLevelFromSize(mapping, 12.0f), 0);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, FontSubsetEquivalence) {
  EXPECT_TRUE(FontsMatch("ArialMT", "ArialMT"));
  EXPECT_TRUE(FontsMatch("ABCDEF+ArialMT", "ArialMT"));
  EXPECT_FALSE(FontsMatch("ABCDEF+ArialMT", "ABCDEF+TimesNewRomanPSMT"));
  EXPECT_FALSE(FontsMatch("abcdef+ArialMT", "ArialMT"));
  EXPECT_FALSE(FontsMatch("ABCDE+ArialMT", "ArialMT"));
  EXPECT_FALSE(FontsMatch("ABCDEF+", ""));
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, RunningTextMustBeSmallerThanBody) {
  const HeuristicPageProperties props = MakePageProperties();

  // Small text in the top margin is a header.
  const auto header = ClassifyHeaderFooter(
      MakeRun(gfx::RectF(50, 20, 120, 10), 10.0f), "Running Header", props);
  EXPECT_EQ(header.role, HeaderFooterRole::kHeader);
  EXPECT_EQ(header.page_number_kind, PageNumberKind::kNone);

  // Body-sized non-page-number text in bottom margin is rejected.
  const auto body_footer =
      ClassifyHeaderFooter(MakeRun(gfx::RectF(50, 960, 200, 12), kBodyFontSize),
                           "Body spilling into footer", props);
  EXPECT_EQ(body_footer.role, HeaderFooterRole::kNone);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, LargeFooterNumberMustStandAlone) {
  const auto props = MakePageProperties();
  // Lone numeral in bottom margin larger than body text is still a footer.
  const auto large_num_run = MakeRun(gfx::RectF(400, 920, 20, 18), 18.0f);
  const auto lone = ClassifyHeaderFooter(large_num_run, "12", props);
  EXPECT_EQ(lone.role, HeaderFooterRole::kFooter);
  EXPECT_EQ(lone.page_number_kind, PageNumberKind::kPureNumber);

  // Same large numeral with a neighbor on the same line is a section number,
  // not a page number footer.
  const auto next_run = MakeRun(gfx::RectF(430, 920, 100, 18), 18.0f);
  EXPECT_EQ(ClassifyHeaderFooter(large_num_run, "12", props, &next_run).role,
            HeaderFooterRole::kNone);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, SuperscriptIsNotAPageHeader) {
  const auto props = MakePageProperties();
  const auto sup_run = MakeMarkerRun(gfx::RectF(100, 20, 6, 8));
  const auto host_run = MakeRun(gfx::RectF(106, 24, 60, 12), 12.0f);
  EXPECT_EQ(ClassifyHeaderFooter(sup_run, "1", props, &host_run).role,
            HeaderFooterRole::kNone);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, RomanPageNumbersInFooterMargin) {
  // Between 90% and 95% of the page height, only page numbers are footers.
  struct TestCase {
    std::string_view text;
    HeaderFooterRole role;
    PageNumberKind kind;
  };
  constexpr auto kCases = std::to_array<TestCase>({
      {"Page iv", HeaderFooterRole::kFooter, PageNumberKind::kNarrowWithNumber},
      {"- iv -", HeaderFooterRole::kFooter, PageNumberKind::kNarrowWithNumber},
      {"MIX", HeaderFooterRole::kNone, PageNumberKind::kNone},
      {"iiii", HeaderFooterRole::kNone, PageNumberKind::kNone},
      {"so did I", HeaderFooterRole::kNone, PageNumberKind::kNone},
  });
  const auto props = MakePageProperties(10.0f);
  const auto run = MakeRun(gfx::RectF(50, 920, 60, 10), 8.0f);
  for (const auto& test : kCases) {
    SCOPED_TRACE(test.text);
    const auto result = ClassifyHeaderFooter(run, test.text, props);
    EXPECT_EQ(result.role, test.role);
    EXPECT_EQ(result.page_number_kind, test.kind);
  }
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, ShortPageDisablesHeaders) {
  const auto short_page = MakePageProperties(10.0f, /*page_height=*/80.0f);
  const auto normal_page = MakePageProperties(10.0f);
  // The page number fits entirely in the top margin even on the short page.
  const auto run = MakeRun(gfx::RectF(50, 1, 20, 6), 10.0f);
  const auto normal = ClassifyHeaderFooter(run, "42", normal_page);
  EXPECT_EQ(normal.role, HeaderFooterRole::kHeader);
  EXPECT_EQ(normal.page_number_kind, PageNumberKind::kPureNumber);
  const auto short_result = ClassifyHeaderFooter(run, "42", short_page);
  EXPECT_EQ(short_result.role, HeaderFooterRole::kNone);
  EXPECT_EQ(short_result.page_number_kind, PageNumberKind::kNone);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, HeadingSizePrecedesCapsAndBold) {
  const auto props = MakePageProperties();
  auto chars = MakeChars("CHAPTER ONE");
  auto caps = MakeRun(gfx::RectF(50, 100, 150, 14), 14.0f, kBoldFontWeight);
  auto large = MakeRun(gfx::RectF(50, 100, 150, 18), 18.0f, kBoldFontWeight);
  EXPECT_EQ(ClassifyHeading({.run = raw_ref(caps), .chars = chars}, props),
            HeadingClassifier::kAllUppercase);
  EXPECT_EQ(ClassifyHeading({.run = raw_ref(large), .chars = chars}, props),
            HeadingClassifier::kFontSize);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, HeadingStyleSignals) {
  struct TestCase {
    int weight;
    std::string_view font;
    uint32_t color;
    HeadingClassifier classifier;
  };
  constexpr auto kCases = std::to_array<TestCase>({
      {kBoldFontWeight, "Arial", kBlack, HeadingClassifier::kBoldStyle},
      {kSemiBoldFontWeight, "Arial", kBlack,
       HeadingClassifier::kSemiBoldWeight},
      {kNormalFontWeight, "MyFont-Bold", kBlack, HeadingClassifier::kFontName},
      {kNormalFontWeight, "Arial", kBlue, HeadingClassifier::kTextColor},
  });
  const auto props = MakePageProperties();
  auto chars = MakeChars("Section Title");
  for (const auto& test : kCases) {
    SCOPED_TRACE(::testing::PrintToString(test.classifier));
    auto run = MakeRun(gfx::RectF(50, 100, 150, 14), 14.0f, test.weight,
                       test.font, test.color);
    EXPECT_EQ(
        GetHeadingClassifier({.run = raw_ref(run), .chars = chars}, props),
        test.classifier);
  }
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, SameStyleHeadingContinuations) {
  struct TestCase {
    std::string_view text;
    std::string_view next_text;
    float size;
    int weight;
    float next_y;
    HeadingClassifier classifier;
  };
  constexpr auto kCases = std::to_array<TestCase>({
      // Only all-caps text stands out from a new line in the same style.
      {"bold1", "bold2", 10.0f, kBoldFontWeight, 30, HeadingClassifier::kNone},
      {"weight1", "weight2", 10.0f, kSemiBoldFontWeight, 30,
       HeadingClassifier::kNone},
      {"HEADING", "body", 10.0f, kNormalFontWeight, 30,
       HeadingClassifier::kAllUppercase},
      // Labels and acronyms followed by other text on the same line.
      {"8B", "0.0550", 11.5f, kNormalFontWeight, 0, HeadingClassifier::kNone},
      {"A.1 ", "Bold paragraph text", 10.0f, kBoldFontWeight, 0,
       HeadingClassifier::kNone},
      {"HEADING", "normal", 10.0f, kNormalFontWeight, 0,
       HeadingClassifier::kNone},
  });
  const auto props = MakePageProperties(10.0f);
  for (const auto& test : kCases) {
    SCOPED_TRACE(test.next_text);
    auto run = MakeRun(gfx::RectF(0, 0, 50, 10), test.size, test.weight);
    auto next =
        MakeRun(gfx::RectF(60, test.next_y, 190, 10), test.size, test.weight);
    auto chars = MakeChars(test.text);
    auto next_chars = MakeChars(test.next_text);
    EXPECT_EQ(ClassifyHeading({.run = raw_ref(run),
                               .next_run = &next,
                               .chars = chars,
                               .next_chars = next_chars},
                              props),
              test.classifier);
  }
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, BoldLastRunNeedsTableBelow) {
  const auto props = MakePageProperties();
  auto heading_chars = MakeChars("Section Title");
  auto table_title_run =
      MakeRun(gfx::RectF(50, 100, 150, 12), kBodyFontSize, kBoldFontWeight);
  EXPECT_EQ(
      GetHeadingClassifier(
          {.run = raw_ref(table_title_run), .chars = heading_chars}, props),
      HeadingClassifier::kNone);
  EXPECT_EQ(GetHeadingClassifier({.run = raw_ref(table_title_run),
                                  .chars = heading_chars,
                                  .is_above_table = true},
                                 props),
            HeadingClassifier::kBoldStyle);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest,
       SmallStyledTextAndSingleUppercaseLettersAreNotHeadings) {
  const auto props = MakePageProperties(10.0f);
  auto next_line = MakeRun(gfx::RectF(50, 200, 200, 12), 10.0f);
  struct TestCase {
    std::string_view text;
    float font_size;
    int font_weight;
  };
  constexpr auto kCases = std::to_array<TestCase>({
      {"bold", 8.0f, kBoldFontWeight},
      {"CAPS", 8.0f, kNormalFontWeight},
      {"1A", 10.0f, kNormalFontWeight},
  });
  for (const auto& test : kCases) {
    SCOPED_TRACE(test.text);
    auto run =
        MakeRun(gfx::RectF(50, 100, 40, 12), test.font_size, test.font_weight);
    auto chars = MakeChars(test.text);
    EXPECT_EQ(GetHeadingClassifier(
                  {.run = raw_ref(run), .next_run = &next_line, .chars = chars},
                  props),
              HeadingClassifier::kNone);
  }
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, IsInSideMargin) {
  const HeuristicPageProperties props = MakePageProperties();

  EXPECT_TRUE(IsInSideMargin(MakeRun(gfx::RectF(10, 400, 40, 12)), props));
  EXPECT_TRUE(IsInSideMargin(MakeRun(gfx::RectF(740, 400, 40, 12)), props));
  // Body area.
  EXPECT_FALSE(IsInSideMargin(MakeRun(gfx::RectF(200, 400, 100, 12)), props));
  // In margin but wider than `max_page_number_width`.
  EXPECT_FALSE(IsInSideMargin(MakeRun(gfx::RectF(740, 400, 300, 12)), props));
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, BodyToMarginBreaksWithoutLargeGap) {
  auto body =
      MakeBlockNode(ax::mojom::Role::kParagraph, gfx::RectF(100, 200, 300, 12));
  auto header = MakeRun(gfx::RectF(100, 20, 100, 10), 10.0f);
  auto number = MakeRun(gfx::RectF(400, 920, 20, 12));
  auto side = MakeRun(gfx::RectF(10, 400, 40, 12));
  auto next_line = MakeRun(gfx::RectF(100, 215, 300, 12));
  EXPECT_EQ(BreakBefore(body, header, "Header"), true);
  EXPECT_EQ(BreakBefore(body, number, "5"), true);
  EXPECT_EQ(BreakBefore(body, side, "Note"), true);
  EXPECT_FALSE(BreakBefore(body, next_line, "Body text").has_value());
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, NarrowNumberedFooterNeedsLargeGap) {
  auto body =
      MakeBlockNode(ax::mojom::Role::kParagraph, gfx::RectF(100, 900, 300, 12));
  auto footer = MakeRun(gfx::RectF(400, 920, 80, 12));
  EXPECT_FALSE(BreakBefore(body, footer, "Page 5").has_value());
  EXPECT_EQ(BreakBefore(body, footer, "Page 5", /*large_gap=*/true), true);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, SideMarginRunsBreakOnlyOnLargeGap) {
  auto side = MakeBlockNode(ax::mojom::Role::kSectionFooter,
                            gfx::RectF(10, 400, 40, 12));
  auto next = MakeRun(gfx::RectF(10, 420, 40, 12));
  EXPECT_EQ(BreakBefore(side, next, "Note"), false);
  EXPECT_EQ(BreakBefore(side, next, "Note", /*large_gap=*/true), true);
}

TEST_F(PdfAccessibilityHeuristicLayoutTest, NearbyBodyTextDemotesHeader) {
  auto header = MakeBlockNode(ax::mojom::Role::kSectionHeader,
                              gfx::RectF(100, 20, 100, 10));
  auto body = MakeRun(gfx::RectF(100, 200, 300, 12));
  EXPECT_EQ(BreakBefore(header, body, "Body text"), false);
  EXPECT_EQ(header.role, ax::mojom::Role::kParagraph);
}

TEST_F(PdfAccessibilityHeuristicLayoutDisabledTest, MedianCountsRuns) {
  // Two short title runs outvote a single long body run.
  EXPECT_FLOAT_EQ(MedianFontSize({{24.0f, 10}, {24.0f, 10}, {12.0f, 500}}),
                  24.0f);
}

TEST_F(PdfAccessibilityHeuristicLayoutDisabledTest,
       OnlySizeIdentifiesHeadings) {
  const auto props = MakePageProperties();
  auto chars = MakeChars("CHAPTER ONE");
  auto styled = MakeRun(gfx::RectF(50, 100, 150, 14), 14.0f, kBoldFontWeight);
  auto large = MakeRun(gfx::RectF(50, 100, 150, 18), 18.0f, kBoldFontWeight);
  EXPECT_EQ(ClassifyHeading({.run = raw_ref(styled), .chars = chars}, props),
            HeadingClassifier::kNone);
  EXPECT_EQ(ClassifyHeading({.run = raw_ref(large), .chars = chars}, props),
            HeadingClassifier::kFontSize);
}

}  // namespace

}  // namespace pdf
