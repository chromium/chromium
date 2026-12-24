// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Unit tests for list marker detection, nesting placement, marker naming, and
// list boundary checks in `pdf_accessibility_list_detector.h`.

#include "components/pdf/renderer/pdf_accessibility_list_detector.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "base/test/scoped_feature_list.h"
#include "components/pdf/renderer/pdf_accessibility_layout_heuristics.h"
#include "components/pdf/renderer/pdf_accessibility_metrics.h"
#include "pdf/accessibility_structs.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/gfx/geometry/rect_f.h"

namespace pdf {

namespace {

using CounterStyle = OrderedMarkerType::CounterStyle;

class TestPage {
 public:
  chrome_pdf::AccessibilityTextRunInfo& AddRun(std::u32string_view text,
                                               float x,
                                               float y) {
    auto& run = runs_.emplace_back();
    run.start_index = chars_.size();
    starts_.push_back(run.start_index);
    for (char32_t c : text) {
      chars_.push_back({.unicode_character = c, .char_width = 8});
      ++run.len;
    }
    run.bounds = gfx::RectF(x, y, run.len * 8.0f, 12);
    run.direction = chrome_pdf::AccessibilityTextDirection::kLeftToRight;
    run.style.font_size = 12;
    return run;
  }

  void AddStandalone(std::u32string_view marker,
                     std::u32string_view text,
                     float y) {
    AddRun(marker, 20, y);
    AddRun(text, 60, y);
  }

  TextRunContext Context(size_t index) const {
    return GetTextRunContext(Layout(), index);
  }

  std::string MarkerName(size_t index, const ListMarkerKind& kind) const {
    return GetListMarkerName(Context(index), kind);
  }

  ListMarkerKind Classify(size_t index) const {
    return ClassifyWithLevels(index, {});
  }

  ListMarkerKind ClassifyWithLevels(size_t index,
                                    base::span<const ListLevel> levels) const {
    const auto layout = Layout();
    std::optional<size_t> last_recorded;
    return ClassifyListMarker({.layout = raw_ref(layout),
                               .page_properties = raw_ref(properties_),
                               .list_levels = levels},
                              index, last_recorded);
  }

  bool BreakBefore(size_t index, const ListLevel& level) const {
    const auto layout = Layout();
    ui::AXNodeData item;
    item.role = ax::mojom::Role::kListItem;
    std::optional<size_t> last_recorded;
    return BreakAtListBoundary({.layout = raw_ref(layout),
                                .page_properties = raw_ref(properties_),
                                .list_levels = base::span_from_ref(level)},
                               index, &item, last_recorded);
  }

  void set_cell_runs(std::vector<size_t> cell_runs) {
    cell_runs_ = std::move(cell_runs);
  }

 private:
  PageLayoutData Layout() const {
    return {.text_runs = runs_,
            .chars = chars_,
            .text_run_start_indices = starts_,
            .table_text_run_indices = raw_ref(empty_),
            .above_table_text_run_indices = raw_ref(empty_),
            .active_cell_text_run_indices = cell_runs_};
  }

