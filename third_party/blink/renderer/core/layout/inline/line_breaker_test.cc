// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/layout/inline/line_breaker.h"

#include <array>

#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/core/layout/base_layout_algorithm_test.h"
#include "third_party/blink/renderer/core/layout/box_fragment_builder.h"
#include "third_party/blink/renderer/core/layout/constraint_space_builder.h"
#include "third_party/blink/renderer/core/layout/inline/inline_break_token.h"
#include "third_party/blink/renderer/core/layout/inline/inline_cursor.h"
#include "third_party/blink/renderer/core/layout/inline/inline_item_result_ruby_column.h"
#include "third_party/blink/renderer/core/layout/inline/inline_node.h"
#include "third_party/blink/renderer/core/layout/inline/line_info.h"
#include "third_party/blink/renderer/core/layout/layout_block_flow.h"
#include "third_party/blink/renderer/core/layout/layout_object_inlines.h"
#include "third_party/blink/renderer/core/layout/positioned_float.h"
#include "third_party/blink/renderer/core/layout/unpositioned_float.h"
#include "third_party/blink/renderer/platform/fonts/shaping/shape_result_view.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

String ToString(InlineItemResults line, InlineNode node) {
  StringBuilder builder;
  const String& text = node.ItemsData(false).text_content;
  for (const auto& item_result : line) {
    builder.Append(
        StringView(text, item_result.StartOffset(), item_result.Length()));
  }
  return builder.ReleaseString();
}

class LineBreakerTest : public RenderingTest {
 protected:
  InlineNode CreateInlineNode(const String& html_content) {
    SetBodyInnerHTML(html_content);

    LayoutBlockFlow* block_flow =
        To<LayoutBlockFlow>(GetLayoutObjectByElementId("container"));
    return InlineNode(block_flow);
  }

  // Break lines using the specified available width.
  Vector<std::pair<String, wtf_size_t>> BreakLines(
      InlineNode node,
      LayoutUnit available_width,
      void (*callback)(const LineBreaker&, const LineInfo&) = nullptr,
      bool fill_first_space_ = false) {
    DCHECK(node);
    node.PrepareLayoutIfNeeded();
    ConstraintSpace space = ConstraintSpaceForAvailableSize(available_width);
    const InlineBreakToken* break_token = nullptr;
    Vector<std::pair<String, wtf_size_t>> lines;
    trailing_whitespaces_.resize(0);
    ExclusionSpace exclusion_space;
    LeadingFloats leading_floats;
    LineLayoutOpportunity line_opportunity(available_width);
    LineInfo line_info;
    do {
      LineBreaker line_breaker(node, LineBreakerMode::kContent, space,
                               line_opportunity, leading_floats, break_token,
                               /* column_spanner_path */ nullptr, nullptr,
                               &exclusion_space);
      line_breaker.NextLine(&line_info);
      if (callback)
        callback(line_breaker, line_info);
      trailing_whitespaces_.push_back(
          line_breaker.TrailingWhitespaceForTesting());

      if (line_info.Results().empty())
        break;

      break_token = line_info.GetBreakToken();
      if (fill_first_space_ && lines.empty()) {
        first_hang_width_ = line_info.HangWidth();
      }
      lines.push_back(std::make_pair(ToString(line_info.Results(), node),
                                     line_info.Results().back().item_index));
    } while (break_token);

    return lines;
  }

  wtf_size_t BreakLinesAt(InlineNode node,
                          LayoutUnit available_width,
                          base::span<LineBreakPoint> break_points,
                          base::span<LineInfo> line_info_list) {
    DCHECK(node);
    node.PrepareLayoutIfNeeded();
    ConstraintSpace space = ConstraintSpaceForAvailableSize(available_width);
    const InlineBreakToken* break_token = nullptr;
    ExclusionSpace exclusion_space;
    LeadingFloats leading_floats;
    LineLayoutOpportunity line_opportunity(available_width);
    wtf_size_t line_index = 0;
    do {
      LineBreaker line_breaker(node, LineBreakerMode::kContent, space,
                               line_opportunity, leading_floats, break_token,
                               /* column_spanner_path */ nullptr, nullptr,
                               &exclusion_space);
      if (line_index < break_points.size()) {
        line_breaker.SetBreakAt(break_points[line_index]);
      }
      CHECK_LT(line_index, line_info_list.size());
      LineInfo& line_info = line_info_list[line_index];
      line_breaker.NextLine(&line_info);
      break_token = line_info.GetBreakToken();
      ++line_index;
    } while (break_token);
    return line_index;
  }

  wtf_size_t BreakLines(InlineNode node,
                        LayoutUnit available_width,
                        base::span<LineInfo> line_info_list) {
    Vector<LineBreakPoint> break_points;
    return BreakLinesAt(node, available_width, break_points, line_info_list);
  }

  MinMaxSizes ComputeMinMaxSizes(InlineNode node) {
    const auto space =
        ConstraintSpaceBuilder(node.Style().GetWritingMode(),
                               node.Style().GetWritingDirection(),
                               /* is_new_fc */ false)
            .ToConstraintSpace();

    return node
        .ComputeMinMaxSizes(node.Style().GetWritingMode(), space,
                            MinMaxSizesInput::Unconstrained())
        .sizes;
  }

  // Break lines, and returns the text of each line. Ruby bases are included,
  // but ruby annotations are not.
  Vector<String> BreakLinesWithRubyBase(InlineNode node,
                                        LayoutUnit available_width) {
    node.PrepareLayoutIfNeeded();
    ConstraintSpace space = ConstraintSpaceForAvailableSize(available_width);
    const InlineBreakToken* break_token = nullptr;
    Vector<String> lines;
    ExclusionSpace exclusion_space;
    LeadingFloats leading_floats;
    LineLayoutOpportunity line_opportunity(available_width);
    LineInfo line_info;
    do {
      LineBreaker line_breaker(node, LineBreakerMode::kContent, space,
                               line_opportunity, leading_floats, break_token,
                               /* column_spanner_path */ nullptr, nullptr,
                               &exclusion_space);
      line_breaker.NextLine(&line_info);
      if (line_info.Results().empty()) {
        break;
      }
      break_token = line_info.GetBreakToken();
      lines.push_back(ToStringWithRubyBase(line_info.Results(), node));
    } while (break_token);
    return lines;
  }

  static String ToStringWithRubyBase(const InlineItemResults& results,
                                     InlineNode node) {
    StringBuilder builder;
    const String& text = node.ItemsData(false).text_content;
    for (const auto& item_result : results) {
      if (item_result.IsRubyColumn()) {
        builder.Append(ToStringWithRubyBase(
            item_result.ruby_column->base_line.Results(), node));
      } else if (item_result.item->Type() == InlineItem::kText) {
        builder.Append(
            StringView(text, item_result.StartOffset(), item_result.Length()));
      }
    }
    return builder.ReleaseString();
  }

  Vector<LineBreaker::WhitespaceState> trailing_whitespaces_;
  LayoutUnit first_hang_width_;
};

namespace {

TEST_F(LineBreakerTest, FitWithEpsilon) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font: 10px/1 Ahem;
      width: 49.99px;
      overflow: hidden;
      text-overflow: ellipsis;
    }
    </style>
    <div id=container>00000</div>
  )HTML");
  auto lines = BreakLines(
      node, LayoutUnit::FromFloatRound(50 - LayoutUnit::Epsilon()),
      [](const LineBreaker& line_breaker, const LineInfo& line_info) {
        EXPECT_FALSE(line_info.HasOverflow());
      });
  EXPECT_EQ(1u, lines.size());

  // Make sure ellipsizing code use the same |HasOverflow|.
  InlineCursor cursor(*node.GetLayoutBlockFlow());
  for (; cursor; cursor.MoveToNext())
    EXPECT_FALSE(cursor.Current().IsEllipsis());
}

TEST_F(LineBreakerTest, SingleNode) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font: 10px/1 Ahem;
    }
    </style>
    <div id=container>123 456 789</div>
  )HTML");

  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(80));
  EXPECT_EQ(2u, lines.size());
  EXPECT_EQ("123 456", lines[0].first);
  EXPECT_EQ("789", lines[1].first);

  lines = BreakLines(node, LayoutUnit(60));
  EXPECT_EQ(3u, lines.size());
  EXPECT_EQ("123", lines[0].first);
  EXPECT_EQ("456", lines[1].first);
  EXPECT_EQ("789", lines[2].first);
}

// For "text-combine-upright-break-inside-001a.html"
TEST_F(LineBreakerTest, TextCombineCloseTag) {
  LoadAhem();
  InsertStyleElement(
      "#container {"
      "  font: 10px/2 Ahem;"
      "  writing-mode: vertical-lr;"
      "}"
      "tcy { text-combine-upright: all }");
  InlineNode node = CreateInlineNode(
      "<div id=container>"
      "abc<tcy style='white-space:pre'>XYZ</tcy>def");

  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(30));
  EXPECT_EQ(1u, lines.size());
  // |LineBreaker::auto_wrap_| doesn't care about CSS "white-space" property
  // in the element with "text-combine-upright:all".
  //  InlineItemResult
  //    [0] kText 0-3 can_break_after_=false
  //    [1] kOpenTag 3-3 can_break_after_=false
  //    [2] kStartTag 3-3 can_break_after _= fasle
  //    [3] kAtomicInline 3-4 can_break_after _= false
  //    [4] kCloseTag 4-4 can_break_after _= false
  EXPECT_EQ(String(u"abc\uFFFCdef"), lines[0].first);
}

TEST_F(LineBreakerTest, TextCombineBreak) {
  LoadAhem();
  InsertStyleElement(
      "#container {"
      "  font: 10px/2 Ahem;"
      "  writing-mode: vertical-lr;"
      "}"
      "tcy { text-combine-upright: all }");
  InlineNode node = CreateInlineNode("<div id=container>abc<tcy>-</tcy>def");

  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(30));
  EXPECT_EQ(2u, lines.size());
  // LineBreaker attempts to break line for "abc-def".
  EXPECT_EQ(String(u"abc\uFFFC"), lines[0].first);
  EXPECT_EQ(String(u"def"), lines[1].first);
}

TEST_F(LineBreakerTest, TextCombineNoBreak) {
  LoadAhem();
  InsertStyleElement(
      "#container {"
      "  font: 10px/2 Ahem;"
      "  writing-mode: vertical-lr;"
      "}"
      "tcy { text-combine-upright: all }");
  InlineNode node = CreateInlineNode("<div id=container>abc<tcy>XYZ</tcy>def");

  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(30));
  EXPECT_EQ(1u, lines.size());
  // LineBreaker attempts to break line for "abcXYZdef".
  EXPECT_EQ(String(u"abc\uFFFCdef"), lines[0].first);
}

TEST_F(LineBreakerTest, TextCombineNoBreakWithSpace) {
  LoadAhem();
  InsertStyleElement(
      "#container {"
      "  font: 10px/2 Ahem;"
      "  writing-mode: vertical-lr;"
      "}"
      "tcy { text-combine-upright: all }");
  InlineNode node = CreateInlineNode("<div id=container>abc<tcy>X Z</tcy>def");

  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(30));
  EXPECT_EQ(1u, lines.size());
  // LineBreaker checks whether can break after "Z" in "abcX Zdef".
  EXPECT_EQ(String(u"abc\uFFFCdef"), lines[0].first);
}

TEST_F(LineBreakerTest, OverflowWord) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font: 10px/1 Ahem;
    }
    </style>
    <div id=container>12345 678</div>
  )HTML");

  // The first line overflows, but the last line does not.
  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(40));
  EXPECT_EQ(2u, lines.size());
  EXPECT_EQ("12345", lines[0].first);
  EXPECT_EQ("678", lines[1].first);

  // Both lines overflow.
  lines = BreakLines(node, LayoutUnit(20));
  EXPECT_EQ(2u, lines.size());
  EXPECT_EQ("12345", lines[0].first);
  EXPECT_EQ("678", lines[1].first);
}

TEST_F(LineBreakerTest, OverflowTab) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font: 10px/1 Ahem;
      tab-size: 8;
      white-space: pre-wrap;
      width: 10ch;
    }
    </style>
    <div id=container>12345&#9;&#9;678</div>
  )HTML");

  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(100));
  EXPECT_EQ(2u, lines.size());
  EXPECT_EQ("12345\t\t", lines[0].first);
  EXPECT_EQ("678", lines[1].first);
}

TEST_F(LineBreakerTest, OverflowTabBreakWord) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font: 10px/1 Ahem;
      tab-size: 8;
      white-space: pre-wrap;
      width: 10ch;
      word-wrap: break-word;
    }
    </style>
    <div id=container>12345&#9;&#9;678</div>
  )HTML");

  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(100));
  EXPECT_EQ(2u, lines.size());
  EXPECT_EQ("12345\t\t", lines[0].first);
  EXPECT_EQ("678", lines[1].first);
}

TEST_F(LineBreakerTest, OverflowAtomicInline) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font: 10px/1 Ahem;
    }
    span {
      display: inline-block;
      width: 30px;
      height: 10px;
    }
    </style>
    <div id=container>12345<span></span>678</div>
  )HTML");

  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(80));
  EXPECT_EQ(2u, lines.size());
  EXPECT_EQ(String(u"12345\uFFFC"), lines[0].first);
  EXPECT_EQ("678", lines[1].first);

  lines = BreakLines(node, LayoutUnit(70));
  EXPECT_EQ(2u, lines.size());
  EXPECT_EQ("12345", lines[0].first);
  EXPECT_EQ(String(u"\uFFFC678"), lines[1].first);

  lines = BreakLines(node, LayoutUnit(40));
  EXPECT_EQ(3u, lines.size());
  EXPECT_EQ("12345", lines[0].first);
  EXPECT_EQ(String(u"\uFFFC"), lines[1].first);
  EXPECT_EQ("678", lines[2].first);

  lines = BreakLines(node, LayoutUnit(20));
  EXPECT_EQ(3u, lines.size());
  EXPECT_EQ("12345", lines[0].first);
  EXPECT_EQ(String(u"\uFFFC"), lines[1].first);
  EXPECT_EQ("678", lines[2].first);
}

TEST_F(LineBreakerTest, OverflowMargin) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font: 10px/1 Ahem;
    }
    span {
      margin-right: 4em;
    }
    </style>
    <div id=container><span>123 456</span> 789</div>
  )HTML");
  const InlineItems& items = node.ItemsData(false).items;

  // While "123 456" can fit in a line, "456" has a right margin that cannot
  // fit. Since "456" and its right margin is not breakable, "456" should be on
  // the next line.
  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(80));
  EXPECT_EQ(3u, lines.size());
  EXPECT_EQ("123", lines[0].first);
  EXPECT_EQ("456", lines[1].first);
  DCHECK_EQ(InlineItem::kCloseTag, items[lines[1].second - 1]->Type());
  EXPECT_EQ("789", lines[2].first);

  // Same as above, but this time "456" overflows the line because it is 70px.
  lines = BreakLines(node, LayoutUnit(60));
  EXPECT_EQ(3u, lines.size());
  EXPECT_EQ("123", lines[0].first);
  EXPECT_EQ("456", lines[1].first);
  DCHECK_EQ(InlineItem::kCloseTag, items[lines[1].second]->Type());
  EXPECT_EQ("789", lines[2].first);
}

TEST_F(LineBreakerTest, OverflowAfterSpacesAcrossElements) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <!DOCTYPE html>
    <style>
    div {
      font: 10px/1 Ahem;
      white-space: pre-wrap;
      width: 10ch;
      word-wrap: break-word;
    }
    </style>
    <div id=container><span>12345 </span> 1234567890123</div>
  )HTML");

  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(100));
  EXPECT_EQ(3u, lines.size());
  EXPECT_EQ("12345  ", lines[0].first);
  EXPECT_EQ("1234567890", lines[1].first);
  EXPECT_EQ("123", lines[2].first);
}

// Tests when the last word in a node wraps, and another node continues.
TEST_F(LineBreakerTest, WrapLastWord) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font: 10px/1 Ahem;
    }
    </style>
    <div id=container>AAA AAA AAA <span>BB</span> CC</div>
  )HTML");

  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(100));
  EXPECT_EQ(2u, lines.size());
  EXPECT_EQ("AAA AAA", lines[0].first);
  EXPECT_EQ("AAA BB CC", lines[1].first);
}

TEST_F(LineBreakerTest, WrapLetterSpacing) {
  InlineNode node = CreateInlineNode(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font: 10px/1 Times;
      letter-spacing: 10px;
      width: 0px;
    }
    </style>
    <div id=container>Star Wars</div>
  )HTML");

  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(100));
  EXPECT_EQ(2u, lines.size());
  EXPECT_EQ("Star", lines[0].first);
  EXPECT_EQ("Wars", lines[1].first);
}

TEST_F(LineBreakerTest, BoundaryInWord) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font: 10px/1 Ahem;
    }
    </style>
    <div id=container><span>123 456</span>789 abc</div>
  )HTML");

  // The element boundary within "456789" should not cause a break.
  // Since "789" does not fit, it should go to the next line along with "456".
  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(80));
  EXPECT_EQ(3u, lines.size());
  EXPECT_EQ("123", lines[0].first);
  EXPECT_EQ("456789", lines[1].first);
  EXPECT_EQ("abc", lines[2].first);

  // Same as above, but this time "456789" overflows the line because it is
  // 60px.
  lines = BreakLines(node, LayoutUnit(50));
  EXPECT_EQ(3u, lines.size());
  EXPECT_EQ("123", lines[0].first);
  EXPECT_EQ("456789", lines[1].first);
  EXPECT_EQ("abc", lines[2].first);
}

TEST_F(LineBreakerTest, BoundaryInFirstWord) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font: 10px/1 Ahem;
    }
    </style>
    <div id=container><span>123</span>456 789</div>
  )HTML");

  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(80));
  EXPECT_EQ(2u, lines.size());
  EXPECT_EQ("123456", lines[0].first);
  EXPECT_EQ("789", lines[1].first);

  lines = BreakLines(node, LayoutUnit(50));
  EXPECT_EQ(2u, lines.size());
  EXPECT_EQ("123456", lines[0].first);
  EXPECT_EQ("789", lines[1].first);

  lines = BreakLines(node, LayoutUnit(20));
  EXPECT_EQ(2u, lines.size());
  EXPECT_EQ("123456", lines[0].first);
  EXPECT_EQ("789", lines[1].first);
}