  const HeuristicPageProperties properties_{.paragraph_spacing_threshold = 24,
                                            .median_font_size = 12,
                                            .heading_font_size_threshold = 16};
  std::vector<chrome_pdf::AccessibilityTextRunInfo> runs_;
  std::vector<chrome_pdf::AccessibilityCharInfo> chars_;
  std::vector<uint32_t> starts_;
  std::vector<size_t> cell_runs_;
  const base::flat_set<size_t> empty_;
};

class PdfAccessibilityListDetectorTest : public testing::Test {
 private:
  base::test::ScopedFeatureList feature_list_{
      features::kPdfAccessibilityHeuristicEnhancements};
};

TEST_F(PdfAccessibilityListDetectorTest, StandaloneAndCombinedBullets) {
  TestPage page;
  page.AddRun(U"•", 20, 0);
  page.AddRun(U"First", 32, 0);
  page.AddRun(U"  •  Second", 20, 16);
  page.AddRun(U"•Third", 20, 32);
  page.AddRun(U"•", 20, 48);
  page.AddRun(U"Next line", 32, 64);
  page.AddRun(U"•", 20, 80);

  EXPECT_EQ(page.Classify(0).form, ListMarkerForm::kStandalone);
  const auto combined = page.Classify(2);
  EXPECT_EQ(combined.form, ListMarkerForm::kCombined);
  EXPECT_FALSE(combined.ordered_marker.has_value());
  const auto run = page.Context(2);
  const auto prefix = GetListMarkerPrefix(run.chars);
  EXPECT_EQ(prefix.char_count, 5u);
  EXPECT_EQ(prefix.marker_width, 8);
  EXPECT_EQ(GetCharsWidth(run.chars.first(prefix.char_count)), 40);
  EXPECT_EQ(GetListMarkerName(run, combined), "• ");
  EXPECT_EQ(page.Classify(3).form, ListMarkerForm::kNone);
  EXPECT_EQ(page.Classify(4).form, ListMarkerForm::kNone);
  EXPECT_EQ(page.Classify(6).form, ListMarkerForm::kNone);
}

TEST_F(PdfAccessibilityListDetectorTest, ArrowShapeAndPrivateUseBullets) {
  struct TestCase {
    std::u32string_view text;
    std::string_view name;
  };
  constexpr auto kCases = std::to_array<TestCase>({
      {U"▶", "▶ "},
      {U"►", "► "},
      {U"◆", "◆ "},
      {U"◗ Item", "◗ "},
      {U"\uF0B7", "• "},
      {U"\uF0A7", "▪ "},
  });
  for (const auto& [text, name] : kCases) {
    SCOPED_TRACE(name);
    TestPage page;
    if (text.size() == 1) {
      page.AddRun(text, 30, 44).bounds = gfx::RectF(30, 44, 4, 4);
      page.AddRun(U"Item", 45, 40);
    } else {
      page.AddRun(text, 30, 40);
    }
    const auto kind = page.Classify(0);
    ASSERT_EQ(kind.form, text.size() == 1 ? ListMarkerForm::kStandalone
                                          : ListMarkerForm::kCombined);
    EXPECT_EQ(page.MarkerName(0, kind), name);
  }
}

TEST_F(PdfAccessibilityListDetectorTest, DecorativeRowHasNoItemText) {
  TestPage page;
  page.AddRun(U"•", 30, 44);
  page.AddRun(U"•", 40, 44);
  page.AddRun(U"•", 50, 44);
  EXPECT_EQ(page.Classify(0).form, ListMarkerForm::kNone);
  EXPECT_EQ(page.Classify(1).form, ListMarkerForm::kNone);
  EXPECT_EQ(page.Classify(2).form, ListMarkerForm::kNone);
}

TEST_F(PdfAccessibilityListDetectorTest, RejectsRightToLeftMarkerOrItem) {
  constexpr auto kRtl = chrome_pdf::AccessibilityTextDirection::kRightToLeft;
  TestPage page;
  page.AddRun(U"• Item", 20, 0).direction = kRtl;
  page.AddRun(U"•", 20, 16);
  page.AddRun(U"Item", 40, 16).direction = kRtl;
  EXPECT_EQ(page.Classify(0).form, ListMarkerForm::kNone);
  EXPECT_EQ(page.Classify(1).form, ListMarkerForm::kNone);
}

TEST_F(PdfAccessibilityListDetectorTest, TrimCombinedMarkerAndWhitespace) {
  constexpr auto kChars = std::to_array<chrome_pdf::AccessibilityCharInfo>(
      {{' ', 2}, {'1', 4}, {'2', 6}, {'.', 3}, {' ', 2}, {'A', 8}});
  const auto chars = base::span(kChars);
  const auto prefix = GetListMarkerPrefix(chars);
  ASSERT_EQ(prefix.char_count, 5u);
  EXPECT_EQ(prefix.marker_width, 13);
  chrome_pdf::AccessibilityTextRunInfo run;
  run.start_index = 42;
  run.len = chars.size();
  run.bounds = gfx::RectF(20, 16, 25, 12);
  TrimTextRunPrefix(prefix.char_count,
                    GetCharsWidth(chars.first(prefix.char_count)), run);
  EXPECT_EQ(run.start_index, 47u);
  EXPECT_EQ(run.len, 1u);
  EXPECT_EQ(run.bounds, gfx::RectF(37, 16, 8, 12));
}

TEST_F(PdfAccessibilityListDetectorTest, NestedMarkerNeedsIndentPastItemText) {
  TestPage page;
  page.AddRun(U"– Wrapped", 37, 0);
  page.AddRun(U"– Nested", 38, 16);
  page.AddRun(U"– Too far", 85, 32);
  page.AddRun(U"–", 38, 48);
  const auto levels =
      std::to_array<ListLevel>({{.marker_x = 20, .item_text_x = 32},
                                {.marker_x = 38, .item_text_x = 50}});
  const auto parent = base::span(levels).first<1>();
  EXPECT_EQ(page.ClassifyWithLevels(0, parent).form, ListMarkerForm::kNone);
  EXPECT_EQ(page.Classify(1).form, ListMarkerForm::kNone);
  const auto nested = page.ClassifyWithLevels(1, parent);
  EXPECT_EQ(nested.form, ListMarkerForm::kCombined);
  EXPECT_TRUE(nested.nested_only);
  EXPECT_TRUE(page.ClassifyWithLevels(1, levels).nested_only);
  EXPECT_EQ(page.ClassifyWithLevels(2, parent).form, ListMarkerForm::kNone);
  EXPECT_EQ(page.ClassifyWithLevels(3, parent).form, ListMarkerForm::kNone);
}

TEST_F(PdfAccessibilityListDetectorTest, FontSpecificBulletNames) {
  struct TestCase {
    std::u32string_view glyph;
    std::string_view font;
    std::string_view name;
    bool nested_only;
  };
  constexpr auto kCases = std::to_array<TestCase>({
      {U"l", "ABCDEF+Wingdings", "● ", false},
      {U"\uF0FC", "Wingdings", "✓ ", false},
      {U"§", "ABCDEF+Wingdings-Regular", "▪ ", false},
      {U"\uF0D8", "Wingdings", "➢ ", false},
      {U"\x83", "ABCDEF+Wingdings-Regular", "▪ ", false},
      {U"\x84", "ABCDEF+Wingdings-Regular", "▪ ", false},
      {U"\uF09F", "ABCDEF+Wingdings-Regular", "• ", false},
      {U"*", "Wingdings", "▪ ", true},
      {U"(", "Wingdings", "▪ ", true},
      {U"·", "Symbol", "• ", false},
      {U"\uF0B7", "Symbol", "• ", false},
      {U"Z", "Wingdings", "▪ ", true},
      {U"o", "Courier New", "◦ ", true},
  });
  const ListLevel parent{.marker_x = 20, .item_text_x = 32};
  for (const auto& [glyph, font, name, nested_only] : kCases) {
    SCOPED_TRACE(font);
    SCOPED_TRACE(testing::PrintToString(glyph.front()));
    TestPage page;
    page.AddRun(glyph, 44, 0).style.font_name = font;
    page.AddRun(U"Item", 56, 0);
    EXPECT_EQ(page.Classify(0).form, nested_only ? ListMarkerForm::kNone
                                                 : ListMarkerForm::kStandalone);
    const auto kind = page.ClassifyWithLevels(0, base::span_from_ref(parent));
    ASSERT_EQ(kind.form, ListMarkerForm::kStandalone);
    EXPECT_EQ(kind.nested_only, nested_only);
    EXPECT_EQ(page.MarkerName(0, kind), name);
  }
}

TEST_F(PdfAccessibilityListDetectorTest, RejectsNonBulletFontGlyphs) {
  TestPage page;
  page.AddRun(U"α", 44, 0).style.font_name = "Symbol";
  page.AddRun(U"is the angle", 56, 0);
  page.AddRun(U"o Item", 44, 16).style.font_name = "Courier";
  page.AddRun(U"l Combined Wingdings", 44, 32).style.font_name = "Wingdings";
  page.AddRun(U"o", 44, 48).style.font_name = "Arial";
  page.AddRun(U"Item", 56, 48);
  // Unlike Wingdings, Symbol must match the whole code point, not its low byte.
  page.AddRun(U"η", 44, 64).style.font_name = "Symbol";
  page.AddRun(U"is the efficiency", 56, 64);
  const ListLevel parent{.marker_x = 20, .item_text_x = 32};
  for (size_t index : {0, 2, 3, 4, 6}) {
    SCOPED_TRACE(index);
    EXPECT_EQ(page.Classify(index).form, ListMarkerForm::kNone);
    EXPECT_EQ(page.ClassifyWithLevels(index, base::span_from_ref(parent)).form,
              ListMarkerForm::kNone);
  }
}

TEST_F(PdfAccessibilityListDetectorTest, ActiveListDisambiguatesRomanLetters) {
  struct TestCase {
    std::u32string_view text;
    std::u32string_view next;
    CounterStyle style;
    int previous_value;
  };
  constexpr auto kCases = std::to_array<TestCase>({
      {U"i. Item", U"ii. Next", CounterStyle::kLowerAlpha, 8},  // h.
      {U"v. Item", U"w. Next", CounterStyle::kLowerRoman, 4},   // iv.
      {U"x. Item", U"y. Next", CounterStyle::kLowerRoman, 9},   // ix.
  });
  // The next marker fits the other style, but the active list wins.
  for (const auto& [text, next, style, previous_value] : kCases) {
    SCOPED_TRACE(previous_value);
    TestPage page;
    page.AddRun(text, 20, 0);
    page.AddRun(next, 20, 16);
    const OrderedMarker previous{.value = previous_value,
                                 .type = {.counter_style = style}};
    const ListLevel level{.marker_x = 20, .last_ordered_marker = previous};
    const auto marker =
        page.ClassifyWithLevels(0, base::span_from_ref(level)).ordered_marker;
    ASSERT_TRUE(marker.has_value());
    EXPECT_EQ(marker->type.counter_style, style);
    EXPECT_EQ(marker->value, previous_value + 1);
  }
}

TEST_F(PdfAccessibilityListDetectorTest, NextMarkerDisambiguatesRomanLetters) {
  struct TestCase {
    std::u32string_view first;
    std::u32string_view next;
    CounterStyle style;
    int value;
  };
  constexpr auto kCases = std::to_array<TestCase>({
      {U"i. First", U"j. Next", CounterStyle::kLowerAlpha, 9},
      {U"i. First", U"ii. Next", CounterStyle::kLowerRoman, 1},
      {U"v. First", U"w. Next", CounterStyle::kLowerAlpha, 22},
      {U"v. First", U"vi. Next", CounterStyle::kLowerRoman, 5},
      {U"x. First", U"y. Next", CounterStyle::kLowerAlpha, 24},
      {U"x. First", U"xi. Next", CounterStyle::kLowerRoman, 10},
  });
  for (const auto& [first, next, style, value] : kCases) {
    SCOPED_TRACE(value);
    TestPage page;
    page.AddRun(first, 20, 0);
    page.AddRun(next, 20, 16);
    const auto marker = page.Classify(0).ordered_marker;
    ASSERT_TRUE(marker.has_value());
    EXPECT_EQ(marker->type.counter_style, style);
    EXPECT_EQ(marker->value, value);
  }
}

void ExpectDecimalList(const TestPage& page,
                       ListMarkerForm form,
                       int expected_value,
                       base::span<const std::string_view> names) {
  std::vector<ListLevel> levels;
  size_t index = 0;
  for (std::string_view name : names) {
    SCOPED_TRACE(name);
    const auto kind = page.ClassifyWithLevels(index, levels);
    ASSERT_EQ(kind.form, form);
    ASSERT_TRUE(kind.ordered_marker.has_value());
    EXPECT_EQ(kind.ordered_marker->type.counter_style, CounterStyle::kDecimal);
    EXPECT_EQ(kind.ordered_marker->type.parenthesized, name.starts_with('('));
    EXPECT_EQ(kind.ordered_marker->value, expected_value);
    EXPECT_EQ(page.MarkerName(index, kind), name);
    levels = {{.marker_x = 20, .last_ordered_marker = kind.ordered_marker}};
    ++expected_value;
    index += form == ListMarkerForm::kStandalone ? 2 : 1;
  }
}

TEST_F(PdfAccessibilityListDetectorTest, PreservesOrderedMarkerDelimiters) {
  struct TestCase {
    std::u32string_view first;
    std::u32string_view second;
    std::array<std::string_view, 2> names;
  };
  constexpr auto kCases = std::to_array<TestCase>({
      {U"1.", U"2.", {"1. ", "2. "}},
      {U"1)", U"2)", {"1) ", "2) "}},
      {U"1.)", U"2.)", {"1.) ", "2.) "}},
      {U"1):", U"2):", {"1): ", "2): "}},
      {U"1º", U"2º", {"1º ", "2º "}},
      {U"1.º", U"2.º", {"1.º ", "2.º "}},
      {U"1°", U"2°", {"1° ", "2° "}},
      {U"(1)", U"(2)", {"(1) ", "(2) "}},
  });
  for (const auto& [first, second, names] : kCases) {
    TestPage standalone;
    standalone.AddStandalone(first, U"Item 1", 0);
    standalone.AddStandalone(second, U"Item 2", 16);
    ExpectDecimalList(standalone, ListMarkerForm::kStandalone, 1, names);
    TestPage combined;
    combined.AddRun(std::u32string(first) + U" First", 20, 0);
    combined.AddRun(std::u32string(second) + U" Second", 20, 16);
    ExpectDecimalList(combined, ListMarkerForm::kCombined, 1, names);
  }
}

TEST_F(PdfAccessibilityListDetectorTest, StandaloneThreeDigitMarkers) {
  TestPage page;
  page.AddStandalone(U"99.", U"Item A", 0);
  page.AddStandalone(U"100.", U"Item B", 16);
  page.AddStandalone(U"101.", U"Item C", 32);
  ExpectDecimalList(page, ListMarkerForm::kStandalone, 99,
                    {"99. ", "100. ", "101. "});
}

TEST_F(PdfAccessibilityListDetectorTest,
       RejectsStandaloneYearsInitialsAndZero) {
  TestPage page;
  page.AddStandalone(U"2023.", U"Founded", 0);
  page.AddStandalone(U"2024.", U"Expanded", 16);
  page.AddStandalone(U"A.", U"Founded", 32);
  page.AddStandalone(U"B.", U"Expanded", 48);
  page.AddStandalone(U"0.", U"98", 64);
  page.AddStandalone(U"1.", U"25", 80);
  EXPECT_EQ(page.Classify(0).form, ListMarkerForm::kNone);
  EXPECT_EQ(page.Classify(4).form, ListMarkerForm::kNone);
  EXPECT_EQ(page.Classify(8).form, ListMarkerForm::kNone);
}

TEST_F(PdfAccessibilityListDetectorTest, RejectsYearsDecimalsAndAbbreviations) {
  struct TestCase {
    std::u32string_view first;
    std::u32string_view next;
  };
  constexpr auto kCases = std::to_array<TestCase>({
      {U"2023. Report", U"2024. Report"},
      {U"1.5 liters", U"2. Next"},
      {U"0. First", U"1. Next"},
      {U"e.g. in that case", U"f. Next"},
      {U"i.e. not a list", U"j. Next"},
  });
  for (const auto& [first, next] : kCases) {
    SCOPED_TRACE(testing::PrintToString(first));
    TestPage page;
    page.AddRun(first, 20, 0);
    page.AddRun(next, 20, 16);
    EXPECT_EQ(page.Classify(0).form, ListMarkerForm::kNone);
  }
}

TEST_F(PdfAccessibilityListDetectorTest, RejectsMalformedMarkersAndEmptyItems) {
  TestPage page;
  page.AddRun(U"(1 Item one", 20, 0);
  page.AddRun(U"(2 Item two", 20, 16);
  page.AddRun(U"(1). Item one", 20, 32);
  page.AddRun(U"(2). Item two", 20, 48);
  page.AddRun(U"1. ------", 20, 64);
  page.AddRun(U"2. ------", 20, 80);
  page.AddRun(U"iiii. Not a list", 20, 96);
  page.AddRun(U"v. Next", 20, 112);
  page.AddRun(U"vx. Not a list", 20, 128);
  page.AddRun(U"vi. Next", 20, 144);
  for (size_t index : {0, 2, 4, 6, 8}) {
    SCOPED_TRACE(index);
    EXPECT_EQ(page.Classify(index).form, ListMarkerForm::kNone);
  }
}

TEST_F(PdfAccessibilityListDetectorTest, UnconfirmedMarkersInProse) {
  TestPage page;
  page.AddRun(U"1° agosto 2023", 20, 0);
  page.AddRun(U"La reunión tuvo lugar.", 20, 16);
  page.AddRun(U"vi. Not a list", 20, 32);
  page.AddRun(U"v. Wade was decided", 20, 48);
  EXPECT_EQ(page.Classify(0).form, ListMarkerForm::kNone);
  EXPECT_EQ(page.Classify(2).form, ListMarkerForm::kNone);
  EXPECT_EQ(page.Classify(3).form, ListMarkerForm::kNone);
}

TEST_F(PdfAccessibilityListDetectorTest, NestingLimitUsesItemFontSize) {
  TestPage page;
  page.AddRun(U"•", 20, 0).style.font_size = 6;
  page.AddRun(U"Item", 32, 0);
  const float limit =
      GetMaxListNestingIndent(page.Context(0), ListMarkerForm::kStandalone);
  EXPECT_EQ(limit, 64);
  ui::AXNodeData item;
  const ListLevel level{.marker_x = 20, .last_item = &item};
  const auto levels = base::span_from_ref(level);
  EXPECT_EQ(GetListPlacement(levels, 84, limit, std::nullopt).kind,
            ListPlacementKind::kNested);
  EXPECT_EQ(GetListPlacement(levels, 85, limit, std::nullopt).kind,
            ListPlacementKind::kNewList);
}

TEST_F(PdfAccessibilityListDetectorTest, PlacementByTypeAndOutdent) {
  const OrderedMarker number{.value = 1};
  const OrderedMarker parenthesized{.value = 1,
                                    .type = {.parenthesized = true}};
  const auto levels = std::to_array<ListLevel>(
      {{.marker_x = 20}, {.marker_x = 40, .last_ordered_marker = number}});
  EXPECT_EQ(GetListPlacement(levels, 20, 64, number).kind,
            ListPlacementKind::kNewList);
  const auto replacement = GetListPlacement(levels, 40, 64, parenthesized);
  EXPECT_EQ(replacement.kind, ListPlacementKind::kNested);
  EXPECT_EQ(replacement.level_index, 0u);
  const auto outdent = GetListPlacement(levels, 20, 64, std::nullopt);
  EXPECT_EQ(outdent.kind, ListPlacementKind::kExistingLevel);
  EXPECT_EQ(outdent.level_index, 0u);
}

TEST_F(PdfAccessibilityListDetectorTest, PlacementRequiresParentAndIndent) {
  ui::AXNodeData item;
  auto levels = std::to_array<ListLevel>(
      {{.marker_x = 20}, {.marker_x = 40}, {.marker_x = 60}});
  EXPECT_EQ(GetListPlacement(levels, 66, 64, std::nullopt).kind,
            ListPlacementKind::kExistingLevel);
  levels[2].last_item = &item;
  const auto nested = GetListPlacement(levels, 66, 64, std::nullopt);
  EXPECT_EQ(nested.kind, ListPlacementKind::kNested);
  EXPECT_EQ(nested.level_index, 2u);
  for (float x : {55.0f, 65.0f}) {
    const auto same_level = GetListPlacement(levels, x, 64, std::nullopt);
    EXPECT_EQ(same_level.kind, ListPlacementKind::kExistingLevel);
    EXPECT_EQ(same_level.level_index, 2u);
  }
  const auto outdent = GetListPlacement(levels, 20, 64, std::nullopt);
  EXPECT_EQ(outdent.kind, ListPlacementKind::kExistingLevel);
  EXPECT_EQ(outdent.level_index, 0u);
}

TEST_F(PdfAccessibilityListDetectorTest, OrderedStartNeedsAlignedNextNumber) {
  TestPage page;
  page.AddRun(U"1. First", 20, 0);
  page.AddRun(U"2. Misaligned", 26, 16);
  page.AddRun(U"2. Second", 20, 32);
  page.AddRun(U"4. Skipped", 20, 48);
  page.AddRun(U"3. Third", 20, 64);
  EXPECT_EQ(page.Classify(0).form, ListMarkerForm::kNone);
  EXPECT_EQ(page.Classify(2).form, ListMarkerForm::kNone);
}

TEST_F(PdfAccessibilityListDetectorTest, LookaheadStaysInTableCell) {
  TestPage page;
  page.AddRun(U"1. First", 20, 0);
  page.AddRun(U"3. Other cell", 180, 16);
  page.AddRun(U"2. Second", 20, 32);
  page.set_cell_runs({0, 2});
  EXPECT_EQ(page.Classify(0).form, ListMarkerForm::kCombined);
  page.set_cell_runs({0});
  EXPECT_EQ(page.Classify(0).form, ListMarkerForm::kNone);
}

TEST_F(PdfAccessibilityListDetectorTest, OrderedListLookaheadLimit) {
  for (int lines : {15, 16}) {
    SCOPED_TRACE(lines);
    TestPage page;
    page.AddRun(U"1. First", 20, 0);
    for (int line = 1; line <= lines; ++line) {
      page.AddRun(U"Wrapped text", 40, line * 16);
    }
    page.AddRun(U"2. Second", 20, (lines + 1) * 16);
    EXPECT_EQ(page.Classify(0).form,
              lines == 15 ? ListMarkerForm::kCombined : ListMarkerForm::kNone);
  }
}

TEST_F(PdfAccessibilityListDetectorTest, HeadingStopsOrderedListLookahead) {
  TestPage page;
  page.AddRun(U"1. First", 20, 0);
  page.AddRun(U"Heading", 20, 16).style.font_size = 20;
  page.AddRun(U"2. Second", 20, 32);
  EXPECT_EQ(page.Classify(0).form, ListMarkerForm::kNone);
}

TEST_F(PdfAccessibilityListDetectorTest, SublistCanFollowParagraphGap) {
  TestPage page;
  page.AddRun(U"(1)", 20, 0);
  page.AddRun(U"First", 52, 0);
  page.AddRun(U"• Subitem", 64, 48);
  page.AddRun(U"(2) Second", 20, 64);
  page.AddRun(U"• Not indented", 20, 112);
  page.AddRun(U"(3) Third", 20, 128);
  page.AddRun(U"• Too far", 85, 176);
  page.AddRun(U"(4) Fourth", 20, 192);
  page.AddRun(U"Ordinary text", 64, 240);
  page.AddRun(U"(5) Fifth", 20, 256);
  EXPECT_EQ(page.Classify(0).form, ListMarkerForm::kStandalone);
  EXPECT_EQ(page.Classify(3).form, ListMarkerForm::kNone);
  EXPECT_EQ(page.Classify(5).form, ListMarkerForm::kNone);
  EXPECT_EQ(page.Classify(7).form, ListMarkerForm::kNone);
}

TEST_F(PdfAccessibilityListDetectorTest, NonMarkerListEndReasonPrecedence) {
  TestPage page;
  page.AddRun(U"4. Skipped", 20, 0);
  page.AddRun(U"Outdented", 20, 16);
  page.AddRun(U"Paragraph", 40, 32);
  const ListLevel level{.marker_x = 40,
                        .last_ordered_marker = OrderedMarker{.value = 2}};
  EXPECT_EQ(GetNonMarkerListEndReason(page.Context(0), level),
            ListEndReason::kOutOfSequenceMarker);
  EXPECT_EQ(GetNonMarkerListEndReason(page.Context(1), level),
            ListEndReason::kOutdent);
  EXPECT_EQ(GetNonMarkerListEndReason(page.Context(2), level),
            ListEndReason::kParagraph);
}

TEST_F(PdfAccessibilityListDetectorTest, OutdentBreaksUnorderedItem) {
  TestPage page;
  page.AddRun(U"• First item", 60, 0);
  page.AddRun(U"Next line", 54, 16);
  EXPECT_TRUE(page.BreakBefore(1, {.marker_x = 60, .item_text_x = 80}));
}

TEST_F(PdfAccessibilityListDetectorTest, HeadingBreaksOrderedItemOutsideCells) {
  TestPage page;
  page.AddRun(U"1. First", 20, 0);
  page.AddRun(U"Heading", 20, 16).style.font_size = 20;
  const ListLevel level{.marker_x = 20,
                        .last_ordered_marker = OrderedMarker{.value = 1}};
  EXPECT_TRUE(page.BreakBefore(1, level));
  page.set_cell_runs({0, 1});
  EXPECT_FALSE(page.BreakBefore(1, level));
}

TEST_F(PdfAccessibilityListDetectorTest, OutOfSequenceMarkerBreaksItem) {
  TestPage page;
  page.AddRun(U"2. Second", 20, 0);
  page.AddRun(U"4. Fourth", 20, 16);
  const ListLevel level{.marker_x = 20,
                        .last_ordered_marker = OrderedMarker{.value = 2}};
  EXPECT_EQ(page.ClassifyWithLevels(1, base::span_from_ref(level)).form,
            ListMarkerForm::kNone);
  EXPECT_TRUE(page.BreakBefore(1, level));
}

bool BreakBeforeWrap(float previous_right, float next_x) {
  TestPage page;
  page.AddRun(U"1. First", 60, 0).bounds.set_width(previous_right - 60);
  page.AddRun(U"Continuation", next_x, 16).bounds.set_width(300 - next_x);
  return page.BreakBefore(1,
                          {.marker_x = 60,
                           .item_text_x = 80,
                           .last_ordered_marker = OrderedMarker{.value = 1}});
}

TEST_F(PdfAccessibilityListDetectorTest, FirstLineIndentAfterShortLine) {
  EXPECT_FALSE(BreakBeforeWrap(150, 85));
  EXPECT_TRUE(BreakBeforeWrap(150, 86));
  EXPECT_FALSE(BreakBeforeWrap(300, 86));
}

TEST_F(PdfAccessibilityListDetectorTest, OrderedItemsCanWrapLeftOfMarker) {
  // At 12 pt, the maximum outdent is 3 em (48 px) left of the marker at 60.
  EXPECT_FALSE(BreakBeforeWrap(300, 12));
  EXPECT_TRUE(BreakBeforeWrap(300, 11));
  EXPECT_TRUE(BreakBeforeWrap(150, 12));
}

}  // namespace
}  // namespace pdf