// Test for https://crbug.com/1505393, where ideographic trailing spaces counted
// as kPreserved, except when they are in the last line of the paragraph and
// overflow the line, in which case they counted as kNone.
TEST_F(LineBreakerTest, IdeographicTrailingSpaces) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <!DOCTYPE html>
    <style>
      #container {
        font: 10px/1 Ahem;
      }
    </style>
    <div id="container">xxx&#x3000;&#x3000;&#x3000;&#x3000;xxx&#x3000;&#x3000;&#x3000;&#x3000;</div>
  )HTML");

  String expectedLine = String::FromUtf8("xxx\u3000\u3000\u3000\u3000");

  // The ideographic spaces overflows the line at 60px but fully fits at 90px.
  for (LayoutUnit width : {LayoutUnit(60), LayoutUnit(90)}) {
    Vector<std::pair<String, wtf_size_t>> lines = BreakLines(node, width);
    EXPECT_EQ(2u, lines.size());
    EXPECT_EQ(expectedLine, lines[0].first);
    EXPECT_EQ(expectedLine, lines[1].first);
    EXPECT_EQ(LineBreaker::WhitespaceState::kPreserved,
              trailing_whitespaces_[0]);
    EXPECT_EQ(LineBreaker::WhitespaceState::kPreserved,
              trailing_whitespaces_[1]);
  }
}

struct WhitespaceStateTestData {
  const char* html;
  const char* white_space;
  LineBreaker::WhitespaceState expected;
} whitespace_state_test_data[] = {
    // The most common cases.
    {"12", "normal", LineBreaker::WhitespaceState::kNone},
    {"1234 5678", "normal", LineBreaker::WhitespaceState::kCollapsed},
    // |InlineItemsBuilder| collapses trailing spaces of a block, so
    // |LineBreaker| computes to `none`.
    {"12 ", "normal", LineBreaker::WhitespaceState::kNone},
    // pre/pre-wrap should preserve trailing spaces if exists.
    {"1234 5678", "pre-wrap", LineBreaker::WhitespaceState::kPreserved},
    {"12 ", "pre", LineBreaker::WhitespaceState::kPreserved},
    {"12 ", "pre-wrap", LineBreaker::WhitespaceState::kPreserved},
    {"12", "pre", LineBreaker::WhitespaceState::kNone},
    {"12", "pre-wrap", LineBreaker::WhitespaceState::kNone},
    // Empty/space-only cases.
    {"", "normal", LineBreaker::WhitespaceState::kLeading},
    {" ", "pre", LineBreaker::WhitespaceState::kPreserved},
    {" ", "pre-wrap", LineBreaker::WhitespaceState::kPreserved},
    // Cases needing to rewind.
    {"12 34<span>56</span>", "normal",
     LineBreaker::WhitespaceState::kCollapsed},
    {"12 34<span>56</span>", "pre-wrap",
     LineBreaker::WhitespaceState::kPreserved},
    // Atomic inlines.
    {"12 <span style='display: inline-block'></span>", "normal",
     LineBreaker::WhitespaceState::kNone},
    // fast/text/whitespace/inline-whitespace-wrapping-4.html
    {"<span style='white-space: nowrap'>1234  </span>"
     "<span style='white-space: normal'>  5678</span>",
     "pre", LineBreaker::WhitespaceState::kCollapsed},
};

std::ostream& operator<<(std::ostream& os,
                         const WhitespaceStateTestData& data) {
  return os << static_cast<int>(data.expected) << " for '" << data.html
            << "' with 'white-space: " << data.white_space << "'";
}

class WhitespaceStateTest
    : public LineBreakerTest,
      public testing::WithParamInterface<WhitespaceStateTestData> {};

INSTANTIATE_TEST_SUITE_P(LineBreakerTest,
                         WhitespaceStateTest,
                         testing::ValuesIn(whitespace_state_test_data));

TEST_P(WhitespaceStateTest, WhitespaceState) {
  const auto& data = GetParam();
  LoadAhem();
  InlineNode node = CreateInlineNode(String(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font: 10px/1 Ahem;
      width: 50px;
      white-space: )HTML") + data.white_space +
                                     R"HTML(
    }
    </style>
    <div id=container>)HTML" + data.html +
                                     R"HTML(</div>
  )HTML");

  BreakLines(node, LayoutUnit(50));
  EXPECT_EQ(trailing_whitespaces_[0], data.expected);
}

struct TrailingSpaceWidthTestData {
  const char* html;
  const char* white_space;
  wtf_size_t hanging_space_width;
} trailing_space_width_test_data[] = {{" ", "pre", 0},
                                      {"   ", "pre", 0},
                                      {"1 ", "pre", 0},
                                      {"1  ", "pre", 0},
                                      {"1<span> </span>", "pre", 0},
                                      {"<span>1 </span> ", "pre", 0},
                                      {"1<span> </span> ", "pre", 0},
                                      {"1 <span> </span> ", "pre", 0},
                                      {"1 \t", "pre", 0},
                                      {"1  \n", "pre", 0},
                                      {"1  <br>", "pre", 0},

                                      {" ", "pre-wrap", 0},
                                      {"   ", "pre-wrap", 0},
                                      {"1 ", "pre-wrap", 0},
                                      {"1  ", "pre-wrap", 0},
                                      {"1<span> </span>", "pre-wrap", 0},
                                      {"<span>1 </span> ", "pre-wrap", 0},
                                      {"1<span> </span> ", "pre-wrap", 0},
                                      {"1 <span> </span> ", "pre-wrap", 0},
                                      {"1 \t", "pre-wrap", 0},
                                      {"1  <br>", "pre-wrap", 0},
                                      {"12 1234", "pre-wrap", 1},
                                      {"12  1234", "pre-wrap", 2},
                                      {"12  <br>1234", "pre-wrap", 0},
                                      {"12    ", "pre-wrap", 1}};

class TrailingSpaceWidthTest
    : public LineBreakerTest,
      public testing::WithParamInterface<TrailingSpaceWidthTestData> {};

INSTANTIATE_TEST_SUITE_P(LineBreakerTest,
                         TrailingSpaceWidthTest,
                         testing::ValuesIn(trailing_space_width_test_data));

TEST_P(TrailingSpaceWidthTest, TrailingSpaceWidth) {
  const auto& data = GetParam();
  LoadAhem();
  InlineNode node = CreateInlineNode(String(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font: 10px/1 Ahem;
      width: 50px;
      tab-size: 2;
      white-space: )HTML") + data.white_space +
                                     R"HTML(;
    }
    </style>
    <div id=container>)HTML" + data.html +
                                     R"HTML(</div>
  )HTML");

  BreakLines(node, LayoutUnit(50), nullptr, true);
  EXPECT_EQ(first_hang_width_, LayoutUnit(10) * data.hanging_space_width);
}

TEST_F(LineBreakerTest, FullyCollapsedSpaces) {
  // The space in `span` will be collapsed in `CollectInlines`, but it may have
  // set `NeedsLayout`. It should be cleared when a layout lifecycle is done,
  // but not by the line breaker.
  InlineNode node = CreateInlineNode(R"HTML(
    <style>
    #container {
      font-size: 10px;
    }
    </style>
    <div id=container>0 <span id=span> </span>2</div>
  )HTML");

  auto* span = To<LayoutInline>(GetLayoutObjectByElementId("span"));
  LayoutObject* space_text = span->FirstChild();
  space_text->SetNeedsLayout("test");

  // `LineBreaker` should not `ClearNeedsLayout`.
  BreakLines(node, LayoutUnit(800));
  EXPECT_TRUE(space_text->NeedsLayout());

  // But a layout pass should.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(space_text->NeedsLayout());
}

TEST_F(LineBreakerTest, TrailingCollapsedSpaces) {
  // The space in `span` is not collapsed but the line breaker removes it as a
  // trailing space. Similar to `FullyCollapsedSpaces` above, its `NeedsLayout`
  // should be cleared in a layout lifecycle, but not by the line breaker.
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <style>
    #container {
      font-size: 10px;
      font-family: Ahem;
      width: 2em;
    }
    </style>
    <div id=container>0<span id=span> </span>2</div>
  )HTML");

  auto* span = To<LayoutInline>(GetLayoutObjectByElementId("span"));
  LayoutObject* space_text = span->FirstChild();
  space_text->SetNeedsLayout("test");

  // `LineBreaker` should not `ClearNeedsLayout`.
  BreakLines(node, LayoutUnit(800));
  EXPECT_TRUE(space_text->NeedsLayout());

  // But a layout pass should.
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(space_text->NeedsLayout());
}

// For http://crbug.com/1104534
TEST_F(LineBreakerTest, SplitTextZero) {
  // Note: |V8TestingScope| is needed for |Text::splitText()|.
  V8TestingScope scope;

  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <!DOCTYPE html>
    <style>
    #container {
      font: 10px/1 Ahem;
      overflow-wrap: break-word;
    }
    </style>
    <div id=container>0123456789<b id=target> </b>ab</i></div>
  )HTML");

  To<Text>(GetElementById("target")->firstChild())
      ->splitText(0, ASSERT_NO_EXCEPTION);
  UpdateAllLifecyclePhasesForTest();

  Vector<std::pair<String, wtf_size_t>> lines;
  lines = BreakLines(node, LayoutUnit(100));
  EXPECT_EQ(2u, lines.size());
  EXPECT_EQ("0123456789", lines[0].first);
  EXPECT_EQ("ab", lines[1].first);
}

TEST_F(LineBreakerTest, ForcedBreakFollowedByCloseTag) {
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <div id="container">
      <div><span>line<br></span></div>
      <div>
        <span>line<br></span>
      </div>
      <div>
        <span>
          line<br>
        </span>
      </div>
      <div>
        <span>line<br>  </span>
      </div>
      <div>
        <span>line<br>  </span>&#32;&#32;
      </div>
    </div>
  )HTML");
  const LayoutObject* container = GetLayoutObjectByElementId("container");
  for (const LayoutObject* child = container->SlowFirstChild(); child;
       child = child->NextSibling()) {
    InlineCursor cursor(*To<LayoutBlockFlow>(child));
    wtf_size_t line_count = 0;
    for (cursor.MoveToFirstLine(); cursor; cursor.MoveToNextLine())
      ++line_count;
    EXPECT_EQ(line_count, 1u);
  }
}

TEST_F(LineBreakerTest, TableCellWidthCalculationQuirkOutOfFlow) {
  InlineNode node = CreateInlineNode(R"HTML(
    <style>
    table {
      font-size: 10px;
      width: 5ch;
    }
    </style>
    <table><tr><td id=container>
      1234567
      <img style="position: absolute">
    </td></tr></table>
  )HTML");
  // |SetBodyInnerHTML| doesn't set compatibility mode.
  GetDocument().SetCompatibilityMode(Document::kQuirksMode);
  EXPECT_TRUE(node.GetDocument().InQuirksMode());

  ComputeMinMaxSizes(node);
  // Pass if |ComputeMinMaxSizes| doesn't hit DCHECK failures.
}

TEST_F(LineBreakerTest, BoxDecorationBreakCloneWithoutBoxDecorations) {
  SetBodyInnerHTML(R"HTML(
    <span style="-webkit-box-decoration-break: clone"></span>
  )HTML");
  // Pass if it does not hit DCHECK.
}

TEST_F(LineBreakerTest, RewindPositionedFloat) {
  SetBodyInnerHTML(R"HTML(
<div style="float: left">
  &#xe49d;oB&#xfb45;|&#xf237;&#xfefc;
  )&#xe2c9;&#xea7a;0{r
  6
  <span style="float: left">
    <span style="border-right: solid green 2.166621530302065e+19in"></span>
  </span>
</div>
  )HTML");
  UpdateAllLifecyclePhasesForTest();
}

// crbug.com/1091359
TEST_F(LineBreakerTest, RewindRubyColumn) {
  InlineNode node = CreateInlineNode(R"HTML(
<div id="container">
<style>
* {
  -webkit-text-security:square;
  font-size:16px;
}
</style>
<big style="word-wrap: break-word">a
<ruby dir="rtl">
<rt>
B AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA
<svg></svg>
<b>
</rt>
</ruby>
  )HTML");

  ComputeMinMaxSizes(node);
  // This test passes if no CHECK failures.
}

TEST_F(LineBreakerTest, SplitTextIntoSegements) {
  InlineNode node = CreateInlineNode(
      uR"HTML(
      <!DOCTYPE html>
      <svg viewBox="0 0 800 600">
      <text id="container" rotate="1" style="font-family:Times">AV)HTML"
      u"\U0001F197\u05E2\u05B4\u05D1\u05E8\u05B4\u05D9\u05EA</text></svg>)");
  BreakLines(node, LayoutUnit::Max(),
             [](const LineBreaker& line_breaker, const LineInfo& line_info) {
               EXPECT_EQ(8u, line_info.Results().size());
               // "A" and "V" with Times font are typically overlapped. They
               // should be split.
               EXPECT_EQ(1u, line_info.Results()[0].Length());  // A
               EXPECT_EQ(1u, line_info.Results()[1].Length());  // V
               // Non-BMP characters should not be split.
               EXPECT_EQ(2u, line_info.Results()[2].Length());  // U+1F197
               // Connected characters should not be split.
               EXPECT_EQ(2u, line_info.Results()[3].Length());  // U+05E2 U+05B4
               EXPECT_EQ(1u, line_info.Results()[4].Length());  // U+05D1
               EXPECT_EQ(2u, line_info.Results()[5].Length());  // U+05E8 U+05B4
               EXPECT_EQ(1u, line_info.Results()[6].Length());  // U+05D9
               EXPECT_EQ(1u, line_info.Results()[7].Length());  // U+05EA
             });
}

// crbug.com/1251960
TEST_F(LineBreakerTest, SplitTextIntoSegementsCrash) {
  InlineNode node = CreateInlineNode(R"HTML(<!DOCTYPE html>
      <svg viewBox="0 0 800 600">
      <text id="container" x="50 100 150">&#x0343;&#x2585;&#x0343;&#x2585;<!--
      -->&#x0343;&#x2585;</text>
      </svg>)HTML");
  BreakLines(
      node, LayoutUnit::Max(),
      [](const LineBreaker& line_breaker, const LineInfo& line_info) {
        Vector<wtf_size_t> text_results_indices;
        for (wtf_size_t i = 0; i < line_info.Results().size(); ++i) {
          if (line_info.Results()[i].item->Type() == InlineItem::kText) {
            text_results_indices.push_back(i);
          }
        }
        ASSERT_EQ(3u, text_results_indices.size());
        EXPECT_EQ(
            1u,
            line_info.Results()[text_results_indices[0]].Length());  // U+0343
        EXPECT_EQ(3u, line_info.Results()[text_results_indices[1]]
                          .Length());  // U+2585 U+0343 U+2585
        EXPECT_EQ(2u, line_info.Results()[text_results_indices[2]]
                          .Length());  // U+0343 U+2585
      });
}

// crbug.com/1214232
TEST_F(LineBreakerTest, GetOverhangCrash) {
  InlineNode node = CreateInlineNode(
      R"HTML(
<!DOCTYPE html>
<style>
* { margin-inline-end: -7%; }
rb { float: right; }
rt { margin: 17179869191em; }
</style>
<div id="container">
<ruby>
<rb>
C c
<rt>
)HTML");
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kStyleClean);
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInPerformLayout);
  // The test passes if we have no DCHECK failures in BreakLines().
  BreakLines(node, LayoutUnit::Max());
}

// https://crbug.com/1292848
// Test that, if it's not possible to break after an ideographic space (as
// happens before an end bracket), previous break opportunities are considered.
TEST_F(LineBreakerTest, IdeographicSpaceBeforeEndBracket) {
  LoadAhem();
  // Atomic inline, and ideographic space before the ideographic full stop.
  InlineNode node1 = CreateInlineNode(
      uR"HTML(
<!DOCTYPE html>
<style>
body { margin: 0; padding: 0; font: 10px/10px Ahem; }
</style>
<div id="container">
全角空白の前では、変な行末があります。　]
</div>
)HTML");
  auto lines1 = BreakLines(node1, LayoutUnit(190));

  // Test that it doesn't overflow.
  EXPECT_EQ(lines1.size(), 2u);

  // No ideographic space.
  InlineNode node2 = CreateInlineNode(
      uR"HTML(
<!DOCTYPE html>
<style>
body { margin: 0; padding: 0; font: 10px/10px Ahem; }
</style>
<div id="container">
全角空白の前では、変な行末があります。]
</div>
)HTML");
  auto lines2 = BreakLines(node2, LayoutUnit(190));

  // node1 and node2 should break at the same point because there aren't break
  // opportunities after the ideographic period, and any opportunities before it
  // should be the same.
  EXPECT_EQ(lines1[0].first, lines2[0].first);
}

TEST_F(LineBreakerTest, BreakAt) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #target {
      font-family: Ahem;
      font-size: 10px;
    }
    inline-block {
      display: inline-block;
      width: 1em;
    }
    </style>
    <div id="target">
      0 23 5<inline-block></inline-block><inline-block></inline-block>89
    </div>
  )HTML");
  InlineNode target = GetInlineNodeByElementId("target");
  auto break_points = std::to_array<LineBreakPoint>({
      LineBreakPoint{{0, 2}},
      LineBreakPoint{{1, 6}},
      LineBreakPoint{{2, 7}},
  });
  std::array<LineInfo, 4> line_info_list;
  const wtf_size_t num_lines =
      BreakLinesAt(target, LayoutUnit(800), break_points, line_info_list);
  EXPECT_EQ(num_lines, 4u);
  EXPECT_EQ(line_info_list[0].GetBreakToken()->Start(), break_points[0].offset);
  EXPECT_EQ(line_info_list[1].GetBreakToken()->Start(), break_points[1].offset);
  EXPECT_EQ(line_info_list[2].GetBreakToken()->Start(), break_points[2].offset);
  EXPECT_EQ(line_info_list[3].GetBreakToken(), nullptr);
  EXPECT_FALSE(line_info_list[0].IsLastLine());
  EXPECT_FALSE(line_info_list[1].IsLastLine());
  EXPECT_FALSE(line_info_list[2].IsLastLine());
  EXPECT_TRUE(line_info_list[3].IsLastLine());
  EXPECT_EQ(line_info_list[0].Width(), LayoutUnit(10));
  EXPECT_EQ(line_info_list[1].Width(), LayoutUnit(40));
  EXPECT_EQ(line_info_list[2].Width(), LayoutUnit(10));
  EXPECT_EQ(line_info_list[3].Width(), LayoutUnit(30));
}

TEST_F(LineBreakerTest, BreakAtTrailingSpaces) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #target {
      font-family: Ahem;
      font-size: 10px;
    }
    span { font-weight: bold; }
    </style>
    <div id="target">
      <span>0</span>
      23
      <span> </span>
      56
    </div>
  )HTML");
  InlineNode target = GetInlineNodeByElementId("target");
  auto break_points =
      std::to_array<LineBreakPoint>({LineBreakPoint{{7, 5}, {3, 4}}});
  std::array<LineInfo, 2> line_info_list;
  const wtf_size_t num_lines =
      BreakLinesAt(target, LayoutUnit(800), break_points, line_info_list);
  EXPECT_EQ(num_lines, 2u);
  EXPECT_EQ(line_info_list[0].GetBreakToken()->Start(), break_points[0].offset);
  EXPECT_EQ(line_info_list[1].GetBreakToken(), nullptr);
  EXPECT_FALSE(line_info_list[0].IsLastLine());
  EXPECT_TRUE(line_info_list[1].IsLastLine());
  EXPECT_EQ(line_info_list[0].Width(), LayoutUnit(40));
  EXPECT_EQ(line_info_list[1].Width(), LayoutUnit(20));
  EXPECT_EQ(line_info_list[0].Results().size(), 7u);
  EXPECT_EQ(line_info_list[1].Results().size(), 1u);
}

TEST_F(LineBreakerTest, BreakAtTrailingSpacesAfterAtomicInline) {
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <!DOCTYPE html>
    <style>
    #target {
      font-family: Ahem;
      font-size: 10px;
    }
    inline-block {
      display: inline-block;
      width: 1em;
    }
    </style>
    <div id="target">
      <span><inline-block></inline-block></span>
      <span>23</span>
    </div>
  )HTML");
  InlineNode target = GetInlineNodeByElementId("target");
  auto break_points =
      std::to_array<LineBreakPoint>({LineBreakPoint{{4, 2}, {2, 1}}});
  std::array<LineInfo, 2> line_info_list;
  const wtf_size_t num_lines =
      BreakLinesAt(target, LayoutUnit(800), break_points, line_info_list);
  EXPECT_EQ(num_lines, 2u);
  EXPECT_EQ(line_info_list[0].GetBreakToken()->Start(), break_points[0].offset);
  EXPECT_EQ(line_info_list[1].GetBreakToken(), nullptr);
  EXPECT_FALSE(line_info_list[0].IsLastLine());
  EXPECT_TRUE(line_info_list[1].IsLastLine());
  EXPECT_EQ(line_info_list[0].Width(), LayoutUnit(10));
  EXPECT_EQ(line_info_list[1].Width(), LayoutUnit(20));
  EXPECT_EQ(line_info_list[0].Results().back().item_index, 3u);
  EXPECT_EQ(line_info_list[1].Results().front().item_index, 4u);
}

// We have a crash with content wider than LayoutUnit::Max() in a ruby.
// crbug.com/338437458
TEST_F(LineBreakerTest, WideContentInRuby) {
  InlineNode node = CreateInlineNode(R"HTML(
      <div id=container style="text-wrap:nowrap">
      <ruby><div style="width:109162843px; margin-right:1000px"></div><div>
      a</div><rt>a</ruby>
      </div>)HTML");
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInStyleRecalc);
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kStyleClean);
  GetDocument().Lifecycle().AdvanceTo(DocumentLifecycle::kInPerformLayout);
  node.PrepareLayoutIfNeeded();
  ConstraintSpace space = ConstraintSpaceForAvailableSize(LayoutUnit::Max());
  ExclusionSpace exclusion_space;
  LeadingFloats leading_floats;
  LineBreaker line_breaker(node, LineBreakerMode::kContent, space,
                           LineLayoutOpportunity(LayoutUnit::Max()),
                           leading_floats, nullptr, nullptr, nullptr,
                           &exclusion_space);
  LineInfo line_info;
  line_breaker.NextLine(&line_info);
  EXPECT_EQ(InlineItem::kOpenRubyColumn, line_info.Results()[1].item->Type());
  // The base result should contain both <div>s.
  const auto& base_results =
      line_info.Results()[1].ruby_column->base_line.Results();
  EXPECT_EQ(InlineItem::kAtomicInline, base_results[1].item->Type());
  EXPECT_EQ(InlineItem::kAtomicInline, base_results[2].item->Type());
}

TEST_F(LineBreakerTest, SetInputRange) {
  InlineNode node = CreateInlineNode(R"HTML(
      <div id=container>before<span>content</span>after</div>)HTML");
  node.PrepareLayoutIfNeeded();
  ExclusionSpace exclusion_space;
  LeadingFloats leading_floats;
  LineBreaker line_breaker(node, LineBreakerMode::kContent,
                           ConstraintSpaceForAvailableSize(LayoutUnit::Max()),
                           LineLayoutOpportunity(LayoutUnit::Max()),
                           leading_floats, nullptr, nullptr, nullptr,
                           &exclusion_space);
  // <span> to just after </span>.
  line_breaker.SetInputRange({1, 6}, 4, LineBreaker::WhitespaceState::kLeading,
                             nullptr);
  LineInfo line_info;
  line_breaker.NextLine(&line_info);
  // The result should contain only <span>...</span>.
  EXPECT_EQ(3u, line_info.Results().size());
  EXPECT_EQ(InlineItem::kOpenTag, line_info.Results()[0].item->Type());
  EXPECT_EQ(InlineItem::kText, line_info.Results()[1].item->Type());
  EXPECT_EQ(InlineItem::kCloseTag, line_info.Results()[2].item->Type());
}

// crbug.com/338350369 Floats should not update available_width_ for
// sub-LineBreakers.
TEST_F(LineBreakerTest, CreateSubLineInfoAvailableWidth) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
      <div id=container style="font: 40px Ahem"><ruby style="text-wrap:nowrap">
      <b>foo bar foo bar foo bar foo bar foo bar
      foo bar foo bar foo bar foo bar foo bar
      <button style="float:left;">f</button></b>
      <rt>annotation</ruby></div>)HTML");
  node.PrepareLayoutIfNeeded();
  ExclusionSpace exclusion_space;
  LeadingFloats leading_floats;
  LayoutUnit width(30);
  ConstraintSpace space = ConstraintSpaceForAvailableSize(width);
  LineBreaker line_breaker(node, LineBreakerMode::kContent, space,
                           LineLayoutOpportunity(width), leading_floats,
                           nullptr, nullptr, nullptr, &exclusion_space);
  LineInfo line_info;
  line_breaker.NextLine(&line_info);
  // The line should contain the whole text.
  EXPECT_EQ(InlineItem::kOpenRubyColumn, line_info.Results()[1].item->Type());
  EXPECT_GE(line_info.Results()[1].ruby_column->base_line.EndTextOffset(), 79u);
}

// crbug.com/341142174 A crash with an overflowing continuation ruby column.
TEST_F(LineBreakerTest, OverflowingContinuationRuby) {
  InlineNode node = CreateInlineNode(R"HTML(
<div id="container" style="width:1px; font-variant:small-caps;">
<ruby>
<q>
AxBxC AxBxC
</q>
<rt>C b
C AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA
</ruby>)HTML");
  ComputeMinMaxSizes(node);
  // This test passes if no CHECK failures.
}

// crbug.com/342027571 A crash with an overflowing continuation ruby column.
TEST_F(LineBreakerTest, OverflowingContinuationRuby2) {
  InlineNode node = CreateInlineNode(R"HTML(
<div id="container" style="writing-mode:vertical-rl; word-wrap:break-word; font-size: 12px;">
<ruby>)S
<rb dir="rtl" style="margin-bottom:-6em;"><svg></svg></rb>
<rt>x AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA
</ruby>
)HTML");
  ComputeMinMaxSizes(node);
  // This test passes if no DCHECK failures.
}

TEST_F(LineBreakerTest, MinMaxWithAtomicInlineInRuby) {
  InlineNode node = CreateInlineNode(R"HTML(
<div id="container">
<ruby><svg></svg><rt></ruby>)HTML");
  ComputeMinMaxSizes(node);
  // This test passes if no CHECK failures.
}

// crbug.com/342801061 LineInfo::Width() was zero unexpectedly.
TEST_F(LineBreakerTest, RemoveTrailingCollapsibleSpace) {
  InlineNode node = CreateInlineNode(R"HTML(
<div id="container" style="font-size:20px; word-spacing:2569999em;">
<ruby dir="rtl">
AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA AxBxC
<rt  dir="ltr">a AxBxC</ruby>
</div>)HTML");
  ComputeMinMaxSizes(node);
  // Pass if no division-by-zero.
}

// crbug.com/350122891
TEST_F(LineBreakerTest, MinMaxWithEmptyRubyBase) {
  InlineNode node = CreateInlineNode(R"HTML(
<div id="container" style="display:inline-block;">
<ruby><rt><wbr>++P}A[X9e+52FuYyMsuADbOcYXMu73ci73uDMfYQsD</ruby></div>)HTML");
  ComputeMinMaxSizes(node);
  // Pass if no CHECK failure.
}

// crbug.com/580840306: A ruby that doesn't fit should wrap at the preceding
// space before `overflow-wrap` breaks it.
TEST_F(LineBreakerTest, RubyOverflowWrapWrapsAtSpace) {
  LoadAhem();
  for (const char* overflow_wrap : {"break-word", "anywhere"}) {
    SCOPED_TRACE(overflow_wrap);
    InlineNode node = CreateInlineNode(
        String("<div id=container style='font: 20px/1 Ahem; overflow-wrap: ") +
        overflow_wrap +
        "'>ab <ruby>cdefgh<rt>x</rt></ruby> <ruby>ijklmn<rt>y</rt></ruby>"
        "</div>");
    EXPECT_THAT(BreakLinesWithRubyBase(node, LayoutUnit(140)),
                testing::ElementsAre("ab", "cdefgh", "ijklmn"));
  }
}

TEST_F(LineBreakerTest, RubyOverflowWrapWordBreakBreakWord) {
  LoadAhem();
  InlineNode node = CreateInlineNode(
      "<div id=container style='font: 20px/1 Ahem; word-break: break-word'>"
      "ab <ruby>cdefgh<rt>x</rt></ruby></div>");
  EXPECT_THAT(BreakLinesWithRubyBase(node, LayoutUnit(140)),
              testing::ElementsAre("ab", "cdefgh"));
}

// A ruby wider than the line should still be broken by `overflow-wrap`.
TEST_F(LineBreakerTest, RubyOverflowWrapBreaksWideRuby) {
  LoadAhem();
  InlineNode node = CreateInlineNode(
      "<div id=container style='font: 20px/1 Ahem; overflow-wrap: break-word'>"
      "<ruby>abcdefghij<rt>x</rt></ruby></div>");
  EXPECT_THAT(BreakLinesWithRubyBase(node, LayoutUnit(100)),
              testing::ElementsAre("abcde", "fghij"));

  node = CreateInlineNode(
      "<div id=container style='font: 20px/1 Ahem; overflow-wrap: break-word'>"
      "ab <ruby>cdefghijkl<rt>x</rt></ruby></div>");
  EXPECT_THAT(BreakLinesWithRubyBase(node, LayoutUnit(100)),
              testing::ElementsAre("ab", "cdefg", "hijkl"));

  // `overflow-wrap` only inside the ruby base.
  node = CreateInlineNode(
      "<div id=container style='font: 20px/1 Ahem'><ruby><span "
      "style='overflow-wrap: anywhere'>abcdefghij</span><rt>x</rt></ruby>"
      "</div>");
  EXPECT_THAT(BreakLinesWithRubyBase(node, LayoutUnit(100)),
              testing::ElementsAre("abcde", "fghij"));
}

// A ruby base with a space should break at the space before `overflow-wrap`
// breaks it.
TEST_F(LineBreakerTest, RubyOverflowWrapBreaksAtSpaceInBase) {
  LoadAhem();
  InlineNode node = CreateInlineNode(
      "<div id=container style='font: 20px/1 Ahem; overflow-wrap: break-word'>"
      "<ruby>abc defghi<rt>x</rt></ruby></div>");
  EXPECT_THAT(BreakLinesWithRubyBase(node, LayoutUnit(120)),
              testing::ElementsAre("abc", "defghi"));
}

TEST_F(LineBreakerTest, RubyOverflowWrapNested) {
  LoadAhem();
  InlineNode node = CreateInlineNode(
      "<div id=container style='font: 20px/1 Ahem; overflow-wrap: break-word'>"
      "ab <ruby>cd<ruby>efgh<rt>x</rt></ruby>ij<rt>y</rt></ruby></div>");
  EXPECT_THAT(BreakLinesWithRubyBase(node, LayoutUnit(160)),
              testing::ElementsAre("ab", "cdefghij"));
}

// `overflow-wrap: normal` on the ruby overrides the container.
TEST_F(LineBreakerTest, RubyOverflowWrapNormalOnRuby) {
  LoadAhem();
  InlineNode node = CreateInlineNode(
      "<div id=container style='font: 20px/1 Ahem; overflow-wrap: break-word'>"
      "ab <ruby style='overflow-wrap: normal'>cdefghij<rt>x</rt></ruby></div>");
  EXPECT_THAT(BreakLinesWithRubyBase(node, LayoutUnit(100)),
              testing::ElementsAre("ab", "cdefghij"));
}

// `overflow-wrap: break-word` on the ruby takes effect.
TEST_F(LineBreakerTest, RubyOverflowWrapBreakWordOnRuby) {
  LoadAhem();
  InlineNode node = CreateInlineNode(
      "<div id=container style='font: 20px/1 Ahem'>"
      "ab <ruby style='overflow-wrap: break-word'>cdefghij<rt>x</rt></ruby>"
      "</div>");
  EXPECT_THAT(BreakLinesWithRubyBase(node, LayoutUnit(100)),
              testing::ElementsAre("ab", "cdefg", "hij"));
}

// `white-space: normal` on the ruby allows wrapping inside the ruby base in a
// `white-space: nowrap` container.
TEST_F(LineBreakerTest, RubyWhiteSpaceNormalOnRuby) {
  LoadAhem();
  InlineNode node = CreateInlineNode(
      "<div id=container style='font: 20px/1 Ahem; white-space: nowrap'>"
      "<ruby style='white-space: normal'>abc defghi<rt>x</rt></ruby></div>");
  EXPECT_THAT(BreakLinesWithRubyBase(node, LayoutUnit(120)),
              testing::ElementsAre("abc", "defghi"));
}

// `white-space: nowrap` on the ruby prevents wrapping inside the ruby base.
TEST_F(LineBreakerTest, RubyWhiteSpaceNowrapOnRuby) {
  LoadAhem();
  InlineNode node = CreateInlineNode(
      "<div id=container style='font: 20px/1 Ahem'>"
      "<ruby style='white-space: nowrap'>abc defghi<rt>x</rt></ruby></div>");
  EXPECT_THAT(BreakLinesWithRubyBase(node, LayoutUnit(120)),
              testing::ElementsAre("abc defghi"));
}

TEST_F(LineBreakerTest, RubyOverflowWrapAnywhereMinContent) {
  LoadAhem();
  const char* html =
      "<div id=container style='font: 20px/1 Ahem; overflow-wrap: anywhere'>"
      "ab <ruby>cdefgh<rt>x</rt></ruby></div>";
  LayoutUnit min_size_without_defer;
  {
    ScopedRubyOverflowWrapDeferToOuterLineForTest scoped_feature(false);
    min_size_without_defer =
        ComputeMinMaxSizes(CreateInlineNode(html)).min_size;
  }
  ScopedRubyOverflowWrapDeferToOuterLineForTest scoped_feature(true);
  const LayoutUnit min_size =
      ComputeMinMaxSizes(CreateInlineNode(html)).min_size;
  EXPECT_EQ(min_size, min_size_without_defer);
  EXPECT_EQ(min_size, LayoutUnit(20));
}

struct CanBreakInsideTestData {
  bool can_break_insde;
  const char* html;
  const char* target_css = nullptr;
  const char* style = nullptr;
} can_break_inside_test_data[] = {
    {false, "a"},
    {true, "a b"},
    {false, "a b", "white-space: nowrap;"},
    {true, "<span>a</span>a b"},
    {true, "<span>a</span> b"},
    {true, "<span>a </span>b"},
    {true, "a<span> </span>b"},
    {false, "a<span></span>b"},
    {false, "<span> </span>", "span { position: absolute; }"},
    {false, "a<span></span>", "span { position: absolute; }"},
    {false, "a<span></span>b", "span { position: absolute; }"},
    {false, "a<span></span><span></span>b", "span { position: absolute; }"},
    {true, "<span></span>a b", "span { position: absolute; }"},
    {true, "a <span></span>b", "span { position: absolute; }"},
    {true, "a<span></span> b", "span { position: absolute; }"},
    {false, "a<span></span><span></span>", "span { position: absolute; }"},
    {true, "ab c<span></span>", "span { position: absolute; }"},
    {false, "ab <span></span> <span></span> <span></span>",
     "span { position: absolute; }"},
    {false, "a<span></span>b", "span { flaot: left; }"},
    {true, "a <span></span>b", "span { flaot: left; }"},
    {false, "<ib></ib>", nullptr, "ib { display: inline-block; }"},
    {true, "<ib></ib><ib></ib>", nullptr, "ib { display: inline-block; }"},
    {true, "a<ib></ib>", nullptr, "ib { display: inline-block; }"},
    {true, "<ib></ib>a", nullptr, "ib { display: inline-block; }"},
};
class CanBreakInsideTest
    : public LineBreakerTest,
      public testing::WithParamInterface<CanBreakInsideTestData> {};
INSTANTIATE_TEST_SUITE_P(LineBreakerTest,
                         CanBreakInsideTest,
                         testing::ValuesIn(can_break_inside_test_data));

TEST_P(CanBreakInsideTest, Data) {
  const auto& data = GetParam();
  SetBodyInnerHTML(StrCat({
      R"HTML(
    <!DOCTYPE html>
    <style>
    #target {
      font-size: 10px;
      width: 800px;
      )HTML",
      data.target_css, "\n    }\n    ", data.style, R"HTML(
    </style>
    <div id="target">)HTML",
      data.html, "</div>\n"}));
  InlineNode target = GetInlineNodeByElementId("target");
  std::array<LineInfo, 1> line_info_list;
  const LayoutUnit available_width = LayoutUnit(800);
  const wtf_size_t num_lines =
      BreakLines(target, available_width, line_info_list);
  ASSERT_EQ(num_lines, 1u);

  ConstraintSpace space = ConstraintSpaceForAvailableSize(available_width);
  const InlineBreakToken* break_token = nullptr;
  ExclusionSpace exclusion_space;
  LeadingFloats leading_floats;
  LineLayoutOpportunity line_opportunity(available_width);
  LineBreaker line_breaker(
      target, LineBreakerMode::kContent, space, line_opportunity,
      leading_floats, break_token, /*column_spanner_path=*/nullptr,
      /*FragmentedOofContainer=*/nullptr, &exclusion_space);
  EXPECT_EQ(line_breaker.CanBreakInside(line_info_list[0]),
            data.can_break_insde);
}

// crbug.com/398527874
TEST_F(LineBreakerTest, SplitTrailingBidiCrCrash) {
  InlineNode node = CreateInlineNode(R"HTML(
    <div id="container" dir="rtl" style="white-space: pre; font-size: 16px;">&#x0D; </div>
  )HTML");
  ComputeMinMaxSizes(node);
  // Pass if no CHECK failure.
}

TEST_F(LineBreakerTest, BidiControlEnterFlag) {
  ScopedLineBreakBidiControlEnterForTest flag(false);
  LoadAhem();
  SetBodyInnerHTML(R"HTML(
    <style>
      #container {
        font: 10px/1 Ahem;
        width: 40px;
      }
    </style>
    <div id="container">xxx-<bdi>xx</bdi></div>
  )HTML");
  Element* container = GetElementById("container");
  EXPECT_EQ(10, container->OffsetHeight());
}

// https://crbug.com/580840306
TEST_F(LineBreakerTest, RubyAfterPreservedSpacePreWrap) {
  LoadAhem();
  // Each <ruby> is 80px wide, and a space is 20px. "<ruby> " fits in 120px,
  // but the next <ruby> doesn't, so it should wrap after the space.
  InsertStyleElement(
      "#container { font: 20px/1 Ahem; white-space: pre-wrap; }"
      "rt { font-size: 50%; }");
  for (const char* space : {" ", "   ", "<span> </span>"}) {
    InlineNode node = CreateInlineNode(
        StrCat({"<div id=container><ruby>aaaa<rt>xxxx</rt></ruby>", space,
                "<ruby>bbbb<rt>yyyy</rt></ruby>", space,
                "<ruby>cccc<rt>zzzz</rt></ruby></div>"}));
    std::array<LineInfo, 4> line_infos;
    const wtf_size_t num_lines = BreakLines(node, LayoutUnit(120), line_infos);
    EXPECT_EQ(num_lines, 3u) << space;
    for (wtf_size_t i = 0; i < num_lines; ++i) {
      EXPECT_FALSE(line_infos[i].HasOverflow()) << space << " " << i;
    }
    EXPECT_EQ(ComputeMinMaxSizes(node).min_size, LayoutUnit(80)) << space;
  }
}

TEST_F(LineBreakerTest, RubyAfterPreservedSpaceBreakSpaces) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <style>
      #container { font: 20px/1 Ahem; white-space: break-spaces; }
      rt { font-size: 50%; }
    </style>
    <div id="container"><ruby>aaaa<rt>xxxx</rt></ruby> <ruby>bbbb<rt>yyyy</rt></ruby> <ruby>cccc<rt>zzzz</rt></ruby></div>
  )HTML");
  std::array<LineInfo, 4> line_infos;
  const wtf_size_t num_lines = BreakLines(node, LayoutUnit(120), line_infos);
  EXPECT_EQ(num_lines, 3u);
  for (wtf_size_t i = 0; i < num_lines; ++i) {
    EXPECT_FALSE(line_infos[i].HasOverflow()) << i;
    EXPECT_EQ(line_infos[i].Width(), LayoutUnit(i < 2 ? 100 : 80)) << i;
  }
}

TEST_F(LineBreakerTest, RubyAfterPreservedTab) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <style>
      #container { font: 20px/1 Ahem; white-space: pre-wrap; tab-size: 1; }
      rt { font-size: 50%; }
    </style>
    <div id="container"><ruby>aaaa<rt>xxxx</rt></ruby>&#9;<ruby>bbbb<rt>yyyy</rt></ruby></div>
  )HTML");
  std::array<LineInfo, 4> line_infos;
  const wtf_size_t num_lines = BreakLines(node, LayoutUnit(120), line_infos);
  EXPECT_EQ(num_lines, 2u);
  for (wtf_size_t i = 0; i < num_lines; ++i) {
    EXPECT_FALSE(line_infos[i].HasOverflow()) << i;
  }
}

// `white-space: normal` should wrap at the space both with and without
// `RubySoftWrapAfterPreservedSpace`.
TEST_F(LineBreakerTest, RubyAfterCollapsibleSpace) {
  LoadAhem();
  for (const bool enabled : {false, true}) {
    ScopedRubySoftWrapAfterPreservedSpaceForTest scoped_feature(enabled);
    InlineNode node = CreateInlineNode(R"HTML(
      <style>
        #container { font: 20px/1 Ahem; }
        rt { font-size: 50%; }
      </style>
      <div id="container"><ruby>aaaa<rt>xxxx</rt></ruby> <ruby>bbbb<rt>yyyy</rt></ruby> <ruby>cccc<rt>zzzz</rt></ruby></div>
    )HTML");
    std::array<LineInfo, 4> line_infos;
    const wtf_size_t num_lines = BreakLines(node, LayoutUnit(120), line_infos);
    EXPECT_EQ(num_lines, 3u) << enabled;
    for (wtf_size_t i = 0; i < num_lines; ++i) {
      EXPECT_FALSE(line_infos[i].HasOverflow()) << enabled << " " << i;
      EXPECT_EQ(line_infos[i].Width(), LayoutUnit(80)) << enabled << " " << i;
    }
    EXPECT_EQ(ComputeMinMaxSizes(node).min_size, LayoutUnit(80)) << enabled;
  }
}

// A collapsible space between `</rt>` and `</ruby>` should not create a break
// opportunity before "FAIL". See multicol-fill-balance-031.html.
TEST_F(LineBreakerTest, EmptyBaseRubyLeadingCollapsibleSpace) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <style>
      #container { font: 20px/1 Ahem; }
      rt { font-size: 50%; }
    </style>
    <div id="container"><ruby>
      <rt>x</rt>
    </ruby>
    FAIL</div>
  )HTML");
  std::array<LineInfo, 4> line_infos;
  EXPECT_EQ(BreakLines(node, LayoutUnit(32), line_infos), 1u);
}

// Ruby annotations should not affect line breaking at the base level.
TEST_F(LineBreakerTest, RubyKinsoku) {
  LoadAhem();
  // `letter-spacing` makes every character wider than the available width,
  // regardless of the fallback font.
  for (const UChar* html : {
           // No break before U+FF09 FULLWIDTH RIGHT PARENTHESIS.
           u"\u3042<ruby>\u3079<rt>\u308B</rt></ruby>\uFF09",
           // No break after U+FF08 FULLWIDTH LEFT PARENTHESIS.
           u"\uFF08<ruby>\u3079<rt>\u308B</rt></ruby>\u3042",
       }) {
    InlineNode node = CreateInlineNode(StrCat({R"HTML(
      <style>
        #container { font: 20px/1 Ahem; letter-spacing: 10px; }
        rt { font-size: 50%; }
      </style>
      <div id="container">)HTML",
                                               String(html), "</div>"}));
    std::array<LineInfo, 4> line_infos;
    const wtf_size_t num_lines = BreakLines(node, LayoutUnit(1), line_infos);
    EXPECT_EQ(num_lines, 2u) << String(html);
  }
}

TEST_F(LineBreakerTest, FirstLineTextTransformExpansionDoesNotSkipItems) {
  LoadAhem();
  const struct TestCase {
    const char* html;
    LayoutUnit width;
    InlineItem::InlineItemType expected_second_line_item_type;
  } kCases[] = {
      {"&#xfb03;<div style='display:inline-block;width:20px'></div>",
       LayoutUnit(50), InlineItem::kAtomicInline},
      {"&#xfb03;<div style='display:inline-block;width:20px'></div>xy",
       LayoutUnit(50), InlineItem::kAtomicInline},
      {"&#xfb03;<div style='position:absolute'></div>xy", LayoutUnit(50),
       InlineItem::kOutOfFlowPositioned},
      {"&#xfb03;<div style='float:left;width:20px'></div>xy", LayoutUnit(50),
       InlineItem::kFloating},
      {"&#xdf;&#xfb04;<div style='display:inline-block;width:20px'></div>",
       LayoutUnit(90), InlineItem::kAtomicInline},
      {"<span>&#xfb03;</span>"
       "<div style='display:inline-block;width:20px'></div>",
       LayoutUnit(50), InlineItem::kCloseTag},
      // Control cases: break after "F" (30px), after "FFI" (70px), and
      // same-length ASCII "ffi" (50px).
      {"&#xfb03;<div style='display:inline-block;width:20px'></div>",
       LayoutUnit(30), InlineItem::kAtomicInline},
      {"&#xfb03;<div style='display:inline-block;width:20px'></div>",
       LayoutUnit(70), InlineItem::kAtomicInline},
      {"ffi<div style='display:inline-block;width:20px'></div>", LayoutUnit(50),
       InlineItem::kAtomicInline},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.html);
    InlineNode node = CreateInlineNode(StrCat({R"HTML(
      <style>
        #container {
          font: 20px/1 Ahem;
          word-break: break-all;
        }
        #container::first-line {
          text-transform: uppercase;
        }
      </style>
      <div id="container">)HTML",
                                               test_case.html, "</div>"}));
    std::array<LineInfo, 4> line_infos;
    const wtf_size_t num_lines = BreakLines(node, test_case.width, line_infos);
    ASSERT_GE(num_lines, 2u);
    const InlineBreakToken* first_break = line_infos[0].GetBreakToken();
    ASSERT_NE(first_break, nullptr);
    EXPECT_TRUE(node.ItemsData(false).IsValidOffset(first_break->Start()));

    bool found_expected_item = false;
    for (wtf_size_t line_idx = 1; line_idx < num_lines; ++line_idx) {
      for (const InlineItemResult& result : line_infos[line_idx].Results()) {
        if (result.item->Type() == test_case.expected_second_line_item_type) {
          found_expected_item = true;
          break;
        }
      }
    }
    EXPECT_TRUE(found_expected_item);
  }

  // Intra-item trailing text after an expanded character must resume at 'x'.
  {
    InlineNode node = CreateInlineNode(R"HTML(
      <style>
        #container { font: 20px/1 Ahem; word-break: break-all; }
        #container::first-line { text-transform: uppercase; }
      </style>
      <div id="container">&#xfb03;xy</div>
    )HTML");
    std::array<LineInfo, 4> line_infos;
    const wtf_size_t num_lines = BreakLines(node, LayoutUnit(50), line_infos);
    ASSERT_EQ(num_lines, 2u);
    const InlineBreakToken* first_break = line_infos[0].GetBreakToken();
    ASSERT_NE(first_break, nullptr);
    EXPECT_EQ(first_break->Start(), InlineItemTextIndex({0, 1}));
    EXPECT_EQ(ToString(line_infos[1].Results(), node), "xy");
  }

  // Terminal expanded item with no following items must return no break token.
  {
    InlineNode node = CreateInlineNode(R"HTML(
      <style>
        #container { font: 20px/1 Ahem; word-break: break-all; }
        #container::first-line { text-transform: uppercase; }
      </style>
      <div id="container">&#xfb03;</div>
    )HTML");
    std::array<LineInfo, 4> line_infos;
    const wtf_size_t num_lines = BreakLines(node, LayoutUnit(50), line_infos);
    EXPECT_EQ(num_lines, 1u);
    EXPECT_EQ(line_infos[0].GetBreakToken(), nullptr);
  }
}

TEST_F(LineBreakerTest, FirstLineTextTransformContractionDoesNotSkipOpaque) {
  LoadAhem();
  // In Lithuanian, "i\u0307" uppercases to "I" (2 -> 1 contraction). When a
  // zero-length item sits between "i" and "\u0307", breaking after "I" must not
  // skip that item on line 2.
  const struct TestCase {
    const char* html;
    LayoutUnit width;
    InlineItem::InlineItemType expected_start_type;
    InlineItem::InlineItemType expected_second_line_type;
  } kCases[] = {
      {"i<div style='position:absolute'></div>&#x0307;", LayoutUnit(10),
       InlineItem::kOutOfFlowPositioned, InlineItem::kOutOfFlowPositioned},
      {"i<div style='position:absolute'></div>&#x0307;x", LayoutUnit(10),
       InlineItem::kOutOfFlowPositioned, InlineItem::kOutOfFlowPositioned},
      {"i<span style='padding-left:5px'>&#x0307;abc</span>", LayoutUnit(20),
       InlineItem::kOpenTag, InlineItem::kOpenTag},
      {"i<span style='padding-left:5px'>"
       "<div style='float:left;width:20px'></div>&#x0307;abc</span>",
       LayoutUnit(20), InlineItem::kOpenTag, InlineItem::kFloating},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.html);
    InlineNode node = CreateInlineNode(StrCat({R"HTML(
      <style>
        #container { font: 20px/1 Ahem; word-break: break-all; }
        #container::first-line { text-transform: uppercase; }
      </style>
      <div id="container" lang="lt">)HTML",
                                               test_case.html, "</div>"}));
    std::array<LineInfo, 6> line_infos;
    const wtf_size_t num_lines = BreakLines(node, test_case.width, line_infos);
    ASSERT_GE(num_lines, 2u);
    const InlineBreakToken* first_break = line_infos[0].GetBreakToken();
    ASSERT_NE(first_break, nullptr);
    EXPECT_EQ(first_break->Start(), InlineItemTextIndex({1, 1}));
    EXPECT_TRUE(node.ItemsData(false).IsValidOffset(first_break->Start()));
    EXPECT_EQ(
        node.ItemsData(false).items[first_break->StartItemIndex()]->Type(),
        test_case.expected_start_type);

    bool found_expected = false;
    for (wtf_size_t line_idx = 1; line_idx < num_lines; ++line_idx) {
      for (const InlineItemResult& result : line_infos[line_idx].Results()) {
        if (result.item->Type() == test_case.expected_second_line_type) {
          found_expected = true;
          break;
        }
      }
    }
    EXPECT_TRUE(found_expected);
  }
}

TEST_F(LineBreakerTest, FirstLineTextTransformEmptyFirstLine) {
  LoadAhem();
  InlineNode node = CreateInlineNode(R"HTML(
    <style>
      #container {
        font: 20px/1 Ahem;
        word-break: break-all;
      }
      #container::first-line {
        text-transform: uppercase;
      }
    </style>
    <div id="container"><span><div></div></span>&#xfb03;xy</div>
  )HTML");
  std::array<LineInfo, 6> line_infos;
  const wtf_size_t num_lines = BreakLines(node, LayoutUnit(50), line_infos);
  ASSERT_EQ(num_lines, 4u);
  for (wtf_size_t i = 0; i < 2; ++i) {
    ASSERT_TRUE(line_infos[i].IsEmptyLine());
    const InlineBreakToken* token = line_infos[i].GetBreakToken();
    ASSERT_NE(token, nullptr);
    EXPECT_FALSE(token->IsPastFirstFormattedLine());
    EXPECT_TRUE(node.ItemsData(true).IsValidOffset(token->Start()));
  }
  EXPECT_TRUE(line_infos[2].UseFirstLineStyle());
  ASSERT_NE(line_infos[2].GetBreakToken(), nullptr);
  EXPECT_TRUE(line_infos[2].GetBreakToken()->IsPastFirstFormattedLine());
  EXPECT_TRUE(node.ItemsData(false).IsValidOffset(
      line_infos[2].GetBreakToken()->Start()));
  EXPECT_FALSE(line_infos[3].UseFirstLineStyle());
  EXPECT_EQ(ToString(line_infos[3].Results(), node), "xy");
}

TEST_F(LineBreakerTest, FirstLineTextTransformKillSwitchDisabled) {
  ScopedFirstLineBreakTokenOffsetMappingForTest disabled(false);
  LoadAhem();
  // Verify the disabled kill switch genuinely executes the legacy fallback
  // branch: under a Lithuanian contraction spanning an opaque OOF item, the
  // legacy loop skips item 1 to {2, 2} ("x"), whereas the enabled path stops
  // at {1, 1} (the OOF item).
  InlineNode node = CreateInlineNode(R"HTML(
    <style>
      #container { font: 20px/1 Ahem; word-break: break-all; }
      #container::first-line { text-transform: uppercase; }
    </style>
    <div id="container" lang="lt">i<div style="position:absolute"></div>&#x0307;x</div>
  )HTML");
  std::array<LineInfo, 4> line_infos;
  const wtf_size_t num_lines = BreakLines(node, LayoutUnit(10), line_infos);
  ASSERT_EQ(num_lines, 2u);
  const InlineBreakToken* first_break = line_infos[0].GetBreakToken();
  ASSERT_NE(first_break, nullptr);
  EXPECT_EQ(first_break->Start(), InlineItemTextIndex({2, 2}));
  EXPECT_TRUE(node.ItemsData(false).IsValidOffset(first_break->Start()));
}

}  // namespace
}  // namespace blink
